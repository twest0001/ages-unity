// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Simplify, remesh, normals, tangents and UVs (track C).

#include "ops_internal.hpp"

#include <math.h>

#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/MeshTangents.h"
#include "DynamicMeshMikkTWrapper.h"
#include "Parameterization/DynamicMeshUVEditor.h"
#include "Parameterization/MeshUVPacking.h"
#include "Parameterization/PatchBasedMeshUVGenerator.h"
#include "Selections/MeshConnectedComponents.h"
#include "XAtlasWrapper.h"
#include "MeshConstraintsUtil.h"
#include "MeshSimplification.h"
#include "MeshSimplificationQuadrics.h"
#include "ProjectionTargets.h"
#include "QueueRemesher.h"
#include "Remesher.h"

// MikkTSpace allocations (third_party/mikktspace/ages_mikktspace_alloc.h).
extern "C" void* ages_geom_mikk_malloc(size_t size) { return ages::portcore::mem_try_alloc(size, 16); }
extern "C" void ages_geom_mikk_free(void* ptr) { ages::portcore::mem_free(ptr); }

namespace ages {
namespace geom {
namespace {

// Attributes with no UV layers: ops add only the layers they write.
void enable_attributes(FDynamicMesh3& mesh)
{
    if (!mesh.HasAttributes()) {
        mesh.EnableAttributes();
        mesh.Attributes()->SetNumUVLayers(0);
    }
}

const int32_t kEdgeFlags = AGES_GEOM_EDGE_FIXED;

bool valid_edge_flags(int32_t flags) { return (flags & ~kEdgeFlags) == 0; }
bool finite_non_negative(double v) { return v >= 0.0 && v <= 1e300; }  // false for NaN

// Resolves the in/out pair of an op whose null out id means "in place".
ages_result find_in_out(ages_plugin_ctx* ctx, ages_geom_mesh mesh, ages_geom_mesh out, MeshObject*& in_object,
                        MeshObject*& out_object)
{
    in_object = find_mesh(ctx, mesh);
    if (!in_object) return AGES_ERR_INVALID_HANDLE;
    out_object = out.id == 0 ? in_object : find_mesh(ctx, out);
    return out_object ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

// Boundary and seam constraints, built serially so that their order (and so the
// result) does not depend on timing.
void constrain(FMeshRefinerBase& refiner, const FDynamicMesh3& mesh, int32_t mesh_boundary, int32_t group_boundary,
               int32_t material_boundary, bool allow_seam_smoothing, bool allow_seam_collapse)
{
    FMeshConstraints constraints;
    FMeshConstraintsUtil::ConstrainAllBoundariesAndSeams(
        constraints, mesh, static_cast<EEdgeRefineFlags>(mesh_boundary),
        static_cast<EEdgeRefineFlags>(group_boundary), static_cast<EEdgeRefineFlags>(material_boundary),
        /*bAllowSeamSplits*/ true, allow_seam_smoothing, allow_seam_collapse, /*bParallel*/ false);
    refiner.SetExternalConstraints(MoveTemp(constraints));
}

// Largest distance from sample points of mesh (vertices, edge midpoints,
// triangle centroids) to the surface held by tree.
double deviation(const FDynamicMesh3& mesh, FDynamicMeshAABBTree3& tree)
{
    double worst_sqr = 0.0;
    auto sample = [&](const FVector3d& p) {
        double dist_sqr = 0.0;
        if (tree.FindNearestTriangle(p, dist_sqr) >= 0 && dist_sqr > worst_sqr) worst_sqr = dist_sqr;
    };
    for (int vid : mesh.VertexIndicesItr()) sample(mesh.GetVertex(vid));
    for (int eid : mesh.EdgeIndicesItr()) sample(mesh.GetEdgePoint(eid, 0.5));
    for (int tid : mesh.TriangleIndicesItr()) sample(mesh.GetTriCentroid(tid));
    return sqrt(worst_sqr);
}

struct SimplifyContext {
    const ages_geom_simplify_opts& opts;
    FProgressCancel* progress;
    FMeshProjectionTarget* input;  // the input surface, for the geometric check
};

template <class Simplification>
void run_simplify(const SimplifyContext& context, FDynamicMesh3& mesh)
{
    const ages_geom_simplify_opts& o = context.opts;
    Simplification simplifier(&mesh);
    simplifier.Progress = context.progress;
    simplifier.ProjectionMode = Simplification::ETargetProjectionMode::NoProjection;
    simplifier.CollapseMode = static_cast<typename Simplification::ESimplificationCollapseModes>(o.collapse_mode);
    simplifier.bPreserveBoundaryShape = !(o.flags & AGES_GEOM_SIMPLIFY_NO_PRESERVE_BOUNDARY);
    simplifier.bAllowSeamCollapse = !(o.flags & AGES_GEOM_SIMPLIFY_NO_SEAM_COLLAPSE);
    simplifier.bPreventTinyTriangles = (o.flags & AGES_GEOM_SIMPLIFY_PREVENT_TINY_TRIANGLES) != 0;
    simplifier.bLimitConstrainedSeamMovement = (o.flags & AGES_GEOM_SIMPLIFY_LIMIT_SEAM_MOVEMENT) != 0;
    simplifier.bRetainQuadricMemory = (o.flags & AGES_GEOM_SIMPLIFY_RETAIN_QUADRICS) != 0;
    simplifier.RegularizeWeight = o.regularize_weight;
    if (o.flags & AGES_GEOM_SIMPLIFY_REGULARIZE_POSITION)
        simplifier.RegularizeMethod = ERegularizeSimplificationMethod::Position;
    // Group and material boundaries the simplifier should keep, as Unreal Engine sets them up.
    simplifier.MeshBoundaryConstraint = static_cast<EEdgeRefineFlags>(o.mesh_boundary);
    simplifier.GroupBoundaryConstraint = static_cast<EEdgeRefineFlags>(o.group_boundary);
    simplifier.MaterialBoundaryConstraint = static_cast<EEdgeRefineFlags>(o.material_boundary);

    if (simplifier.bAllowSeamCollapse) {
        simplifier.SetEdgeFlipTolerance(1.e-5);
        if (mesh.HasAttributes()) mesh.Attributes()->SplitAllBowties();
    }
    // Without seam collapse, seam vertices must not move either: no smoothing.
    constrain(simplifier, mesh, o.mesh_boundary, o.group_boundary, o.material_boundary,
              simplifier.bAllowSeamCollapse, simplifier.bAllowSeamCollapse);

    // Distance limits. The quadric error is area weighted, so it cannot bound a
    // distance on its own: the geometric check against the input does that.
    double tolerance = (o.flags & AGES_GEOM_SIMPLIFY_GEOMETRIC_CHECK) ? o.geometric_tolerance : -1.0;
    if (o.target == AGES_GEOM_SIMPLIFY_MAX_ERROR && (tolerance < 0.0 || o.max_error < tolerance))
        tolerance = o.max_error;
    if (tolerance >= 0.0) {
        simplifier.SetProjectionTarget(context.input);
        simplifier.GeometricErrorConstraint = Simplification::EGeometricErrorCriteria::PredictedPointToProjectionTarget;
        simplifier.GeometricErrorTolerance = tolerance;
    }

    switch (o.target) {
    case AGES_GEOM_SIMPLIFY_VERTICES:
        simplifier.SimplifyToVertexCount(o.target_count);
        break;
    case AGES_GEOM_SIMPLIFY_MAX_ERROR:
        // Unreal Engine's MaxError is a squared quadric error.
        simplifier.SimplifyToMaxError(o.max_error * o.max_error);
        break;
    case AGES_GEOM_SIMPLIFY_EDGE_LENGTH:
        simplifier.SimplifyToEdgeLength(o.min_edge_length);
        break;
    case AGES_GEOM_SIMPLIFY_PLANAR:
        simplifier.SimplifyToMinimalPlanar(o.planar_angle_deg > 0.0 ? o.planar_angle_deg : 0.1);
        break;
    default:  // AGES_GEOM_SIMPLIFY_TRIANGLES
        simplifier.SimplifyToTriangleCount(o.target_count);
        break;
    }
}

bool target_reached(const ages_geom_simplify_opts& o, const FDynamicMesh3& mesh)
{
    switch (o.target) {
    case AGES_GEOM_SIMPLIFY_TRIANGLES:
        return mesh.TriangleCount() <= FMath::Max(1, o.target_count);
    case AGES_GEOM_SIMPLIFY_VERTICES:
        return mesh.VertexCount() <= FMath::Max(3, o.target_count);
    case AGES_GEOM_SIMPLIFY_EDGE_LENGTH:
        for (int eid : mesh.EdgeIndicesItr()) {
            const FIndex2i v = mesh.GetEdgeV(eid);
            if (DistanceSquared(mesh.GetVertex(v.A), mesh.GetVertex(v.B)) <= o.min_edge_length * o.min_edge_length)
                return false;
        }
        return true;
    default:  // the error limit or the planarity is the target
        return true;
    }
}

/* ---- UVs ------------------------------------------------------------------ */

constexpr int32_t kMaxResolution = 8192;
constexpr float kMaxGutter = 256.0f;
constexpr float kMaxInputUV = 1e6f;  // beyond this the packers overflow

// Unwrapping and packing run on positions moved into a unit box and restored
// afterwards: the chart builders work in float and fail (or never finish) on
// extreme sizes. Lengths from the host divide by extent().
class UnitPositions {
public:
    explicit UnitPositions(FDynamicMesh3& mesh) : mesh_(mesh)
    {
        const FAxisAlignedBox3d bounds = mesh.GetBounds();
        const double size = bounds.MaxDim();
        if (size > 0.0 && isfinite(size)) extent_ = size;
        const FVector3d centre = bounds.Center();
        saved_.SetNum(mesh.MaxVertexID());
        for (int vid : mesh.VertexIndicesItr()) {
            saved_[vid] = mesh.GetVertex(vid);
            mesh.SetVertex(vid, (saved_[vid] - centre) / extent_);
        }
    }
    ~UnitPositions()
    {
        for (int vid : mesh_.VertexIndicesItr()) mesh_.SetVertex(vid, saved_[vid]);
    }
    UnitPositions(const UnitPositions&) = delete;
    UnitPositions& operator=(const UnitPositions&) = delete;
    double extent() const { return extent_; }

private:
    FDynamicMesh3& mesh_;
    TArray<FVector3d> saved_;
    double extent_ = 1.0;
};

bool valid_pack_settings(int32_t resolution, float gutter)
{
    return resolution >= 0 && resolution <= kMaxResolution && finite_non_negative(gutter) && gutter <= kMaxGutter;
}

// The triangles that have UVs in the overlay.
TArray<int32> set_triangles(const FDynamicMesh3& mesh, const FDynamicMeshUVOverlay& overlay)
{
    TArray<int32> triangles;
    triangles.Reserve(mesh.TriangleCount());
    for (int tid : mesh.TriangleIndicesItr()) {
        if (overlay.IsSetTriangle(tid)) triangles.Add(tid);
    }
    return triangles;
}

// UV islands: set triangles connected across edges that are not UV seams.
void find_uv_islands(const FDynamicMesh3& mesh, const FDynamicMeshUVOverlay& overlay,
                     FMeshConnectedComponents& islands)
{
    islands.FindConnectedTriangles(set_triangles(mesh, overlay),
                                   [&overlay](int32 a, int32 b) { return overlay.AreTrianglesConnected(a, b); });
}

// Finite and of a size the packers can take.
bool usable_uvs(const FDynamicMeshUVOverlay& overlay)
{
    for (int eid : overlay.ElementIndicesItr()) {
        const FVector2f uv = overlay.GetElement(eid);
        if (!(fabsf(uv.X) <= kMaxInputUV) || !(fabsf(uv.Y) <= kMaxInputUV)) return false;
    }
    return true;
}

bool pack_overlay(const FDynamicMesh3& mesh, FDynamicMeshUVOverlay& overlay, int32_t resolution, float gutter,
                  uint32_t flags)
{
    FDynamicMeshUVPacker packer(&overlay, MakeUnique<TArray<int32>>(set_triangles(mesh, overlay)));
    packer.TextureResolution = resolution ? resolution : 512;
    packer.GutterSize = gutter > 0.0f ? gutter : 1.0f;
    packer.bPreserveScale = (flags & AGES_GEOM_PACK_PRESERVE_SCALE) != 0;
    packer.bPreserveRotation = (flags & AGES_GEOM_PACK_PRESERVE_ROTATION) != 0;
    packer.bAllowFlips = (flags & AGES_GEOM_PACK_ALLOW_FLIPS) != 0;
    packer.bScaleIslandsByWorldSpaceTexelRatio = (flags & AGES_GEOM_PACK_TEXEL_RATIO) != 0;
    return packer.StandardPack();
}

void flip_v(FDynamicMeshUVOverlay& overlay, const TArray<int32>& elements)
{
    for (int32 eid : elements) {
        const FVector2f uv = overlay.GetElement(eid);
        overlay.SetElement(eid, FVector2f(uv.X, 1.0f - uv.Y));
    }
}

TArray<int32> all_elements(const FDynamicMeshUVOverlay& overlay)
{
    TArray<int32> elements;
    for (int eid : overlay.ElementIndicesItr()) elements.Add(eid);
    return elements;
}

// Chart segmentation, parameterization and packing by xatlas.
ages_result unwrap_atlas(const ages_geom_unwrap_opts& o, double extent, FProgressCancel* progress,
                         const FDynamicMesh3& mesh, FDynamicMeshUVOverlay& overlay)
{
    const bool use_input = (o.flags & AGES_GEOM_UNWRAP_USE_INPUT_UVS) != 0;
    // xatlas vertices are the mesh vertices, or the UV elements when starting
    // from the current charts.
    TArray<FVector3f> positions;
    TArray<FVector2f> input_uvs;
    TArray<int32> source_vertex;
    TArray<int32> source_to_atlas;
    source_to_atlas.Init(-1, use_input ? overlay.MaxElementID() : mesh.MaxVertexID());
    TArray<int32> indices;
    TArray<int32> triangles;
    indices.Reserve(3 * mesh.TriangleCount());
    triangles.Reserve(mesh.TriangleCount());
    double area = 0.0;
    for (int tid : mesh.TriangleIndicesItr()) {
        if (use_input && !overlay.IsSetTriangle(tid)) return AGES_ERR_STATE;
        const FIndex3i tri = mesh.GetTriangle(tid);
        const FIndex3i source = use_input ? overlay.GetTriangle(tid) : tri;
        int32 corner[3];
        for (int j = 0; j < 3; ++j) {
            int32& index = source_to_atlas[source[j]];
            if (index < 0) {
                index = positions.Num();
                positions.Add(FVector3f(mesh.GetVertex(tri[j])));
                source_vertex.Add(tri[j]);
                if (use_input) input_uvs.Add(overlay.GetElement(source[j]));
            }
            corner[j] = index;
        }
        // b and c swapped: xatlas takes cross(b - a, c - a) as outward.
        indices.Add(corner[0]);
        indices.Add(corner[2]);
        indices.Add(corner[1]);
        triangles.Add(tid);
        area += mesh.GetTriArea(tid);
    }
    if (!(area > 0.0) || !isfinite(area)) return AGES_GEOM_ERR_FAILED;

    XAtlasWrapper::XAtlasChartOptions chart;
    // 0 means unlimited to xatlas, so a limit never rounds down to it.
    if (o.max_chart_area > 0.0f)
        chart.MaxChartArea = (float)FMath::Max(o.max_chart_area / (extent * extent), 1e-12);
    if (o.max_boundary_length > 0.0f)
        chart.MaxBoundaryLength = (float)FMath::Max(o.max_boundary_length / extent, 1e-6);
    if (o.normal_deviation_weight > 0.0f) chart.NormalDeviationWeight = o.normal_deviation_weight;
    if (o.roundness_weight > 0.0f) chart.RoundnessWeight = o.roundness_weight;
    if (o.straightness_weight > 0.0f) chart.StraightnessWeight = o.straightness_weight;
    if (o.normal_seam_weight > 0.0f) chart.NormalSeamWeight = o.normal_seam_weight;
    if (o.texture_seam_weight > 0.0f) chart.TextureSeamWeight = o.texture_seam_weight;
    if (o.max_cost > 0.0f) chart.MaxCost = o.max_cost;
    if (o.max_iterations > 0) chart.MaxIterations = (uint32_t)o.max_iterations;
    chart.bUseInputMeshUvs = use_input;
    chart.bFixWinding = (o.flags & AGES_GEOM_UNWRAP_FIX_WINDING) != 0;

    XAtlasWrapper::XAtlasPackOptions pack;
    const int32_t resolution = o.resolution ? o.resolution : 512;
    pack.Padding = (uint32_t)ceilf(o.gutter > 0.0f ? o.gutter : 1.0f);
    if (o.texels_per_unit > 0.0f) {
        // The atlas grows to fit; refuse sizes that would not fit in memory.
        const double density = (double)o.texels_per_unit * extent;  // texels per unit box
        if (!(density <= kMaxResolution) || !(area * density * density <= (double)kMaxResolution * kMaxResolution))
            return AGES_GEOM_ERR_TOO_LARGE;
        pack.TexelsPerUnit = (float)density;
        pack.Resolution = 0;
    } else {
        pack.Resolution = (uint32_t)resolution;
    }

    XAtlasWrapper::FAtlas atlas;
    const bool ok = XAtlasWrapper::ComputeAtlas(indices, positions, use_input ? &input_uvs : nullptr, chart, pack,
                                                progress, atlas);
    if (progress->Cancelled()) return AGES_GEOM_ERR_CANCELLED;
    if (!ok || atlas.Indices.Num() != indices.Num()) return AGES_GEOM_ERR_FAILED;

    // Uniform scale: into [0, 1], or to mesh units when not packing.
    float scale = 1.0f / (float)FMath::Max(atlas.Width, atlas.Height);
    if ((o.flags & AGES_GEOM_UNWRAP_NO_PACK) && atlas.TexelsPerUnit > 0.0f)
        scale = (float)(extent / atlas.TexelsPerUnit);

    overlay.ClearElements();
    TArray<int32> element;
    element.Init(-1, atlas.UVs.Num());
    for (int i = 0; i < triangles.Num(); ++i) {
        const FIndex3i tri = mesh.GetTriangle(triangles[i]);
        FIndex3i uv_tri;
        // Undo the swap: corner j of the mesh triangle is atlas corner order[j].
        const int order[3] = {0, 2, 1};
        for (int j = 0; j < 3; ++j) {
            const int32 out = atlas.Indices[3 * i + order[j]];
            if (out < 0 || out >= atlas.UVs.Num() || source_vertex[atlas.SourceVertex[out]] != tri[j])
                return AGES_ERR_INTERNAL;
            if (element[out] < 0) element[out] = overlay.AppendElement(atlas.UVs[out] * scale);
            uv_tri[j] = element[out];
        }
        if (overlay.SetTriangle(triangles[i], uv_tri) != EMeshResult::Ok) return AGES_ERR_INTERNAL;
    }
    return AGES_OK;
}

ages_result unwrap_patches(const ages_geom_unwrap_opts& o, FProgressCancel* progress, FDynamicMesh3& mesh,
                           FDynamicMeshUVOverlay& overlay)
{
    FPatchBasedMeshUVGenerator generator;
    if (o.target_patches > 0) generator.TargetPatchCount = o.target_patches;
    if (o.min_patch_size > 0) generator.MinPatchSize = o.min_patch_size;
    if (o.merging_threshold > 0.0f) generator.MergingThreshold = o.merging_threshold;
    if (o.max_normal_deviation_deg > 0.0f) generator.MaxNormalDeviationDeg = o.max_normal_deviation_deg;
    generator.bNormalWeightedPatches = (o.flags & AGES_GEOM_UNWRAP_NO_NORMAL_WEIGHT) == 0;
    generator.bAutoPack = false;
    const FGeometryResult result = generator.AutoComputeUVs(mesh, overlay, progress);
    if (progress->Cancelled()) return AGES_GEOM_ERR_CANCELLED;
    return result.HasFailed() ? AGES_GEOM_ERR_FAILED : AGES_OK;
}

void unwrap_box(const ages_geom_unwrap_opts& o, double extent, FDynamicMesh3& mesh, FDynamicMeshUVOverlay& overlay)
{
    const FAxisAlignedBox3d bounds = mesh.GetBounds();
    double size = o.box_size > 0.0f ? (double)o.box_size / extent : bounds.MaxDim();
    if (!(size > 0.0)) size = 1.0;
    TArray<int32> triangles;
    for (int tid : mesh.TriangleIndicesItr()) triangles.Add(tid);
    FDynamicMeshUVEditor editor(&mesh, &overlay);
    editor.SetTriangleUVsFromBoxProjection(
        triangles, [](const FVector3d& p) { return p; }, FFrame3d(bounds.Center()), FVector3d(size, size, size), 2);
}

// Free-boundary conformal map of every existing UV island. Writes the elements
// of the solved islands to generated.
ages_result unwrap_conformal(bool spectral, FProgressCancel* progress, FDynamicMesh3& mesh,
                             FDynamicMeshUVOverlay& overlay, TArray<int32>& generated)
{
    FMeshConnectedComponents islands(&mesh);
    find_uv_islands(mesh, overlay, islands);
    if (islands.Num() == 0) return AGES_ERR_STATE;
    FDynamicMeshUVEditor editor(&mesh, &overlay);
    TArray<bool> seen;
    seen.Init(false, overlay.MaxElementID());
    for (int i = 0; i < islands.Num(); ++i) {
        if (progress->Cancelled()) return AGES_GEOM_ERR_CANCELLED;
        const TArray<int32>& triangles = islands.GetComponent(i).Indices;
        const bool ok = spectral
            ? editor.SetTriangleUVsFromFreeBoundarySpectralConformal(triangles, true, false)
            : editor.SetTriangleUVsFromFreeBoundaryConformal(triangles, true);
        // A closed or degenerate island has no free-boundary map.
        if (!ok) return AGES_GEOM_ERR_FAILED;
        for (int32 tid : triangles) {
            const FIndex3i tri = overlay.GetTriangle(tid);
            for (int j = 0; j < 3; ++j) {
                if (seen[tri[j]]) continue;
                seen[tri[j]] = true;
                generated.Add(tri[j]);
            }
        }
    }
    return AGES_OK;
}

}  // namespace

namespace api {

ages_result AGES_CALL op_simplify(ages_plugin_ctx* ctx, const ages_geom_simplify_opts* opts,
                                  const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(opts, AGES_GEOM_SIMPLIFY_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    const uint32_t known_flags = AGES_GEOM_SIMPLIFY_NO_PRESERVE_BOUNDARY | AGES_GEOM_SIMPLIFY_NO_SEAM_COLLAPSE |
                                 AGES_GEOM_SIMPLIFY_PREVENT_TINY_TRIANGLES |
                                 AGES_GEOM_SIMPLIFY_LIMIT_SEAM_MOVEMENT | AGES_GEOM_SIMPLIFY_RETAIN_QUADRICS |
                                 AGES_GEOM_SIMPLIFY_GEOMETRIC_CHECK | AGES_GEOM_SIMPLIFY_REGULARIZE_POSITION;
    if (opts->target < AGES_GEOM_SIMPLIFY_TRIANGLES || opts->target > AGES_GEOM_SIMPLIFY_PLANAR ||
        opts->quadric < AGES_GEOM_QUADRIC_ATTRIBUTE || opts->quadric > AGES_GEOM_QUADRIC_VOLUME ||
        opts->collapse_mode < AGES_GEOM_COLLAPSE_OPTIMAL || opts->collapse_mode > AGES_GEOM_COLLAPSE_AVERAGE ||
        (opts->flags & ~known_flags) || opts->target_count < 0 || !valid_edge_flags(opts->mesh_boundary) ||
        !valid_edge_flags(opts->group_boundary) || !valid_edge_flags(opts->material_boundary) ||
        !finite_non_negative(opts->max_error) || !finite_non_negative(opts->min_edge_length) ||
        !finite_non_negative(opts->planar_angle_deg) || !finite_non_negative(opts->regularize_weight) ||
        !finite_non_negative(opts->geometric_tolerance)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* in_object = nullptr;
    MeshObject* out_object = nullptr;
    r = find_in_out(ctx, opts->mesh, opts->out, in_object, out_object);
    if (r != AGES_OK) return r;

    const FDynamicMesh3& source = in_object->Mesh;  // untouched until commit()
    MeshEdit edit(ctx, *out_object);
    FDynamicMesh3& mesh = edit.start_from(source);

    const bool want_report = c_exec && c_exec->report;
    const bool check_geometry =
        opts->target == AGES_GEOM_SIMPLIFY_MAX_ERROR || (opts->flags & AGES_GEOM_SIMPLIFY_GEOMETRIC_CHECK);
    FDynamicMeshAABBTree3 tree(&source, (check_geometry || want_report) && source.TriangleCount() > 0);
    FMeshProjectionTarget input(&source, &tree);

    if (mesh.TriangleCount() > 0) {
        // The attribute quadrics read per-vertex normals when there is no normal layer.
        const bool temporary_normals =
            (!mesh.HasAttributes() || mesh.Attributes()->NumNormalLayers() == 0) && !mesh.HasVertexNormals();
        if (temporary_normals) FMeshNormals::QuickComputeVertexNormals(mesh);

        const SimplifyContext context{*opts, exec.progress(), &input};
        switch (opts->quadric) {
        case AGES_GEOM_QUADRIC_ATTRIBUTE_V2:
            run_simplify<TMeshSimplification<FAttrBasedQuadricErrorV2d> >(context, mesh);
            break;
        case AGES_GEOM_QUADRIC_PLAIN:
            run_simplify<FQEMSimplification>(context, mesh);
            break;
        case AGES_GEOM_QUADRIC_VOLUME:
            run_simplify<FVolPresMeshSimplification>(context, mesh);
            break;
        default:
            run_simplify<FAttrMeshSimplification>(context, mesh);
            break;
        }
        if (temporary_normals) mesh.DiscardVertexNormals();
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    if (!target_reached(*opts, mesh)) exec.warn(AGES_GEOM_WARN_TARGET_NOT_REACHED);
    exec.count(0, mesh.TriangleCount());
    exec.count(1, mesh.VertexCount());
    if (want_report && source.TriangleCount() > 0) exec.value(0, deviation(mesh, tree));

    edit.commit();
    return exec.success();
}

ages_result AGES_CALL op_remesh(ages_plugin_ctx* ctx, const ages_geom_remesh_opts* opts, const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(opts, AGES_GEOM_REMESH_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    const uint32_t known_flags = AGES_GEOM_REMESH_NO_FLIPS | AGES_GEOM_REMESH_NO_SPLITS |
                                 AGES_GEOM_REMESH_NO_COLLAPSES | AGES_GEOM_REMESH_NO_SMOOTHING |
                                 AGES_GEOM_REMESH_PREVENT_NORMAL_FLIPS | AGES_GEOM_REMESH_PREVENT_TINY_TRIANGLES |
                                 AGES_GEOM_REMESH_NO_REPROJECT | AGES_GEOM_REMESH_QUEUE;
    if (!finite_non_negative(opts->target_edge_length) || !finite_non_negative(opts->smooth_speed) ||
        opts->smooth_speed > 1.0 || opts->passes < 0 || opts->smooth_type < AGES_GEOM_SMOOTH_UNIFORM ||
        opts->smooth_type > AGES_GEOM_SMOOTH_MEAN_VALUE || opts->flip_metric < AGES_GEOM_FLIP_OPTIMAL_VALENCE ||
        opts->flip_metric > AGES_GEOM_FLIP_MIN_EDGE_LENGTH || (opts->flags & ~known_flags) ||
        !valid_edge_flags(opts->mesh_boundary) || !valid_edge_flags(opts->group_boundary) ||
        !valid_edge_flags(opts->material_boundary)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* in_object = nullptr;
    MeshObject* out_object = nullptr;
    r = find_in_out(ctx, opts->mesh, opts->out, in_object, out_object);
    if (r != AGES_OK) return r;

    const FDynamicMesh3& source = in_object->Mesh;  // untouched until commit()
    double target = opts->target_edge_length;
    if (target == 0.0 && source.EdgeCount() > 0) {
        double total = 0.0;
        for (int eid : source.EdgeIndicesItr()) {
            const FIndex2i v = source.GetEdgeV(eid);
            total += Distance(source.GetVertex(v.A), source.GetVertex(v.B));
        }
        target = total / source.EdgeCount();
    }
    // Refuse a target whose triangle count would not fit a mesh.
    double area = 0.0;
    for (int tid : source.TriangleIndicesItr()) area += source.GetTriArea(tid);
    if (target > 0.0 && area / (0.433 * target * target) > (double)AGES_GEOM_MAX_TRIANGLES / 4)
        return AGES_GEOM_ERR_TOO_LARGE;

    MeshEdit edit(ctx, *out_object);
    FDynamicMesh3& mesh = edit.start_from(source);
    const int passes = opts->passes > 0 ? opts->passes : 20;

    if (mesh.TriangleCount() > 0 && target > 0.0) {
        const bool reproject = !(opts->flags & AGES_GEOM_REMESH_NO_REPROJECT);
        FDynamicMeshAABBTree3 tree(&source, reproject);
        FMeshProjectionTarget input(&source, &tree);

        auto configure = [&](FRemesher& remesher) {
            remesher.Progress = exec.progress();
            remesher.SetTargetEdgeLength(target);
            remesher.bEnableFlips = !(opts->flags & AGES_GEOM_REMESH_NO_FLIPS);
            remesher.bEnableSplits = !(opts->flags & AGES_GEOM_REMESH_NO_SPLITS);
            remesher.bEnableCollapses = !(opts->flags & AGES_GEOM_REMESH_NO_COLLAPSES);
            remesher.bEnableSmoothing = !(opts->flags & AGES_GEOM_REMESH_NO_SMOOTHING);
            remesher.bPreventNormalFlips = (opts->flags & AGES_GEOM_REMESH_PREVENT_NORMAL_FLIPS) != 0;
            remesher.bPreventTinyTriangles = (opts->flags & AGES_GEOM_REMESH_PREVENT_TINY_TRIANGLES) != 0;
            remesher.SmoothSpeedT = opts->smooth_speed > 0.0 ? opts->smooth_speed : 0.1;
            remesher.SmoothType = static_cast<FRemesher::ESmoothTypes>(opts->smooth_type);
            remesher.FlipMetric = static_cast<FRemesher::EFlipMetric>(opts->flip_metric);
            if (reproject) {
                remesher.SetProjectionTarget(&input);
                remesher.ProjectionMode = FRemesher::ETargetProjectionMode::AfterRefinement;
            }
            constrain(remesher, mesh, opts->mesh_boundary, opts->group_boundary, opts->material_boundary,
                      /*allow_seam_smoothing*/ true, /*allow_seam_collapse*/ false);
        };

        if (opts->flags & AGES_GEOM_REMESH_QUEUE) {
            FQueueRemesher remesher(&mesh);
            configure(remesher);
            remesher.MaxRemeshIterations = passes;
            remesher.BasicRemeshPass();
        } else {
            FRemesher remesher(&mesh);
            configure(remesher);
            for (int pass = 0; pass < passes && !exec.cancelled(); ++pass) remesher.BasicRemeshPass();
        }
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    exec.count(0, mesh.TriangleCount());
    exec.count(1, passes);
    edit.commit();
    return exec.success();
}

ages_result AGES_CALL op_normals(ages_plugin_ctx* ctx, const ages_geom_normals_opts* opts,
                                 const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(opts, AGES_GEOM_NORMALS_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    const uint32_t known_flags =
        AGES_GEOM_NORMALS_NO_AREA_WEIGHT | AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT | AGES_GEOM_NORMALS_INVERT;
    if (opts->topology < AGES_GEOM_NORMALS_KEEP_TOPOLOGY || opts->topology > AGES_GEOM_NORMALS_SPLIT_GROUPS)
        return AGES_ERR_INVALID_ARG;
    if (opts->flags & ~known_flags) return AGES_ERR_INVALID_ARG;
    if (!(opts->split_angle_deg >= 0.0f && opts->split_angle_deg <= 180.0f)) return AGES_ERR_INVALID_ARG;
    MeshObject* object = find_mesh(ctx, opts->mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;

    MeshEdit edit(ctx, *object);
    FDynamicMesh3& mesh = edit.start_from(object->Mesh);
    enable_attributes(mesh);
    if (mesh.Attributes()->NumNormalLayers() < 1) mesh.Attributes()->SetNumNormalLayers(1);
    FDynamicMeshNormalOverlay* overlay = mesh.Attributes()->PrimaryNormals();

    switch (opts->topology) {
    case AGES_GEOM_NORMALS_KEEP_TOPOLOGY:
        if (overlay->ElementCount() == 0) FMeshNormals::InitializeOverlayToPerVertexNormals(overlay, false);
        break;
    case AGES_GEOM_NORMALS_PER_VERTEX:
        FMeshNormals::InitializeOverlayToPerVertexNormals(overlay, false);
        break;
    case AGES_GEOM_NORMALS_PER_TRIANGLE:
        FMeshNormals::InitializeOverlayToPerTriangleNormals(overlay);
        break;
    case AGES_GEOM_NORMALS_SPLIT_ANGLE:
        FMeshNormals::InitializeOverlayTopologyFromOpeningAngle(
            &mesh, overlay, opts->split_angle_deg > 0.0f ? opts->split_angle_deg : 60.0);
        break;
    default:  // AGES_GEOM_NORMALS_SPLIT_GROUPS
        if (mesh.HasTriangleGroups()) {
            FMeshNormals::InitializeOverlayTopologyFromFaceGroups(&mesh, overlay);
        } else {
            FMeshNormals::InitializeOverlayToPerVertexNormals(overlay, false);
        }
        break;
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    FMeshNormals normals(&mesh);
    normals.RecomputeOverlayNormals(overlay, !(opts->flags & AGES_GEOM_NORMALS_NO_AREA_WEIGHT),
                                    !(opts->flags & AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT));
    normals.CopyToOverlay(overlay, (opts->flags & AGES_GEOM_NORMALS_INVERT) != 0);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    edit.commit();
    return exec.success();
}

ages_result AGES_CALL op_tangents(ages_plugin_ctx* ctx, const ages_geom_tangents_opts* opts,
                                  const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(opts, AGES_GEOM_TANGENTS_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    if (opts->method < AGES_GEOM_TANGENTS_MIKKT || opts->method > AGES_GEOM_TANGENTS_PER_TRIANGLE)
        return AGES_ERR_INVALID_ARG;
    if (opts->flags & ~AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT) return AGES_ERR_INVALID_ARG;
    if (opts->uv_layer < 0 || opts->uv_layer >= (int32_t)AGES_GEOM_MAX_UV_LAYERS) return AGES_ERR_INVALID_ARG;
    MeshObject* object = find_mesh(ctx, opts->mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;

    // Both a normal layer and the UV layer are required.
    const FDynamicMeshAttributeSet* source = object->Mesh.Attributes();
    if (!source || source->NumNormalLayers() < 1 || source->PrimaryNormals()->ElementCount() == 0 ||
        opts->uv_layer >= source->NumUVLayers() || source->GetUVLayer(opts->uv_layer)->ElementCount() == 0) {
        return AGES_ERR_STATE;
    }

    MeshEdit edit(ctx, *object);
    FDynamicMesh3& mesh = edit.start_from(object->Mesh);
    mesh.Attributes()->EnableTangents();
    FMeshTangentsd tangents(&mesh);
    if (opts->method == AGES_GEOM_TANGENTS_MIKKT) {
        if (!DynamicMeshMikkTWrapper::ComputeTangents(tangents, opts->uv_layer)) return AGES_GEOM_ERR_FAILED;
    } else {
        FComputeTangentsOptions options;
        options.bAveraged = opts->method == AGES_GEOM_TANGENTS_AVERAGED;
        options.bAngleWeighted = !(opts->flags & AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT);
        tangents.ComputeTriVertexTangents(mesh.Attributes()->PrimaryNormals(),
                                          mesh.Attributes()->GetUVLayer(opts->uv_layer), options);
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    // MikkT and per-triangle results are stored exactly; the averaged ones weld
    // nearly equal wedges, as Unreal Engine does.
    if (!tangents.CopyToOverlays(mesh, opts->method != AGES_GEOM_TANGENTS_AVERAGED)) return AGES_ERR_INTERNAL;

    edit.commit();
    return exec.success();
}

ages_result AGES_CALL op_unwrap(ages_plugin_ctx* ctx, const ages_geom_unwrap_opts* opts,
                                const ages_geom_exec* c_exec)
{
    ages_result r = check_struct(opts, AGES_GEOM_UNWRAP_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    const uint32_t known_flags = AGES_GEOM_UNWRAP_NO_PACK | AGES_GEOM_UNWRAP_FIX_WINDING |
                                 AGES_GEOM_UNWRAP_USE_INPUT_UVS | AGES_GEOM_UNWRAP_NO_NORMAL_WEIGHT;
    if (opts->method < AGES_GEOM_UNWRAP_ATLAS || opts->method > AGES_GEOM_UNWRAP_BOX || opts->uv_layer < 0 ||
        opts->uv_layer >= (int32_t)AGES_GEOM_MAX_UV_LAYERS || (opts->flags & ~known_flags) ||
        !valid_pack_settings(opts->resolution, opts->gutter) || !finite_non_negative(opts->texels_per_unit) ||
        !finite_non_negative(opts->max_chart_area) || !finite_non_negative(opts->max_boundary_length) ||
        !finite_non_negative(opts->normal_deviation_weight) || !finite_non_negative(opts->roundness_weight) ||
        !finite_non_negative(opts->straightness_weight) || !finite_non_negative(opts->normal_seam_weight) ||
        !finite_non_negative(opts->texture_seam_weight) || !finite_non_negative(opts->max_cost) ||
        opts->max_iterations < 0 || opts->max_iterations > 64 || opts->target_patches < 0 ||
        opts->min_patch_size < 0 || !finite_non_negative(opts->merging_threshold) ||
        !finite_non_negative(opts->max_normal_deviation_deg) || !finite_non_negative(opts->box_size)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* object = nullptr;
    MeshObject* unused = nullptr;
    r = find_in_out(ctx, opts->mesh, ages_geom_mesh{}, object, unused);
    if (r != AGES_OK) return r;

    const bool conformal =
        opts->method == AGES_GEOM_UNWRAP_CONFORMAL || opts->method == AGES_GEOM_UNWRAP_SPECTRAL;
    const bool needs_input = conformal || (opts->method == AGES_GEOM_UNWRAP_ATLAS &&
                                           (opts->flags & AGES_GEOM_UNWRAP_USE_INPUT_UVS));
    const FDynamicMesh3& source = object->Mesh;
    if (needs_input) {
        if (!source.HasAttributes() || opts->uv_layer >= source.Attributes()->NumUVLayers()) return AGES_ERR_STATE;
        // The conformal methods read only which corners share a UV element.
        if (!conformal && !usable_uvs(*source.Attributes()->GetUVLayer(opts->uv_layer))) return AGES_GEOM_ERR_FAILED;
    }

    MeshEdit edit(ctx, *object);
    FDynamicMesh3& mesh = edit.start_from(source);
    if (mesh.TriangleCount() == 0) return needs_input ? AGES_ERR_STATE : exec.success();

    enable_attributes(mesh);
    if (opts->uv_layer >= mesh.Attributes()->NumUVLayers()) mesh.Attributes()->SetNumUVLayers(opts->uv_layer + 1);
    FDynamicMeshUVOverlay& overlay = *mesh.Attributes()->GetUVLayer(opts->uv_layer);

    TArray<int32> generated;
    double extent = 1.0;
    {
        const UnitPositions unit(mesh);
        extent = unit.extent();
        switch (opts->method) {
        case AGES_GEOM_UNWRAP_ATLAS:
            r = unwrap_atlas(*opts, extent, exec.progress(), mesh, overlay);
            break;
        case AGES_GEOM_UNWRAP_PATCHES:
            r = unwrap_patches(*opts, exec.progress(), mesh, overlay);
            break;
        case AGES_GEOM_UNWRAP_BOX:
            unwrap_box(*opts, extent, mesh, overlay);
            break;
        default:
            r = unwrap_conformal(opts->method == AGES_GEOM_UNWRAP_SPECTRAL, exec.progress(), mesh, overlay,
                                 generated);
            break;
        }
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    if (r != AGES_OK) return r;
    if (!conformal) generated = all_elements(overlay);

    // Every method orients charts as Unreal Engine's generators do, with v
    // down; a bottom-left origin takes 1 - v (DESIGN 8.4). Charts then read
    // unmirrored on a left-handed host; the contract does not declare
    // handedness.
    if (ctx->config.uv_origin == AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT) flip_v(overlay, generated);

    // Patches left unpacked are in mesh units; they were computed in a unit box.
    if (opts->method == AGES_GEOM_UNWRAP_PATCHES && (opts->flags & AGES_GEOM_UNWRAP_NO_PACK)) {
        for (int32 eid : generated) overlay.SetElement(eid, overlay.GetElement(eid) * (float)extent);
    }
    // xatlas has packed already.
    if (opts->method != AGES_GEOM_UNWRAP_ATLAS && !(opts->flags & AGES_GEOM_UNWRAP_NO_PACK)) {
        const UnitPositions unit(mesh);
        if (!usable_uvs(overlay) || !pack_overlay(mesh, overlay, opts->resolution, opts->gutter, 0))
            return AGES_GEOM_ERR_FAILED;
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    FMeshConnectedComponents islands(&mesh);
    find_uv_islands(mesh, overlay, islands);
    exec.count(0, islands.Num());

    edit.commit();
    return exec.success();
}

ages_result AGES_CALL op_pack_uvs(ages_plugin_ctx* ctx, const ages_geom_pack_opts* opts,
                                  const ages_geom_exec* c_exec)
{
    ages_result r = check_struct(opts, AGES_GEOM_PACK_OPTS_VERSION);
    if (r != AGES_OK) return r;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();

    const uint32_t known_flags = AGES_GEOM_PACK_PRESERVE_SCALE | AGES_GEOM_PACK_PRESERVE_ROTATION |
                                 AGES_GEOM_PACK_ALLOW_FLIPS | AGES_GEOM_PACK_TEXEL_RATIO;
    if (opts->uv_layer < 0 || opts->uv_layer >= (int32_t)AGES_GEOM_MAX_UV_LAYERS || (opts->flags & ~known_flags) ||
        !valid_pack_settings(opts->resolution, opts->gutter)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* object = nullptr;
    MeshObject* unused = nullptr;
    r = find_in_out(ctx, opts->mesh, ages_geom_mesh{}, object, unused);
    if (r != AGES_OK) return r;
    const FDynamicMesh3& source = object->Mesh;
    if (!source.HasAttributes() || opts->uv_layer >= source.Attributes()->NumUVLayers()) return AGES_ERR_STATE;
    if (!usable_uvs(*source.Attributes()->GetUVLayer(opts->uv_layer))) return AGES_GEOM_ERR_FAILED;

    MeshEdit edit(ctx, *object);
    FDynamicMesh3& mesh = edit.start_from(source);
    FDynamicMeshUVOverlay& overlay = *mesh.Attributes()->GetUVLayer(opts->uv_layer);
    FMeshConnectedComponents islands(&mesh);
    find_uv_islands(mesh, overlay, islands);
    if (islands.Num() == 0) return AGES_ERR_STATE;
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    {
        const UnitPositions unit(mesh);
        if (!pack_overlay(mesh, overlay, opts->resolution, opts->gutter, opts->flags)) return AGES_GEOM_ERR_FAILED;
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    exec.count(0, islands.Num());

    edit.commit();
    return exec.success();
}

}  // namespace api

}  // namespace geom
}  // namespace ages
