// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.h
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See grid_square.hpp for the list of changes.
#include "epic/grid_square.hpp"

namespace ages {
namespace stream {

namespace {

constexpr int64_t kMaxGridSize = int64_t(1) << 30;

double max2(double a, double b) { return a > b ? a : b; }
double abs1(double a) { return a < 0.0 ? -a : a; }

// floor() of a value already known to be far inside the int64 range, or clamped to it.
int64_t floor_to_int(double x)
{
    constexpr double kLimit = 4.0e18;
    if (!(x > -kLimit)) return -int64_t(4000000000000000000);
    if (x > kLimit) return int64_t(4000000000000000000);
    const int64_t i = int64_t(x);  // truncates; no libm needed
    return x < double(i) ? i - 1 : i;
}

int64_t cell_coord(const SquareGrid& grid, int32_t level, int axis, double p)
{
    return floor_to_int((p - grid.origin[axis]) / square_level_cell_size(grid, level) +
                        double(square_level_size(grid, level)) * 0.5);
}

GridPlacement cell_at(const SquareGrid& grid, int32_t level, const int64_t local[2])
{
    // The single top cell is the always-loaded cell.
    if (level >= grid.level_count - 1) return grid_always_loaded();
    GridPlacement out = {};
    out.level = level;
    const int64_t size = square_level_size(grid, level);
    const double cell = square_level_cell_size(grid, level);
    for (int axis = 0; axis < 2; ++axis) {
        out.coord[axis] = int32_t(local[axis] - (size >> 1));
        out.cell_min[axis] = grid.origin[axis] - double(size) * cell * 0.5 + double(local[axis]) * cell;
        out.cell_max[axis] = out.cell_min[axis] + cell;
    }
    return out;
}

}  // namespace

GridPlacement grid_always_loaded()
{
    GridPlacement out = {};
    out.always_loaded = true;
    out.level = INT32_MAX;
    return out;
}

bool square_grid_init(SquareGrid* out, const double origin[2], double cell_size, const double* world_min,
                      const double* world_max, bool aligned)
{
    int64_t grid_size = 1;
    int32_t level_count = 1;

    if (world_min && world_max && cell_size > 0.0) {
        double max_extent = 0.0;
        for (int axis = 0; axis < 2; ++axis) {
            max_extent = max2(max_extent, abs1(world_min[axis] - origin[axis]));
            max_extent = max2(max_extent, abs1(world_max[axis] - origin[axis]));
        }
        if (max_extent > 0.0) {
            const double cells = max_extent / cell_size;
            if (!(cells <= double(kMaxGridSize / 2))) return false;
            const int64_t whole = int64_t(cells);  // rounded up below; no libm needed
            const int64_t wanted = 2 * (cells > double(whole) ? whole + 1 : whole);
            while (grid_size < wanted) {
                grid_size *= 2;
                ++level_count;
            }
        }
    }

    out->origin[0] = origin[0];
    out->origin[1] = origin[1];
    out->cell_size = cell_size;
    out->grid_size = grid_size;
    out->level_count = level_count;
    out->aligned = aligned;
    return true;
}

int64_t square_level_size(const SquareGrid& grid, int32_t level)
{
    const int64_t size = grid.grid_size >> level;
    // Except for the top level, one extra cell breaks the alignment of cell edges
    // between levels, so objects near an edge are not all promoted to the top.
    if (!grid.aligned && level != grid.level_count - 1) return size + 1;
    return size;
}

double square_level_cell_size(const SquareGrid& grid, int32_t level)
{
    return grid.cell_size * double(int64_t(1) << level);
}

bool square_cell_range(const SquareGrid& grid, int32_t level, const double min[2], const double max[2],
                       int64_t out_min[2], int64_t out_max[2])
{
    const int64_t size = square_level_size(grid, level);
    for (int axis = 0; axis < 2; ++axis) {
        out_min[axis] = cell_coord(grid, level, axis, min[axis]);
        out_max[axis] = cell_coord(grid, level, axis, max[axis]);
        if (out_min[axis] >= size || out_max[axis] < 0) return false;
    }
    for (int axis = 0; axis < 2; ++axis) {
        if (out_min[axis] < 0) out_min[axis] = 0;
        if (out_max[axis] > size - 1) out_max[axis] = size - 1;
    }
    return true;
}

GridPlacement square_place(const SquareGrid& grid, const double min[2], const double max[2], bool by_location)
{
    if (by_location) {
        // The level-0 cell that holds the centre.
        int64_t local[2];
        const int64_t size = square_level_size(grid, 0);
        for (int axis = 0; axis < 2; ++axis) {
            local[axis] = cell_coord(grid, 0, axis, (min[axis] + max[axis]) * 0.5);
            if (local[axis] < 0 || local[axis] >= size) return grid_always_loaded();
        }
        return cell_at(grid, 0, local);
    }

    // The level cell that encompasses the whole box.
    const double required = max2(max[0] - min[0], max[1] - min[1]);
    int32_t first = 0;
    while (first < grid.level_count && square_level_cell_size(grid, first) < required) ++first;

    for (int32_t level = first; level < grid.level_count; ++level) {
        int64_t lo[2], hi[2];
        if (square_cell_range(grid, level, min, max, lo, hi) && lo[0] == hi[0] && lo[1] == hi[1])
            return cell_at(grid, level, lo);
    }
    return grid_always_loaded();
}

}  // namespace stream
}  // namespace ages
