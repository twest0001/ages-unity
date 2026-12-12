// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.h
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Loose hierarchical grid: unbounded, in ground space (u, v, h). The level of a
// box comes from its size, the cell from its centre, so content may overhang its
// cell. 2D cells are columns (height is ignored); 3D cells are cubes.
//
// Changes from the original:
//  - plain functions over doubles; the cell size may be fractional, so the
//    quarter-cell overhang limit is cell/4 exactly (the original truncates);
//  - the level is found by doubling, not with log2;
//  - an object may ask to be placed in a level-0 cell by its centre;
//  - boxes needing more than 62 levels or coordinates outside int32 are refused.
#ifndef AGES_STREAM_EPIC_GRID_LOOSE_HPP
#define AGES_STREAM_EPIC_GRID_LOOSE_HPP

#include "epic/grid_square.hpp"

namespace ages {
namespace stream {

struct LooseGrid {
    double origin[3];  // u, v, h
    double cell_size;  // level 0, > 0
    bool is_3d;
};

// The level for a box of this size at this place; -1 if it is too large.
int32_t loose_level_for_box(const LooseGrid& grid, const double min[3], const double max[3]);

// False if the box is too large or its cell coordinates don't fit in int32.
bool loose_place(const LooseGrid& grid, const double min[3], const double max[3], bool by_location,
                 GridPlacement* out);

}  // namespace stream
}  // namespace ages

#endif
