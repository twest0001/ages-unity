// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Voxel operations (track B).

// GCC reports false -Warray-bounds / -Wstringop-overflow through the inlined triangle-triangle
// intersection of the AABB tree (IntrTriangle2Triangle2.h).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif

#include "ops_internal.hpp"
#include "views.hpp"

#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Generators/MarchingCubes.h"
#include "Implicit/Morphology.h"
#include "Implicit/Solidify.h"
#include "Implicit/SparseNarrowBandMeshSDF.h"
#include "Spatial/FastWinding.h"

namespace ages {
namespace geom {
namespace {

// Largest grid side, in cells; larger derived grids are coarsened.
constexpr double kMaxSide = 4096.0;
// Unreal's morphology keeps its grids under this side so that cell indices fit 32 bits.
constexpr double kMaxMorphologySide = 1200.0;

bool is_finite_value(double v)
{
    return __builtin_isfinite(v);
}

bool is_size(double v)
{
    return __builtin_isfinite(v) && v >= 0.0;
}

bool grid_too_large(double nx, double ny, double nz)
{
    return nx * ny * nz > static_cast<double>(AGES_GEOM_MAX_GRID_CELLS);
}

// A host grid read through its view. Values are (value - iso) / cell_size with the sign
// flipped, which is what Unreal's marching cubes expects (greater is inside) and keeps its
// absolute root-finding tolerance independent of the grid's units.
struct GridField {
    const ages_geom_grid* grid;
    FVector3d origin;
    double cell;
    double iso;

    float raw(uint64_t i, uint64_t j, uint64_t k) const
    {
        float v;
        view_read(grid->values, i + grid->nx * (j + static_cast<uint64_t>(grid->ny) * k), &v, sizeof(v));
        return v;
    }

    // Trilinear value at a point inside the grid.
    double sample(const FVector3d& p) const
    {
        const uint32_t dims[3] = {grid->nx, grid->ny, grid->nz};
        uint64_t base[3];
        double frac[3];
        for (int a = 0; a < 3; ++a) {
            double t = (p[a] - origin[a]) / cell;
            // Corners sit on samples; do not let rounding blend in a neighbour.
            const double nearest = FMath::RoundToDouble(t);
            if (FMath::Abs(t - nearest) < 1e-6) t = nearest;
            t = FMath::Clamp(t, 0.0, static_cast<double>(dims[a] - 1));
            base[a] = FMath::Min(static_cast<uint64_t>(t), static_cast<uint64_t>(dims[a] - 2));
            frac[a] = t - static_cast<double>(base[a]);
        }
        double value = 0;
        for (int corner = 0; corner < 8; ++corner) {
            const int dx = corner & 1, dy = (corner >> 1) & 1, dz = (corner >> 2) & 1;
            const double weight = (dx ? frac[0] : 1 - frac[0]) * (dy ? frac[1] : 1 - frac[1]) *
                                  (dz ? frac[2] : 1 - frac[2]);
            if (weight != 0) value += weight * raw(base[0] + dx, base[1] + dy, base[2] + dz);
        }
        return -(value - iso) / cell;
    }
};

// Moves a generated surface into `out` with one normal per vertex.
ages_result commit_surface(ages_plugin_ctx* ctx, MeshObject& out, const FMeshShapeGenerator& surface, Exec& exec)
{
    if (surface.Vertices.Num() > static_cast<int64>(AGES_GEOM_MAX_VERTICES) ||
        surface.Triangles.Num() > static_cast<int64>(AGES_GEOM_MAX_TRIANGLES)) {
        return AGES_GEOM_ERR_TOO_LARGE;
    }
    MeshEdit edit(ctx, out);
    FDynamicMesh3& work = edit.mesh();
    work.Copy(&surface);
    ensure_attributes(work);
    work.Attributes()->SetNumNormalLayers(1);
    FMeshNormals::InitializeOverlayToPerVertexNormals(work.Attributes()->PrimaryNormals(), false);
    // A triangle the mesh rejected leaves a gap.
    if (work.TriangleCount() != surface.Triangles.Num()) exec.warn(AGES_GEOM_WARN_OPEN_RESULT);
    edit.commit();
    return exec.success();
}

ages_result commit_empty(ages_plugin_ctx* ctx, MeshObject& out, Exec& exec)
{
    MeshEdit edit(ctx, out);
    edit.mesh().EnableTriangleGroups(0);
    ensure_attributes(edit.mesh());
    edit.commit();
    return exec.success();
}

// The source mesh and the output (the source itself when `out` is the null handle).
ages_result find_in_out(ages_plugin_ctx* ctx, ages_geom_mesh mesh, ages_geom_mesh out_handle,
                        const MeshObject*& source, MeshObject*& out)
{
    MeshObject* in = find_mesh(ctx, mesh);
    source = in;
    out = out_handle.id == AGES_NULL_ID ? in : find_mesh(ctx, out_handle);
    return source && out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

}  // namespace

namespace api {

ages_result AGES_CALL op_marching_cubes(ages_plugin_ctx* ctx, const ages_geom_marching_cubes_opts* opts,
                                        const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_MARCHING_CUBES_OPTS_VERSION)) return r;
    const ages_geom_grid& grid = opts->grid;
    if (!is_finite_value(opts->iso_value) || opts->root_steps < 0 || opts->root_steps > 64) {
        return AGES_ERR_INVALID_ARG;
    }
    if (grid.nx < 2 || grid.ny < 2 || grid.nz < 2 || !is_finite_value(grid.origin.x) ||
        !is_finite_value(grid.origin.y) || !is_finite_value(grid.origin.z) || !is_finite_value(grid.cell_size) ||
        !(grid.cell_size > 0)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (grid.nx > kMaxSide || grid.ny > kMaxSide || grid.nz > kMaxSide || grid_too_large(grid.nx, grid.ny, grid.nz)) {
        return AGES_GEOM_ERR_TOO_LARGE;
    }
    const uint64_t total = static_cast<uint64_t>(grid.nx) * grid.ny * grid.nz;
    if (!view_holds(grid.values, total, sizeof(float))) return AGES_ERR_INVALID_ARG;
    MeshObject* out = find_mesh(ctx, opts->out);
    if (!out) return AGES_ERR_INVALID_HANDLE;

    const GridField field{&grid, FVector3d(grid.origin.x, grid.origin.y, grid.origin.z), grid.cell_size,
                          opts->iso_value};
    for (uint64_t i = 0; i < total; ++i) {
        if ((i & 0xfffff) == 0 && exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
        float v;
        view_read(grid.values, i, &v, sizeof(v));
        if (!is_finite_value(v)) return AGES_ERR_INVALID_ARG;
    }

    FMarchingCubes cubes;
    cubes.CubeSize = field.cell;
    // Unreal marches (int)(width / cube) + 1 cells, so end half a cell short of the last sample.
    cubes.Bounds = FAxisAlignedBox3d(field.origin,
                                     field.origin + field.cell * FVector3d(grid.nx - 1.5, grid.ny - 1.5, grid.nz - 1.5));
    cubes.IsoValue = 0;
    cubes.bEnableValueCaching = false;
    cubes.RootMode = opts->root_steps > 0 ? ERootfindingModes::Bisection : ERootfindingModes::SingleLerp;
    cubes.RootModeSteps = opts->root_steps;
    cubes.CancelF = [&exec]() { return exec.cancelled(); };
    cubes.Implicit = [&field](const FVector3d& p) { return field.sample(p); };
    cubes.Generate();
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    return commit_surface(ctx, *out, cubes, exec);
}

ages_result AGES_CALL op_solidify(ages_plugin_ctx* ctx, const ages_geom_solidify_opts* opts,
                                  const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_SOLIDIFY_OPTS_VERSION)) return r;
    if (!is_size(opts->cell_size) || !is_size(opts->winding_threshold) || !is_size(opts->extend_bounds) ||
        opts->surface_search_steps < 0 || opts->surface_search_steps > 64 ||
        (opts->flags & ~AGES_GEOM_SOLIDIFY_NOT_SOLID_AT_BOUNDARIES)) {
        return AGES_ERR_INVALID_ARG;
    }
    const MeshObject* source = nullptr;
    MeshObject* out = nullptr;
    if (ages_result r = find_in_out(ctx, opts->mesh, opts->out, source, out)) return r;
    if (source->Mesh.TriangleCount() == 0) return commit_empty(ctx, *out, exec);

    const FAxisAlignedBox3d bounds = source->Mesh.GetBounds();
    const FVector3d size = bounds.Max - bounds.Min;
    const double largest = bounds.MaxDim();
    // AGES-UNITS: "0 = default" follows the mesh's size, not Unreal's absolute cell size of 1.
    double cell = opts->cell_size > 0 ? opts->cell_size : largest / 64.0;
    if (!(cell > 0) || !is_finite_value(largest)) return AGES_GEOM_ERR_FAILED;
    double extend = opts->extend_bounds > 0 ? opts->extend_bounds : cell;
    if ((largest + 2 * extend) / cell > kMaxSide - 4) {
        cell = opts->extend_bounds > 0 ? (largest + 2 * extend) / (kMaxSide - 6) : largest / (kMaxSide - 8);
        if (opts->extend_bounds == 0) extend = cell;
        exec.warn(AGES_GEOM_WARN_CLAMPED);
    }
    if (!is_finite_value(cell) || !is_finite_value(extend) || !(cell > 0)) return AGES_GEOM_ERR_FAILED;
    auto cells = [&](double width) { return (width + 2 * extend) / cell + 3; };
    if (grid_too_large(cells(size.X), cells(size.Y), cells(size.Z))) return AGES_GEOM_ERR_TOO_LARGE;

    FDynamicMeshAABBTree3 tree(&source->Mesh);
    TFastWindingTree<FDynamicMesh3> winding(&tree);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    TImplicitSolidify<FDynamicMesh3> solidify(&source->Mesh, &tree, &winding);
    solidify.MeshCellSize = cell;
    solidify.ExtendBounds = extend;
    solidify.WindingThreshold = opts->winding_threshold > 0 ? opts->winding_threshold : 0.5;
    solidify.SurfaceSearchSteps = opts->surface_search_steps > 0 ? opts->surface_search_steps : 4;
    solidify.bSolidAtBoundaries = !(opts->flags & AGES_GEOM_SOLIDIFY_NOT_SOLID_AT_BOUNDARIES);
    solidify.CancelF = [&exec]() { return exec.cancelled(); };
    const FMeshShapeGenerator& surface = solidify.Generate();
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    // Nothing inside (an open sheet, say): keep the input rather than emptying it.
    if (surface.Triangles.Num() == 0) return AGES_GEOM_ERR_FAILED;
    return commit_surface(ctx, *out, surface, exec);
}

ages_result AGES_CALL op_morphology(ages_plugin_ctx* ctx, const ages_geom_morphology_opts* opts,
                                    const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_MORPHOLOGY_OPTS_VERSION)) return r;
    if (opts->operation < AGES_GEOM_MORPH_DILATE || opts->operation > AGES_GEOM_MORPH_OPEN || opts->flags != 0 ||
        !is_size(opts->distance) || !(opts->distance > 0) || !is_size(opts->grid_cell_size) ||
        !is_size(opts->mesh_cell_size)) {
        return AGES_ERR_INVALID_ARG;
    }
    const MeshObject* source = nullptr;
    MeshObject* out = nullptr;
    if (ages_result r = find_in_out(ctx, opts->mesh, opts->out, source, out)) return r;
    if (source->Mesh.TriangleCount() == 0) return commit_empty(ctx, *out, exec);

    const FAxisAlignedBox3d bounds = source->Mesh.GetBounds();
    const FVector3d size = bounds.Max - bounds.Min;
    const double distance = opts->distance;
    // AGES-UNITS: defaults follow the offset distance and the mesh's size.
    double grid_cell = opts->grid_cell_size > 0 ? opts->grid_cell_size
                                                : FMath::Max(distance / 4.0, bounds.MaxDim() / 256.0);
    double mesh_cell = opts->mesh_cell_size > 0 ? opts->mesh_cell_size : grid_cell;
    // Both passes together reach at most two offsets beyond the mesh on each side.
    const double reach = bounds.MaxDim() + 4 * distance;
    const double smallest_cell = reach / (kMaxMorphologySide - 10);
    if (grid_cell < smallest_cell || mesh_cell < smallest_cell) {
        grid_cell = FMath::Max(grid_cell, smallest_cell);
        mesh_cell = FMath::Max(mesh_cell, smallest_cell);
        exec.warn(AGES_GEOM_WARN_CLAMPED);
    }
    // The distance field stores its cell size and positions as floats.
    if (!(static_cast<float>(grid_cell) > 0) || !is_finite_value(static_cast<float>(reach)) ||
        !is_finite_value(static_cast<float>(grid_cell)) || !is_finite_value(mesh_cell)) {
        return AGES_GEOM_ERR_FAILED;
    }
    const double fine = FMath::Min(grid_cell, mesh_cell);
    auto cells = [&](double width) { return (width + 4 * distance) / fine + 8; };
    if (grid_too_large(cells(size.X), cells(size.Y), cells(size.Z))) return AGES_GEOM_ERR_TOO_LARGE;

    FDynamicMeshAABBTree3 tree(&source->Mesh);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    TImplicitMorphology<FDynamicMesh3> morphology;
    morphology.Source = &source->Mesh;
    morphology.SourceSpatial = &tree;
    // The enum values match Unreal's in order.
    morphology.MorphologyOp = static_cast<TImplicitMorphology<FDynamicMesh3>::EMorphologyOp>(opts->operation);
    morphology.Distance = distance;
    morphology.GridCellSize = grid_cell;
    morphology.MeshCellSize = mesh_cell;
    morphology.CancelF = [&exec]() { return exec.cancelled(); };
    const FMeshShapeGenerator& surface = morphology.Generate();
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    return commit_surface(ctx, *out, surface, exec);
}

ages_result AGES_CALL op_sdf(ages_plugin_ctx* ctx, const ages_geom_sdf_opts* opts, const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    if (ages_result r = check_struct(opts, AGES_GEOM_SDF_OPTS_VERSION)) return r;
    if ((opts->flags & ~AGES_GEOM_SDF_SIGN_WINDING) || opts->nx == 0 || opts->ny == 0 || opts->nz == 0 ||
        !is_finite_value(opts->origin.x) || !is_finite_value(opts->origin.y) || !is_finite_value(opts->origin.z) ||
        !is_finite_value(opts->cell_size) || !(opts->cell_size > 0) || !is_size(opts->narrow_band)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (opts->nx > kMaxSide || opts->ny > kMaxSide || opts->nz > kMaxSide ||
        grid_too_large(opts->nx, opts->ny, opts->nz)) {
        return AGES_GEOM_ERR_TOO_LARGE;
    }
    const uint64_t total = static_cast<uint64_t>(opts->nx) * opts->ny * opts->nz;
    if (!view_holds(opts->values, total, sizeof(float))) return AGES_ERR_INVALID_ARG;
    const MeshObject* source = find_mesh(ctx, opts->mesh);
    if (!source) return AGES_ERR_INVALID_HANDLE;

    const float cell = opts->cell_size;
    float band = opts->narrow_band > 0 ? opts->narrow_band : 3 * cell;
    if (band / cell > kMaxSide) {
        band = static_cast<float>(kMaxSide) * cell;
        exec.warn(AGES_GEOM_WARN_CLAMPED);
    }
    if (!is_finite_value(band)) return AGES_ERR_INVALID_ARG;

    if (source->Mesh.TriangleCount() == 0) {
        for (uint64_t i = 0; i < total; ++i) view_write(opts->values, i, &band, sizeof(band));
        return exec.success();
    }

    FDynamicMeshAABBTree3 tree(&source->Mesh);
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    // The winding tree has to outlive the field, which calls it.
    TUniquePtr<TFastWindingTree<FDynamicMesh3>> winding;
    TSparseNarrowBandMeshSDF<FDynamicMesh3> field(&source->Mesh, cell, &tree);
    field.ExactBandWidth = FMath::Max(1, FMath::CeilToInt32(band / cell));
    field.ApproxMaxCellsPerDimension = 1 << 20;  // the grid is explicit
    field.ComputeMode = TSparseNarrowBandMeshSDF<FDynamicMesh3>::EComputeModes::NarrowBandOnly;
    field.InsideMode = TSparseNarrowBandMeshSDF<FDynamicMesh3>::EInsideModes::CrossingCount;
    field.bWantClosestTriGrid = false;
    field.bWantIntersectionsGrid = false;
    field.ExplicitOrigin = FVector3f(opts->origin.x, opts->origin.y, opts->origin.z);
    field.ExplicitDims = FVector3i(static_cast<int32>(opts->nx), static_cast<int32>(opts->ny),
                                   static_cast<int32>(opts->nz));
    field.MinFarValue = 2 * band;
    field.CancelF = [&exec]() { return exec.cancelled(); };
    if (opts->flags & AGES_GEOM_SDF_SIGN_WINDING) {
        winding = MakeUnique<TFastWindingTree<FDynamicMesh3>>(&tree);
        const TFastWindingTree<FDynamicMesh3>* built = winding.Get();
        field.IsInsideFunction = [built](const FVector3d& p) { return built->IsInside(p, 0.5); };
    }
    const bool computed = field.Compute(tree.GetBoundingBox());
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    if (!computed) return AGES_GEOM_ERR_FAILED;

    // Past this point the caller's view is written, so cancel is not polled again.
    uint64_t index = 0;
    for (int32 k = 0; k < field.ExplicitDims.Z; ++k) {
        for (int32 j = 0; j < field.ExplicitDims.Y; ++j) {
            for (int32 i = 0; i < field.ExplicitDims.X; ++i, ++index) {
                float v = field.At(i, j, k);
                if (!(FMath::Abs(v) <= band)) v = v < 0 ? -band : band;
                view_write(opts->values, index, &v, sizeof(v));
            }
        }
    }
    return exec.success();
}

}  // namespace api

}  // namespace geom
}  // namespace ages
