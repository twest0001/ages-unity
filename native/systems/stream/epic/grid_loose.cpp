// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See grid_loose.hpp for the list of changes.
#include "epic/grid_loose.hpp"

namespace ages {
namespace stream {

namespace {

constexpr int32_t kMaxLevel = 62;

double level_cell_size(const LooseGrid& grid, int32_t level)
{
    return grid.cell_size * double(int64_t(1) << level);
}

bool cell_coords(const LooseGrid& grid, const double pos[3], int32_t level, int32_t out[3])
{
    const double cell = level_cell_size(grid, level);
    const int axes = grid.is_3d ? 3 : 2;
    out[2] = 0;
    for (int axis = 0; axis < axes; ++axis) {
        const double q = (pos[axis] - grid.origin[axis]) / cell;
        if (!(q >= -2147483648.0 && q < 2147483648.0)) return false;
        const int64_t i = int64_t(q);  // truncates; no libm needed
        out[axis] = int32_t(q < double(i) ? i - 1 : i);
    }
    return true;
}

void cell_bounds(const LooseGrid& grid, const int32_t coord[3], int32_t level, double out_min[3],
                 double out_max[3])
{
    const double cell = level_cell_size(grid, level);
    const int axes = grid.is_3d ? 3 : 2;
    for (int axis = 0; axis < 3; ++axis) {
        out_min[axis] = axis < axes ? grid.origin[axis] + double(coord[axis]) * cell : 0.0;
        out_max[axis] = axis < axes ? out_min[axis] + cell : 0.0;
    }
}

}  // namespace

int32_t loose_level_for_box(const LooseGrid& grid, const double min[3], const double max[3])
{
    const int axes = grid.is_3d ? 3 : 2;
    double max_length = 0.0;
    for (int axis = 0; axis < axes; ++axis)
        if (max[axis] - min[axis] > max_length) max_length = max[axis] - min[axis];

    int32_t level = 0;
    while (level_cell_size(grid, level) < max_length) {
        if (level == kMaxLevel) return -1;
        ++level;
    }

    if (level) {
        double center[3];
        for (int axis = 0; axis < 3; ++axis) center[axis] = (min[axis] + max[axis]) * 0.5;
        int32_t coord[3];
        if (cell_coords(grid, center, level - 1, coord)) {
            double lo[3], hi[3];
            cell_bounds(grid, coord, level - 1, lo, hi);
            double max_underlap = 0.0;
            for (int axis = 0; axis < axes; ++axis) {
                if (lo[axis] - min[axis] > max_underlap) max_underlap = lo[axis] - min[axis];
                if (max[axis] - hi[axis] > max_underlap) max_underlap = max[axis] - hi[axis];
            }
            // Allow objects that slightly exceed the cell size into the lower level.
            // Large objects shouldn't grow cells to their maximum extent (half a
            // cell on each axis), so only a quarter is allowed on each axis.
            if (max_underlap < grid.cell_size / 4.0) return level - 1;
        }
    }
    return level;
}

bool loose_place(const LooseGrid& grid, const double min[3], const double max[3], bool by_location,
                 GridPlacement* out)
{
    const int32_t level = by_location ? 0 : loose_level_for_box(grid, min, max);
    if (level < 0) return false;
    double center[3];
    for (int axis = 0; axis < 3; ++axis) center[axis] = (min[axis] + max[axis]) * 0.5;
    *out = GridPlacement{};
    out->level = level;
    if (!cell_coords(grid, center, level, out->coord)) return false;
    cell_bounds(grid, out->coord, level, out->cell_min, out->cell_max);
    return true;
}

}  // namespace stream
}  // namespace ages
