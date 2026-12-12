// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Booleans, cuts, repair and hulls (track B).

// GCC reports false -Warray-bounds / -Wstringop-overflow through the inlined triangle-triangle
// intersection of the AABB tree (IntrTriangle2Triangle2.h).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif

#include "ops_internal.hpp"

#include "CompGeom/ConvexHull3.h"
#include "ConstrainedDelaunay2.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicSubmesh3.h"
#include "DynamicMeshEditor.h"
#include "MeshBoundaryLoops.h"
#include "Operations/HoleFillUtil.h"
#include "Operations/MeshBoolean.h"
#include "Operations/MeshPlaneCut.h"
#include "Operations/MeshSelfUnion.h"
#include "Operations/MinimalHoleFiller.h"
#include "Operations/PlanarHoleFiller.h"
#include "Operations/SimpleHoleFiller.h"
#include "Operations/SmoothHoleFiller.h"
#include "Operations/RepairOrientation.h"
#include "Selections/MeshConnectedComponents.h"

namespace ages {
namespace geom {
namespace {

bool is_finite3(const ages_vec3& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

// Finite and not negative: the form every "0 = default" tolerance takes.
bool is_tolerance(double v)
{
    return __builtin_isfinite(v) && v >= 0.0;
}

double or_default(double v, double fallback)
{
    return v == 0.0 ? fallback : v;
}

int32 count_boundary_edges(const FDynamicMesh3& mesh)
{
    int32 count = 0;
    for (int32 eid : mesh.EdgeIndicesItr()) count += mesh.IsBoundaryEdge(eid) ? 1 : 0;
    return count;
}

// The per-triangle integer an AGES_GEOM_KEY_* names. A mesh without that layer
// reads as 0 everywhere.
int32 triangle_key(const FDynamicMesh3& mesh, int32 key, int32 tid)
{
    if (key == AGES_GEOM_KEY_GROUP) return mesh.HasTriangleGroups() ? mesh.GetTriangleGroup(tid) : 0;
    if (mesh.HasAttributes() && mesh.Attributes()->HasMaterialID()) return mesh.Attributes()->GetMaterialID()->GetValue(tid);
    return 0;
}

void ensure_key_layer(FDynamicMesh3& mesh, int32 key)
{
    if (key == AGES_GEOM_KEY_GROUP) {
        if (!mesh.HasTriangleGroups()) mesh.EnableTriangleGroups(0);
        return;
    }
    if (!mesh.HasAttributes()) mesh.EnableAttributes();
    if (!mesh.Attributes()->HasMaterialID()) mesh.Attributes()->EnableMaterialID();
}

void set_triangle_key(FDynamicMesh3& mesh, int32 key, int32 tid, int32 value)
{
    if (key == AGES_GEOM_KEY_GROUP) {
        mesh.SetTriangleGroup(tid, value);
    } else {
        mesh.Attributes()->GetMaterialID()->SetValue(tid, value);
    }
}

/* ---- plane cut ------------------------------------------------------------- */

struct CutCounts {
    int64 loops = 0;
    int64 open = 0;
};

// Gives every cap triangle the material of the surface it closes: seeded from
// the triangles across the cut edges, then spread over the cap.
void spread_material(FDynamicMesh3& mesh, const TArray<int32>& caps, const TSet<int32>& cap_set)
{
    FDynamicMeshMaterialAttribute* material = mesh.Attributes()->GetMaterialID();
    TArray<int32> queue;
    TSet<int32> done;
    for (int32 tid : caps) {
        const FIndex3i neighbours = mesh.GetTriNeighbourTris(tid);
        for (int j = 0; j < 3; ++j) {
            const int32 other = neighbours[j];
            if (other >= 0 && !cap_set.Contains(other)) {
                material->SetValue(tid, material->GetValue(other));
                done.Add(tid);
                queue.Add(tid);
                break;
            }
        }
    }
    for (int32 i = 0; i < queue.Num(); ++i) {
        const int32 tid = queue[i];
        const FIndex3i neighbours = mesh.GetTriNeighbourTris(tid);
        for (int j = 0; j < 3; ++j) {
            const int32 other = neighbours[j];
            if (other >= 0 && cap_set.Contains(other) && !done.Contains(other)) {
                material->SetValue(other, material->GetValue(tid));
                done.Add(other);
                queue.Add(other);
            }
        }
    }
}

// One polygroup per edge-connected cap region, unless the options name one.
void group_caps(FDynamicMesh3& mesh, const TArray<int32>& caps, const TSet<int32>& cap_set, int32 cap_group)
{
    if (cap_group >= 0) {
        if (!mesh.HasTriangleGroups()) mesh.EnableTriangleGroups(0);
        for (int32 tid : caps) mesh.SetTriangleGroup(tid, cap_group);
        return;
    }
    if (!mesh.HasTriangleGroups()) return;
    TSet<int32> done;
    TArray<int32> stack;
    for (int32 seed : caps) {
        if (done.Contains(seed)) continue;
        const int32 group = mesh.AllocateTriangleGroup();
        stack.Add(seed);
        done.Add(seed);
        while (stack.Num() > 0) {
            const int32 tid = stack.Pop();
            mesh.SetTriangleGroup(tid, group);
            const FIndex3i neighbours = mesh.GetTriNeighbourTris(tid);
            for (int j = 0; j < 3; ++j) {
                const int32 other = neighbours[j];
                if (other >= 0 && cap_set.Contains(other) && !done.Contains(other)) {
                    done.Add(other);
                    stack.Add(other);
                }
            }
        }
    }
}

// Cap UVs live on layer 0 only. The generator's v grows downward; flip it for
// hosts whose v grows upward.
void fix_cap_uvs(FDynamicMesh3& mesh, const TArray<int32>& caps, bool keep_uvs, bool flip_v)
{
    if (!mesh.HasAttributes()) return;
    for (int32 layer = 0; layer < mesh.Attributes()->NumUVLayers(); ++layer) {
        FDynamicMeshUVOverlay* uvs = mesh.Attributes()->GetUVLayer(layer);
        if (layer > 0 || !keep_uvs) {
            for (int32 tid : caps) {
                if (uvs->IsSetTriangle(tid)) uvs->UnsetTriangle(tid);
            }
            continue;
        }
        if (!flip_v) continue;
        TSet<int32> flipped;
        for (int32 tid : caps) {
            if (!uvs->IsSetTriangle(tid)) continue;
            const FIndex3i elements = uvs->GetTriangle(tid);
            for (int j = 0; j < 3; ++j) {
                if (flipped.Contains(elements[j])) continue;
                flipped.Add(elements[j]);
                FVector2f uv = uvs->GetElement(elements[j]);
                uv.Y = 1.0f - uv.Y;
                uvs->SetElement(elements[j], uv);
            }
        }
    }
}

// True if an edge of the cut loop is still a boundary edge.
bool is_loop_open(const FDynamicMesh3& mesh, const TArray<int>& vertices)
{
    const int32 count = vertices.Num();
    for (int32 i = 0; i < count; ++i) {
        const int32 a = vertices[i];
        const int32 b = vertices[(i + 1) % count];
        if (!mesh.IsVertex(a) || !mesh.IsVertex(b)) return true;
        const int32 eid = mesh.FindEdge(a, b);
        if (eid >= 0 && mesh.IsBoundaryEdge(eid)) return true;
    }
    return false;
}

// Keeps the side `keep` points to and caps the cut.
void cut_side(FDynamicMesh3& mesh, const FVector3d& point, const FVector3d& keep,
              const ages_geom_plane_cut_opts& opts, bool flip_v, CutCounts& counts)
{
    // The cutter removes the side its normal points to.
    FMeshPlaneCut cut(&mesh, point, -keep);
    cut.PlaneTolerance = or_default(opts.plane_tolerance, 1e-5);
    cut.DegenerateEdgeTol = or_default(opts.degenerate_edge_tol, 1e-12);
    cut.bCollapseDegenerateEdgesOnCut = !(opts.flags & AGES_GEOM_CUT_NO_COLLAPSE_DEGENERATE);
    cut.bSimplifyAlongNewEdges = (opts.flags & AGES_GEOM_CUT_SIMPLIFY_NEW_EDGES) != 0;
    cut.UVScaleFactor = opts.uv_scale == 0.0f ? 1.0f : opts.uv_scale;

    cut.Cut();
    for (const FMeshPlaneCut::FOpenBoundary& boundary : cut.OpenBoundaries) {
        counts.loops += boundary.CutLoops.Num() + boundary.CutSpans.Num();
    }
    if (opts.cap == AGES_GEOM_CAP_NONE) return;

    if (opts.cap == AGES_GEOM_CAP_SIMPLE) {
        cut.SimpleHoleFill();
    } else if (opts.cap == AGES_GEOM_CAP_MINIMAL) {
        cut.MinimalHoleFill();
    } else {
        cut.HoleFill(
            [](const FGeneralPolygon2d& polygon) { return ConstrainedDelaunayTriangulate<double>(polygon); },
            false /* open spans stay open */);
    }

    TArray<int32> caps;
    TSet<int32> cap_set;
    for (const TArray<int>& triangles : cut.HoleFillTriangles) {
        for (int32 tid : triangles) {
            if (mesh.IsTriangle(tid) && !cap_set.Contains(tid)) {
                cap_set.Add(tid);
                caps.Add(tid);
            }
        }
    }
    for (const FMeshPlaneCut::FOpenBoundary& boundary : cut.OpenBoundaries) {
        if (boundary.CutLoopsFailed) ++counts.open;
        counts.open += boundary.CutSpans.Num();
        for (const FEdgeLoop& loop : boundary.CutLoops) counts.open += is_loop_open(mesh, loop.Vertices) ? 1 : 0;
    }

    group_caps(mesh, caps, cap_set, opts.cap_group);
    if (opts.cap_material_id >= 0) {
        // Material 0 needs no layer.
        if (opts.cap_material_id > 0 || (mesh.HasAttributes() && mesh.Attributes()->HasMaterialID())) {
            ensure_key_layer(mesh, AGES_GEOM_KEY_MATERIAL);
            for (int32 tid : caps) set_triangle_key(mesh, AGES_GEOM_KEY_MATERIAL, tid, opts.cap_material_id);
        }
    } else if (mesh.HasAttributes() && mesh.Attributes()->HasMaterialID()) {
        spread_material(mesh, caps, cap_set);
    }
    fix_cap_uvs(mesh, caps, !(opts.flags & AGES_GEOM_CUT_NO_CAP_UVS), flip_v);
}

/* ---- boolean --------------------------------------------------------------- */

// Gives both meshes the union of their layers, so that appending one to the
// other keeps the attributes of both.
void match_layers(FDynamicMesh3& a, FDynamicMesh3& b)
{
    if (a.HasTriangleGroups() != b.HasTriangleGroups()) {
        FDynamicMesh3& lacking = a.HasTriangleGroups() ? b : a;
        lacking.EnableTriangleGroups(0);
    }
    if (!a.HasAttributes() && !b.HasAttributes()) return;
    FDynamicMesh3* meshes[2] = {&a, &b};
    int32 uvs = 0, normals = 0;
    bool material = false, color = false;
    for (FDynamicMesh3* mesh : meshes) {
        if (!mesh->HasAttributes()) continue;
        const FDynamicMeshAttributeSet* set = mesh->Attributes();
        uvs = FMath::Max(uvs, set->NumUVLayers());
        normals = FMath::Max(normals, set->NumNormalLayers());
        material = material || set->HasMaterialID();
        color = color || set->HasPrimaryColors();
    }
    for (FDynamicMesh3* mesh : meshes) {
        if (!mesh->HasAttributes()) mesh->EnableAttributes();
        FDynamicMeshAttributeSet* set = mesh->Attributes();
        if (set->NumUVLayers() < uvs) set->SetNumUVLayers(uvs);
        if (set->NumNormalLayers() < normals) set->SetNumNormalLayers(normals);
        if (material && !set->HasMaterialID()) set->EnableMaterialID();
        if (color && !set->HasPrimaryColors()) set->EnablePrimaryColors();
    }
}

bool to_transform(const ages_transform* in, FTransformSRT3d& out)
{
    out = FTransformSRT3d::Identity();
    if (!in) return true;
    if (!is_finite3(in->pos) || !is_finite3(in->scale)) return false;
    if (in->scale.x == 0.0f || in->scale.y == 0.0f || in->scale.z == 0.0f) return false;
    const double x = in->rot.x, y = in->rot.y, z = in->rot.z, w = in->rot.w;
    const double length = FMath::Sqrt(x * x + y * y + z * z + w * w);
    if (!__builtin_isfinite(length) || !(length > 1e-6)) return false;
    out = FTransformSRT3d(FQuaterniond(x / length, y / length, z / length, w / length),
                          FVector3d(in->pos.x, in->pos.y, in->pos.z), FVector3d(in->scale.x, in->scale.y, in->scale.z));
    return true;
}

// The cut settings the boolean and the self-union share.
struct CutSettings {
    double snap, degenerate_factor, winding, angle, quality;
    float uv_tolerance, normal_tolerance;
};

bool read_settings(double snap, double degenerate_factor, double winding, double angle, double quality,
                   float uv_tolerance, float normal_tolerance, double default_quality, CutSettings& out)
{
    if (!is_tolerance(snap) || !is_tolerance(degenerate_factor) || !is_tolerance(winding) || !is_tolerance(angle) ||
        !__builtin_isfinite(quality) || !is_tolerance(uv_tolerance) || !is_tolerance(normal_tolerance)) {
        return false;
    }
    if (degenerate_factor > 2.0 || winding >= 1.0 || snap > 0.1) return false;
    out.snap = or_default(snap, 1e-6);
    out.degenerate_factor = or_default(degenerate_factor, 1.5);
    out.winding = or_default(winding, 0.5);
    out.angle = or_default(angle, 0.1);
    out.quality = or_default(quality, default_quality);
    out.uv_tolerance = uv_tolerance == 0.0f ? 1e-6f : uv_tolerance;
    out.normal_tolerance = normal_tolerance == 0.0f ? 0.01f : normal_tolerance;
    return true;
}

constexpr uint32_t kCutFlags = AGES_GEOM_BOOL_NO_WELD | AGES_GEOM_BOOL_NO_COLLAPSE_DEGENERATE |
                               AGES_GEOM_BOOL_SIMPLIFY_NEW_EDGES | AGES_GEOM_BOOL_NO_PRESERVE_GROUPS |
                               AGES_GEOM_BOOL_NO_PRESERVE_UVS | AGES_GEOM_BOOL_NO_PRESERVE_NORMALS;

template <class Operation>
void apply_settings(Operation& op, uint32_t flags, const CutSettings& s)
{
    op.SnapTolerance = s.snap;
    op.DegenerateEdgeTolFactor = s.degenerate_factor;
    op.WindingThreshold = s.winding;
    op.bWeldSharedEdges = !(flags & AGES_GEOM_BOOL_NO_WELD);
    op.bCollapseDegenerateEdgesOnCut = !(flags & AGES_GEOM_BOOL_NO_COLLAPSE_DEGENERATE);
    op.bSimplifyAlongNewEdges = (flags & AGES_GEOM_BOOL_SIMPLIFY_NEW_EDGES) != 0;
    op.SimplificationAngleTolerance = s.angle;
    op.TryToImproveTriQualityThreshold = s.quality;
    op.bPreserveTriangleGroups = !(flags & AGES_GEOM_BOOL_NO_PRESERVE_GROUPS);
    op.bPreserveVertexUVs = op.bPreserveOverlayUVs = !(flags & AGES_GEOM_BOOL_NO_PRESERVE_UVS);
    op.bPreserveVertexNormals = !(flags & AGES_GEOM_BOOL_NO_PRESERVE_NORMALS);
    op.UVDistortTolerance = s.uv_tolerance;
    op.NormalDistortTolerance = s.normal_tolerance;
}

/* ---- hole fill -------------------------------------------------------------- */

// Newell's normal and the centroid of a boundary loop.
bool loop_plane(const FDynamicMesh3& mesh, const TArray<int>& vertices, FVector3d& center, FVector3d& normal)
{
    center = FVector3d::Zero();
    normal = FVector3d::Zero();
    const int32 count = vertices.Num();
    for (int32 i = 0; i < count; ++i) center += mesh.GetVertex(vertices[i]);
    if (count < 3) return false;
    center /= (double)count;
    for (int32 i = 0; i < count; ++i) {
        const FVector3d a = mesh.GetVertex(vertices[i]) - center;
        const FVector3d b = mesh.GetVertex(vertices[(i + 1) % count]) - center;
        normal += a.Cross(b);
    }
    // The sign of this sum is the one the planar filler reads as an outer loop,
    // so the patch faces with the surrounding surface.
    return normal.Normalize();
}

// Fills one loop; appends the new triangles. False if the loop is still open.
bool fill_loop(FDynamicMesh3& mesh, const FEdgeLoop& loop, const ages_geom_fill_holes_opts& opts, int32 group,
               FProgressCancel* progress, TArray<int32>& added)
{
    const bool colors = !(opts.flags & AGES_GEOM_FILL_NO_COLORS);
    bool ok = false;
    if (opts.method == AGES_GEOM_FILL_MINIMAL) {
        FMinimalHoleFiller filler(&mesh, loop);
        filler.bIgnoreBoundaryTriangles = (opts.flags & AGES_GEOM_FILL_IGNORE_BOUNDARY_TRIANGLES) != 0;
        filler.bOptimizeDevelopability = !(opts.flags & AGES_GEOM_FILL_NO_OPTIMIZE_DEVELOPABILITY);
        filler.bOptimizeTriangles = !(opts.flags & AGES_GEOM_FILL_NO_OPTIMIZE_TRIANGLES);
        filler.DevelopabilityTolerance = or_default(opts.developability_tolerance, 1e-4);
        filler.bAutoFillPrimaryColors = colors;
        ok = filler.Fill(group);
        added.Append(filler.NewTriangles);
    } else if (opts.method == AGES_GEOM_FILL_PLANAR) {
        FVector3d center, normal;
        if (!loop_plane(mesh, loop.Vertices, center, normal)) return false;
        TArray<TArray<int>> loops;
        loops.Add(loop.Vertices);
        FPlanarHoleFiller filler(
            &mesh, &loops,
            [](const FGeneralPolygon2d& polygon) { return ConstrainedDelaunayTriangulate<double>(polygon); }, center,
            normal);
        filler.bAutoFillPrimaryColors = colors;
        ok = filler.Fill(group);
        added.Append(filler.NewTriangles);
    } else if (opts.method == AGES_GEOM_FILL_SMOOTH) {
        FSmoothHoleFiller filler(mesh, loop);
        filler.bAutoFillPrimaryColors = colors;
        filler.Progress = progress;
        // It reports the new triangles by polygroup, which reads as -1 on a
        // mesh without groups.
        ok = filler.Fill(mesh.HasTriangleGroups() ? group : -1);
        added.Append(filler.NewTriangles);
    } else {
        FSimpleHoleFiller filler(&mesh, loop,
                                 opts.method == AGES_GEOM_FILL_EAR_CLIP ? FSimpleHoleFiller::EFillType::PolygonEarClipping
                                                                        : FSimpleHoleFiller::EFillType::TriangleFan);
        filler.bAutoFillPrimaryColors = colors;
        ok = filler.Fill(group);
        added.Append(filler.NewTriangles);
    }
    return ok && added.Num() > 0 && !is_loop_open(mesh, loop.Vertices);
}

/* ---- gaps left by the weld -------------------------------------------------- */

constexpr int32 kMaxGapEdges = 32;

// The cut can delete a sliver on one side only (its centroid classifies the
// other way), which leaves a tiny hole after the weld. Unreal's editor boolean
// repairs these the same way ("attempt fix holes"): a minimal fill of the loops
// made of edges the operation created. Returns the created edges still open.
int64 close_weld_gaps(FDynamicMesh3& mesh, const TArray<int>& created)
{
    TSet<int> consider;
    consider.Append(created);
    FMeshBoundaryLoops loops(&mesh, false);
    loops.EdgeFilterFunc = [&consider](int eid) { return consider.Contains(eid); };
    if (loops.Compute()) {
        for (const FEdgeLoop& loop : loops.Loops) {
            if (loop.Edges.Num() > kMaxGapEdges) continue;
            // A neighbour of the hole, for the polygroup of the patch.
            const int32 neighbour = mesh.GetEdgeT(loop.Edges[0]).A;
            const int32 group = mesh.HasTriangleGroups() ? mesh.GetTriangleGroup(neighbour) : -1;
            const int32 material = triangle_key(mesh, AGES_GEOM_KEY_MATERIAL, neighbour);
            FMinimalHoleFiller filler(&mesh, loop);
            filler.Fill(group);
            TArray<int32> added;
            for (int32 tid : filler.NewTriangles) {
                if (mesh.IsTriangle(tid)) added.Add(tid);
            }
            if (!mesh.HasAttributes() || added.Num() == 0) continue;
            FDynamicMeshAttributeSet* set = mesh.Attributes();
            if (set->HasMaterialID()) {
                for (int32 tid : added) set->GetMaterialID()->SetValue(tid, material);
            }
            const auto edges = [&mesh, &loop](TFunctionRef<void(int32)> process) {
                for (int32 eid : loop.Edges) {
                    if (mesh.IsEdge(eid)) process(eid);
                }
            };
            for (int32 layer = 0; layer < set->NumUVLayers(); ++layer) {
                HoleFillUtil::FillOverlayElements(mesh, set->GetUVLayer(layer), edges, added);
            }
            for (int32 layer = 0; layer < set->NumNormalLayers(); ++layer) {
                HoleFillUtil::FillOverlayElements(mesh, set->GetNormalLayer(layer), edges, added);
            }
            if (set->HasPrimaryColors()) HoleFillUtil::FillOverlayElements(mesh, set->PrimaryColors(), edges, added);
        }
    }
    int64 open = 0;
    for (int32 eid : created) open += mesh.IsEdge(eid) && mesh.IsBoundaryEdge(eid) ? 1 : 0;
    return open;
}

}  // namespace

namespace api {

ages_result AGES_CALL op_boolean(ages_plugin_ctx* ctx, const ages_geom_boolean_opts* opts,
                                 const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_BOOLEAN_OPTS_VERSION)) return r;
    if (opts->operation < AGES_GEOM_BOOL_UNION || opts->operation > AGES_GEOM_BOOL_NEW_GROUP_OUTSIDE ||
        (opts->flags & ~kCutFlags) || opts->preserve_uvs_only_of < 0 || opts->preserve_uvs_only_of > 2) {
        return AGES_ERR_INVALID_ARG;
    }
    CutSettings settings;
    FTransformSRT3d transform_a, transform_b;
    if (!read_settings(opts->snap_tolerance, opts->degenerate_edge_factor, opts->winding_threshold,
                       opts->simplify_angle_deg, opts->simplify_quality, opts->uv_distort_tolerance,
                       opts->normal_distort_deg, 0.5, settings) ||
        !to_transform(opts->transform_a, transform_a) || !to_transform(opts->transform_b, transform_b)) {
        return AGES_ERR_INVALID_ARG;
    }
    const MeshObject* a = find_mesh(ctx, opts->a);
    const MeshObject* b = find_mesh(ctx, opts->b);
    MeshObject* out = find_mesh(ctx, opts->out);
    if (!a || !b || !out) return AGES_ERR_INVALID_HANDLE;

    // The enum values match Unreal's in order.
    const FMeshBoolean::EBooleanOp operation = static_cast<FMeshBoolean::EBooleanOp>(opts->operation);
    const bool single = FMeshBoolean::OperatesOnSingleMesh(operation);
    const bool closed = count_boundary_edges(b->Mesh) == 0 && (single || count_boundary_edges(a->Mesh) == 0);
    if (!closed) exec.warn(AGES_GEOM_WARN_INPUT_NOT_CLOSED);

    FDynamicMesh3 input_a = a->Mesh;
    FDynamicMesh3 input_b = b->Mesh;
    match_layers(input_a, input_b);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    MeshEdit edit(ctx, *out);
    FDynamicMesh3& result = edit.mesh();
    int64 boundary = 0;
    if (input_a.TriangleCount() == 0 || input_b.TriangleCount() == 0) {
        // The cutter needs bounds on both sides; with an empty operand the
        // answer is one of the inputs or nothing.
        const bool a_empty = input_a.TriangleCount() == 0;
        const bool keep_a = !a_empty && operation != FMeshBoolean::EBooleanOp::Intersect &&
                            operation != FMeshBoolean::EBooleanOp::TrimOutside;
        const bool keep_b = a_empty && operation == FMeshBoolean::EBooleanOp::Union;
        if (keep_a) {
            result = input_a;
            MeshTransforms::ApplyTransform(result, transform_a, true);
        } else if (keep_b) {
            result = input_b;
            MeshTransforms::ApplyTransform(result, transform_b, true);
        } else {
            result = input_a;
            TArray<int32> all;
            for (int32 tid : result.TriangleIndicesItr()) all.Add(tid);
            for (int32 tid : all) result.RemoveTriangle(tid);
        }
    } else {
        FMeshBoolean boolean(&input_a, transform_a, &input_b, transform_b, &result, operation);
        apply_settings(boolean, opts->flags, settings);
        boolean.PreserveUVsOnlyForMesh = opts->preserve_uvs_only_of - 1;
        boolean.Progress = exec.progress();
        // False also means "welded with gaps": the mesh is valid but open.
        const bool complete = boolean.Compute();
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        boundary = boolean.CreatedBoundaryEdges.Num();
        if (!complete && boundary == 0) return AGES_GEOM_ERR_FAILED;
        if (boundary > 0 && closed && !single && !(opts->flags & AGES_GEOM_BOOL_NO_WELD)) {
            boundary = close_weld_gaps(result, boolean.CreatedBoundaryEdges);
        }
    }
    edit.commit();
    exec.count(0, boundary);
    if (boundary > 0) exec.warn(AGES_GEOM_WARN_OPEN_RESULT);
    return exec.success();
}

ages_result AGES_CALL op_self_union(ages_plugin_ctx* ctx, const ages_geom_self_union_opts* opts,
                                    const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_SELF_UNION_OPTS_VERSION)) return r;
    if (opts->flags & ~(kCutFlags | AGES_GEOM_UNION_TRIM_FLAPS)) return AGES_ERR_INVALID_ARG;
    CutSettings settings;
    if (!read_settings(opts->snap_tolerance, opts->degenerate_edge_factor, opts->winding_threshold,
                       opts->simplify_angle_deg, opts->simplify_quality, opts->uv_distort_tolerance,
                       opts->normal_distort_deg, 0.25, settings) ||
        !is_tolerance(opts->normal_offset)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;
    MeshObject* out = mesh;
    if (opts->out.id != AGES_NULL_ID) {
        out = find_mesh(ctx, opts->out);
        if (!out) return AGES_ERR_INVALID_HANDLE;
    }

    MeshEdit edit(ctx, *out);
    FDynamicMesh3& work = edit.start_from(mesh->Mesh);
    int64 boundary = 0;
    if (work.TriangleCount() > 0) {
        const bool closed = count_boundary_edges(work) == 0;
        if (!closed) exec.warn(AGES_GEOM_WARN_INPUT_NOT_CLOSED);
        FMeshSelfUnion self_union(&work);
        apply_settings(self_union, opts->flags, settings);
        self_union.NormalOffset = or_default(opts->normal_offset, 1e-6);
        self_union.bTrimFlaps = (opts->flags & AGES_GEOM_UNION_TRIM_FLAPS) != 0;
        self_union.Progress = exec.progress();
        const bool complete = self_union.Compute();
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        boundary = self_union.CreatedBoundaryEdges.Num();
        if (!complete && boundary == 0) return AGES_GEOM_ERR_FAILED;
        if (boundary > 0 && closed && !(opts->flags & AGES_GEOM_BOOL_NO_WELD)) {
            boundary = close_weld_gaps(work, self_union.CreatedBoundaryEdges);
        }
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    edit.commit();
    exec.count(0, boundary);
    if (boundary > 0) exec.warn(AGES_GEOM_WARN_OPEN_RESULT);
    return exec.success();
}

ages_result AGES_CALL op_plane_cut(ages_plugin_ctx* ctx, const ages_geom_plane_cut_opts* opts,
                                   const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_PLANE_CUT_OPTS_VERSION)) return r;
    constexpr uint32_t known_flags = AGES_GEOM_CUT_SIMPLIFY_NEW_EDGES | AGES_GEOM_CUT_NO_COLLAPSE_DEGENERATE |
                                     AGES_GEOM_CUT_NO_CAP_UVS;
    if (opts->flags & ~known_flags) return AGES_ERR_INVALID_ARG;
    if (opts->cap < AGES_GEOM_CAP_CDT || opts->cap > AGES_GEOM_CAP_MINIMAL) return AGES_ERR_INVALID_ARG;
    if (opts->cap_material_id < -1 || opts->cap_group < -1) return AGES_ERR_INVALID_ARG;
    if (!is_finite3(opts->plane_point) || !is_finite3(opts->plane_normal)) return AGES_ERR_INVALID_ARG;
    if (!__builtin_isfinite(opts->uv_scale) || !is_tolerance(opts->plane_tolerance) ||
        !is_tolerance(opts->degenerate_edge_tol)) {
        return AGES_ERR_INVALID_ARG;
    }
    const FVector3d point(opts->plane_point.x, opts->plane_point.y, opts->plane_point.z);
    FVector3d normal(opts->plane_normal.x, opts->plane_normal.y, opts->plane_normal.z);
    const double length = normal.Length();
    if (!(length > 0.999 && length < 1.001)) return AGES_ERR_INVALID_ARG;
    normal /= length;

    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;
    MeshObject* other = nullptr;
    if (opts->other.id != AGES_NULL_ID) {
        other = find_mesh(ctx, opts->other);
        if (!other) return AGES_ERR_INVALID_HANDLE;
        if (other == mesh) return AGES_ERR_INVALID_ARG;
    }

    const bool flip_v = ctx->config.uv_origin == AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT;
    CutCounts counts;

    // The other side is cut from the input before the first side overwrites it.
    FDynamicMesh3 other_work;
    if (other) other_work = mesh->Mesh;

    MeshEdit edit(ctx, *mesh);
    FDynamicMesh3& kept = edit.start_from(mesh->Mesh);
    cut_side(kept, point, normal, *opts, flip_v, counts);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    if (other) {
        CutCounts other_counts;
        cut_side(other_work, point, -normal, *opts, flip_v, other_counts);
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        counts.open += other_counts.open;
        MeshEdit other_edit(ctx, *other);
        other_edit.mesh() = MoveTemp(other_work);
        other_edit.commit();
    }
    edit.commit();

    exec.count(0, counts.loops);
    exec.count(1, counts.open);
    if (counts.open > 0) exec.warn(AGES_GEOM_WARN_HOLES_NOT_FILLED);
    return exec.success();
}

ages_result AGES_CALL op_fill_holes(ages_plugin_ctx* ctx, const ages_geom_fill_holes_opts* opts,
                                    const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_FILL_HOLES_OPTS_VERSION)) return r;
    constexpr uint32_t known_flags = AGES_GEOM_FILL_NO_OPTIMIZE_DEVELOPABILITY | AGES_GEOM_FILL_NO_OPTIMIZE_TRIANGLES |
                                     AGES_GEOM_FILL_IGNORE_BOUNDARY_TRIANGLES | AGES_GEOM_FILL_NO_COLORS;
    if (opts->method < AGES_GEOM_FILL_MINIMAL || opts->method > AGES_GEOM_FILL_SMOOTH ||
        (opts->flags & ~known_flags) || opts->material_id < -1 || opts->group < -1 || opts->max_hole_edges < 0 ||
        !is_tolerance(opts->developability_tolerance)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;

    MeshEdit edit(ctx, *mesh);
    FDynamicMesh3& work = edit.start_from(mesh->Mesh);
    const bool flip_v = ctx->config.uv_origin == AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT;

    FMeshBoundaryLoops loops(&work, false);
    int64 filled = 0, left = 0;
    if (!loops.Compute()) left = 1;  // boundary too tangled to split into loops
    // Boundary that does not close into a loop cannot be filled.
    left += loops.Spans.Num();
    for (const FEdgeLoop& loop : loops.Loops) {
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        if (opts->max_hole_edges > 0 && loop.Edges.Num() > opts->max_hole_edges) {
            ++left;
            continue;
        }
        FVector3d center, normal;
        const bool has_plane = loop_plane(work, loop.Vertices, center, normal);
        const int32 group = opts->group >= 0 ? opts->group
                            : work.HasTriangleGroups() ? work.AllocateTriangleGroup()
                                                       : -1;
        TArray<int32> added;
        const bool ok = fill_loop(work, loop, *opts, group, exec.progress(), added);
        // A cancelled smooth fill is partial; the edit is not committed.
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        if (!ok) {
            // Take back a partial fill.
            for (int32 tid : added) {
                if (work.IsTriangle(tid)) work.RemoveTriangle(tid);
            }
            ++left;
            continue;
        }
        ++filled;

        TSet<int32> cap_set;
        TArray<int32> caps;
        for (int32 tid : added) {
            if (work.IsTriangle(tid) && !cap_set.Contains(tid)) {
                cap_set.Add(tid);
                caps.Add(tid);
            }
        }
        if (opts->group >= 0) group_caps(work, caps, cap_set, opts->group);
        if (opts->material_id >= 0) {
            if (opts->material_id > 0 || (work.HasAttributes() && work.Attributes()->HasMaterialID())) {
                ensure_key_layer(work, AGES_GEOM_KEY_MATERIAL);
                for (int32 tid : caps) set_triangle_key(work, AGES_GEOM_KEY_MATERIAL, tid, opts->material_id);
            }
        } else if (work.HasAttributes() && work.Attributes()->HasMaterialID()) {
            spread_material(work, caps, cap_set);
        }
        if (work.HasAttributes() && has_plane) {
            FDynamicMeshEditor editor(&work);
            if (work.Attributes()->PrimaryNormals()) editor.SetTriangleNormals(caps);
            if (work.Attributes()->NumUVLayers() > 0) {
                editor.SetTriangleUVsFromProjection(caps, FFrame3d(center, normal), 1.0f);
                fix_cap_uvs(work, caps, true, flip_v);
            }
        }
    }
    edit.commit();
    exec.count(0, filled);
    exec.count(1, left);
    if (left > 0) exec.warn(AGES_GEOM_WARN_HOLES_NOT_FILLED);
    return exec.success();
}

ages_result AGES_CALL op_weld(ages_plugin_ctx* ctx, const ages_geom_weld_opts* opts, const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_WELD_OPTS_VERSION)) return r;
    if (opts->flags & ~(AGES_GEOM_WELD_ONLY_UNIQUE_PAIRS | AGES_GEOM_WELD_ATTRIBUTES)) return AGES_ERR_INVALID_ARG;
    if (!is_tolerance(opts->tolerance) || !is_tolerance(opts->search_tolerance)) return AGES_ERR_INVALID_ARG;
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;

    MeshEdit edit(ctx, *mesh);
    FDynamicMesh3& work = edit.start_from(mesh->Mesh);
    const int32 before = count_boundary_edges(work);

    FMergeCoincidentMeshEdges merge(&work);
    merge.MergeVertexTolerance = or_default(opts->tolerance, 1e-6);
    merge.MergeSearchTolerance = or_default(opts->search_tolerance, 2.0 * merge.MergeVertexTolerance);
    merge.OnlyUniquePairs = (opts->flags & AGES_GEOM_WELD_ONLY_UNIQUE_PAIRS) != 0;
    if (opts->flags & AGES_GEOM_WELD_ATTRIBUTES) {
        merge.bWeldAttrsOnMergedEdges = true;
        merge.SplitAttributeWelder.UVDistSqrdThreshold = 1e-12f;
        merge.SplitAttributeWelder.ColorDistSqrdThreshold = 1e-12f;
        merge.SplitAttributeWelder.NormalVecDotThreshold = 0.99999f;
        merge.SplitAttributeWelder.TangentVecDotThreshold = 0.99999f;
    }
    if (!merge.Apply()) return AGES_GEOM_ERR_FAILED;
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    const int32 after = count_boundary_edges(work);
    edit.commit();
    exec.count(0, (before - after) / 2);
    exec.count(1, after);
    return exec.success();
}

ages_result AGES_CALL op_orient(ages_plugin_ctx* ctx, const ages_geom_orient_opts* opts, const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_ORIENT_OPTS_VERSION)) return r;
    if (opts->flags & ~(AGES_GEOM_ORIENT_NO_OUTWARD | AGES_GEOM_ORIENT_INVERT)) return AGES_ERR_INVALID_ARG;
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;

    MeshEdit edit(ctx, *mesh);
    FDynamicMesh3& work = edit.start_from(mesh->Mesh);
    if (work.TriangleCount() > 0) {
        FMeshRepairOrientation repair(&work);
        repair.OrientComponents();
        if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        if (!(opts->flags & AGES_GEOM_ORIENT_NO_OUTWARD)) {
            FDynamicMeshAABBTree3 tree(&work);
            repair.SolveGlobalOrientation(&tree);
        }
        if (opts->flags & AGES_GEOM_ORIENT_INVERT) work.ReverseOrientation(true);
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    // A triangle was flipped if its new corners are not a rotation of the old.
    int64 flipped = 0;
    for (int32 tid : work.TriangleIndicesItr()) {
        const FIndex3i a = mesh->Mesh.GetTriangle(tid);
        const FIndex3i b = work.GetTriangle(tid);
        const bool same = (a.A == b.A && a.B == b.B) || (a.A == b.B && a.B == b.C) || (a.A == b.C && a.B == b.A);
        flipped += same ? 0 : 1;
    }
    edit.commit();
    exec.count(0, flipped);
    return exec.success();
}

ages_result AGES_CALL op_components(ages_plugin_ctx* ctx, const ages_geom_components_opts* opts,
                                    const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_COMPONENTS_OPTS_VERSION)) return r;
    if (opts->flags != 0 || (opts->key != AGES_GEOM_KEY_MATERIAL && opts->key != AGES_GEOM_KEY_GROUP)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    if (!mesh) return AGES_ERR_INVALID_HANDLE;

    MeshEdit edit(ctx, *mesh);
    FDynamicMesh3& work = edit.start_from(mesh->Mesh);
    ensure_key_layer(work, opts->key);

    FMeshConnectedComponents connected(&work);
    connected.FindConnectedTriangles();
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    // Number the components by their lowest triangle id.
    const int32 count = connected.Components.Num();
    TArray<FIndex2i> order;
    order.Reserve(count);
    for (int32 i = 0; i < count; ++i) {
        int32 lowest = MAX_int32;
        for (int32 tid : connected.Components[i].Indices) lowest = FMath::Min(lowest, tid);
        order.Add(FIndex2i(lowest, i));
    }
    order.Sort([](const FIndex2i& a, const FIndex2i& b) { return a.A < b.A; });
    for (int32 label = 0; label < count; ++label) {
        for (int32 tid : connected.Components[order[label].B].Indices) set_triangle_key(work, opts->key, tid, label);
    }
    edit.commit();
    exec.count(0, count);
    return exec.success();
}

ages_result AGES_CALL op_extract(ages_plugin_ctx* ctx, const ages_geom_extract_opts* opts,
                                 const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_EXTRACT_OPTS_VERSION)) return r;
    if ((opts->flags & ~AGES_GEOM_EXTRACT_REMOVE) ||
        (opts->key != AGES_GEOM_KEY_MATERIAL && opts->key != AGES_GEOM_KEY_GROUP)) {
        return AGES_ERR_INVALID_ARG;
    }
    MeshObject* mesh = find_mesh(ctx, opts->mesh);
    MeshObject* out = find_mesh(ctx, opts->out);
    if (!mesh || !out) return AGES_ERR_INVALID_HANDLE;
    const bool remove = (opts->flags & AGES_GEOM_EXTRACT_REMOVE) != 0;
    if (remove && out == mesh) return AGES_ERR_INVALID_ARG;

    TArray<int32> selected;
    for (int32 tid : mesh->Mesh.TriangleIndicesItr()) {
        if (triangle_key(mesh->Mesh, opts->key, tid) == opts->value) selected.Add(tid);
    }
    FDynamicSubmesh3 submesh(&mesh->Mesh, selected);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    MeshEdit out_edit(ctx, *out);
    out_edit.mesh() = MoveTemp(submesh.GetSubmesh());
    if (remove) {
        MeshEdit edit(ctx, *mesh);
        FDynamicMesh3& work = edit.start_from(mesh->Mesh);
        for (int32 tid : selected) {
            if (work.RemoveTriangle(tid) != EMeshResult::Ok) return AGES_GEOM_ERR_FAILED;
        }
        edit.commit();
    }
    out_edit.commit();
    exec.count(0, selected.Num());
    return exec.success();
}

ages_result AGES_CALL op_convex_hull(ages_plugin_ctx* ctx, const ages_geom_hull_opts* opts,
                                     const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_HULL_OPTS_VERSION)) return r;
    if (opts->flags != 0 || (opts->max_vertices > 0 && opts->max_vertices < 4)) return AGES_ERR_INVALID_ARG;
    if (!is_tolerance(opts->degenerate_edge_tol) || !is_tolerance(opts->skip_distance)) return AGES_ERR_INVALID_ARG;
    MeshObject* out = find_mesh(ctx, opts->out);
    if (!out) return AGES_ERR_INVALID_HANDLE;

    TArray<FVector3d> points;
    if (opts->mesh.id != AGES_NULL_ID) {
        const MeshObject* source = find_mesh(ctx, opts->mesh);
        if (!source) return AGES_ERR_INVALID_HANDLE;
        points.Reserve(source->Mesh.VertexCount());
        for (int32 vid : source->Mesh.VertexIndicesItr()) points.Add(source->Mesh.GetVertex(vid));
    } else {
        const ages_cview& view = opts->points;
        if (!view.data || view.stride < sizeof(ages_vec3) || view.count == 0 || view.count > AGES_GEOM_MAX_VERTICES) {
            return AGES_ERR_INVALID_ARG;
        }
        points.Reserve((int32)view.count);
        for (uint64_t i = 0; i < view.count; ++i) {
            ages_vec3 p;
            memcpy(&p, static_cast<const char*>(view.data) + i * view.stride, sizeof(p));
            if (!is_finite3(p)) return AGES_ERR_INVALID_ARG;
            points.Add(FVector3d(p.x, p.y, p.z));
        }
    }

    TConvexHull3<double> hull;
    hull.SimplificationSettings.MaxHullVertices = opts->max_vertices > 0 ? opts->max_vertices : -1;
    hull.SimplificationSettings.DegenerateEdgeTolerance = opts->degenerate_edge_tol;
    if (opts->skip_distance > 0) hull.SimplificationSettings.SkipAtHullDistanceAbsolute = opts->skip_distance;
    if (points.Num() < 4 || !hull.Solve(points.Num(), [&points](int32 i) { return points[i]; }) ||
        !hull.IsSolutionAvailable()) {
        return AGES_GEOM_ERR_FAILED;
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    // Hull vertices keep the input order.
    TArray<int32> new_id;
    new_id.Init(-1, points.Num());
    for (const FIndex3i& tri : hull.GetTriangles()) {
        for (int j = 0; j < 3; ++j) new_id[tri[j]] = 0;
    }
    MeshEdit edit(ctx, *out);
    FDynamicMesh3& work = edit.mesh();
    work.EnableTriangleGroups(0);
    int64 hull_vertices = 0;
    for (int32 i = 0; i < points.Num(); ++i) {
        if (new_id[i] == 0) {
            new_id[i] = work.AppendVertex(points[i]);
            ++hull_vertices;
        }
    }
    for (const FIndex3i& tri : hull.GetTriangles()) {
        if (work.AppendTriangle(new_id[tri.A], new_id[tri.B], new_id[tri.C], 0) < 0) return AGES_GEOM_ERR_FAILED;
    }
    work.EnableAttributes();
    FMeshNormals::InitializeOverlayToPerTriangleNormals(work.Attributes()->PrimaryNormals());
    edit.commit();
    exec.count(0, hull_vertices);
    return exec.success();
}

}  // namespace api

}  // namespace geom
}  // namespace ages
