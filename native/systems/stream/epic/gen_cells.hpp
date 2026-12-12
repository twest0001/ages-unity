// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeSpatialHash.cpp
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSetStreamingGeneration.cpp
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.cpp
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeHash.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cells from content: placement into a grid, one cell per (grid, level, coords,
// layer set), cell flags and the streaming bounds modes. All boxes are in ground
// space (u, v, h).
//
// Changes from the original:
//  - flat records and a cell table instead of actors, actor sets and descriptors;
//  - layer sets are interned lists of layer indices; there are no content bundles,
//    client-only cells or cell transformers;
//  - the bounds mode is one setting for all cells and levels (the original has it
//    per grid and applies it at level 0 only), and the content box is kept apart
//    from the streaming bounds;
//  - 2D cells take their height from the content instead of an infinite box;
//  - a cell's priority is the lowest of its content's; layer priorities are added
//    at runtime, not at generation;
//  - block-on-slow comes from the grid or any member; proxy cells never block.
#ifndef AGES_STREAM_EPIC_GEN_CELLS_HPP
#define AGES_STREAM_EPIC_GEN_CELLS_HPP

#include "ages/ages_stream.h"
#include "ages/core/array.hpp"
#include "ages/core/hash_map.hpp"
#include "epic/grid_loose.hpp"
#include "epic/grid_square.hpp"

namespace ages {
namespace stream {

struct GroundBox {
    double min[3];
    double max[3];
};

void ground_box_add(GroundBox* box, const GroundBox& other);  // union

struct GridSetup {
    int32_t kind;  // AGES_STREAM_GRID_*
    uint32_t flags;
    SquareGrid square;
    LooseGrid loose;
};

bool grid_is_2d(const GridSetup& grid);

// What goes into a cell: one reference cluster, or one proxy.
struct CellContent {
    uint32_t grid;
    uint32_t set;  // LayerSets id
    int32_t priority;
    bool spatial;
    bool block_on_slow;
    bool by_location;
    GroundBox bounds;
};

// Pure: safe to call from parallel jobs. False when the box doesn't fit the grid.
bool place_content(const GridSetup& grid, const CellContent& content, GridPlacement* out);

// Interned layer sets. Ids are given in first-appearance order.
class LayerSets {
public:
    void init(Host host);
    // `layers` is sorted and unique. False when out of memory.
    bool intern(const uint32_t* layers, uint32_t count, uint32_t* out_id);
    const uint32_t* layers(uint32_t id) const { return pool_.data() + sets_[id].first; }
    uint32_t count(uint32_t id) const { return sets_[id].count; }

private:
    struct Set {
        uint32_t first;
        uint32_t count;
        uint32_t next;  // same hash
    };
    Array<uint32_t> pool_;
    Array<Set> sets_;
    HashMap64 heads_;
};

struct Cell {
    uint32_t grid;
    uint32_t set;
    GridPlacement place;
    int32_t priority;
    uint32_t flags;  // AGES_STREAM_CELL_*
    GroundBox content;
    uint32_t next;  // same hash
};

class CellTable {
public:
    void init(Host host);
    // Finds or creates the cell for this placement and adds the content to it.
    bool add(const GridSetup& grid, const CellContent& content, const GridPlacement& place, uint32_t* out_cell);
    uint32_t size() const { return cells_.size(); }
    const Cell& operator[](uint32_t i) const { return cells_[i]; }

private:
    Array<Cell> cells_;
    HashMap64 heads_;
};

// AGES_STREAM_BOUNDS_*: the box that range tests use.
GroundBox cell_streaming_bounds(const GridSetup& grid, const Cell& cell, uint32_t bounds_mode);

}  // namespace stream
}  // namespace ages

#endif
