// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.h
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Square grid: fixed power-of-two levels over the bounds of the world, in ground
// coordinates (u, v). Level 0 has the smallest cells; each level doubles the cell
// size; the top level is one cell, which is always loaded.
//
// Changes from the original:
//  - plain functions over doubles; the cell size may be fractional (the original's
//    is an integer number of units);
//  - coordinates reported to callers are centred (local - size/2, the original's
//    "global" coordinates), so they don't change when the world grows;
//  - the first candidate level is found by doubling, not with log2;
//  - the "place small objects by location" setting became a per-object request,
//    without the original's area test; partition-actor placement is dropped;
//  - worlds needing more than 2^30 cells per axis are refused.
#ifndef AGES_STREAM_EPIC_GRID_SQUARE_HPP
#define AGES_STREAM_EPIC_GRID_SQUARE_HPP

#include <stdint.h>

namespace ages {
namespace stream {

// Where a box lands in a grid. cell_min/cell_max are the cell's box in ground
// space (u, v, h); axes the grid doesn't divide are left 0.
struct GridPlacement {
    bool always_loaded;  // no spatial cell: the grid's always-loaded cell
    int32_t level;       // INT32_MAX when always_loaded
    int32_t coord[3];    // 0 when always_loaded
    double cell_min[3];
    double cell_max[3];
};

// The placement used for non-spatial content.
GridPlacement grid_always_loaded();

struct SquareGrid {
    double origin[2];
    double cell_size;     // level 0
    int64_t grid_size;    // cells per axis at level 0 (a power of two)
    int32_t level_count;  // log2(grid_size) + 1
    bool aligned;         // false: levels are offset by half a cell (size + 1 cells, except the top)
};

// world_min/world_max: ground bounds of all spatial content (null when there is
// none). False when the world is too large for the cell size.
bool square_grid_init(SquareGrid* out, const double origin[2], double cell_size, const double* world_min,
                      const double* world_max, bool aligned);

int64_t square_level_size(const SquareGrid& grid, int32_t level);  // cells per axis
double square_level_cell_size(const SquareGrid& grid, int32_t level);

// Clamped range of local cell coordinates a box touches at a level. False if the
// box misses the grid. A box ending exactly on a cell edge touches the next cell.
bool square_cell_range(const SquareGrid& grid, int32_t level, const double min[2], const double max[2],
                       int64_t out_min[2], int64_t out_max[2]);

// The lowest level whose cells contain the box (exactly one cell touched), or,
// with by_location, the level-0 cell under the box centre.
GridPlacement square_place(const SquareGrid& grid, const double min[2], const double max[2], bool by_location);

}  // namespace stream
}  // namespace ages

#endif
