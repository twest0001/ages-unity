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
// See gen_cells.hpp for the list of changes.
#include "epic/gen_cells.hpp"

#include <string.h>

namespace ages {
namespace stream {

namespace {

constexpr uint32_t kNone = AGES_STREAM_NONE;

uint64_t mix(uint64_t h, uint64_t v)
{
    h ^= v;
    h *= 1099511628211ull;
    return h ^ (h >> 29);
}

}  // namespace

void ground_box_add(GroundBox* box, const GroundBox& other)
{
    for (int axis = 0; axis < 3; ++axis) {
        if (other.min[axis] < box->min[axis]) box->min[axis] = other.min[axis];
        if (other.max[axis] > box->max[axis]) box->max[axis] = other.max[axis];
    }
}

bool grid_is_2d(const GridSetup& grid)
{
    return grid.kind == AGES_STREAM_GRID_SQUARE || !(grid.flags & AGES_STREAM_GRID_3D);
}

bool place_content(const GridSetup& grid, const CellContent& content, GridPlacement* out)
{
    if (!content.spatial) {
        *out = grid_always_loaded();
        return true;
    }
    if (grid.kind == AGES_STREAM_GRID_SQUARE) {
        *out = square_place(grid.square, content.bounds.min, content.bounds.max, content.by_location);
        return true;
    }
    return loose_place(grid.loose, content.bounds.min, content.bounds.max, content.by_location, out);
}

void LayerSets::init(Host host)
{
    pool_.init(host, AGES_MEM_TEMP);
    sets_.init(host, AGES_MEM_TEMP);
    heads_.init(host);
}

bool LayerSets::intern(const uint32_t* layers, uint32_t count, uint32_t* out_id)
{
    uint64_t hash = 14695981039346656037ull;
    for (uint32_t i = 0; i < count; ++i) hash = mix(hash, layers[i]);

    uint32_t head = kNone;
    heads_.find(hash, &head);
    for (uint32_t id = head; id != kNone; id = sets_[id].next) {
        if (sets_[id].count == count &&
            (count == 0 || memcmp(this->layers(id), layers, size_t(count) * sizeof *layers) == 0)) {
            *out_id = id;
            return true;
        }
    }
    const Set set = {pool_.size(), count, head};
    const uint32_t id = sets_.size();
    if (!pool_.append(layers, count) || !sets_.push(set) || !heads_.set(hash, id)) return false;
    *out_id = id;
    return true;
}

void CellTable::init(Host host)
{
    cells_.init(host, AGES_MEM_TEMP);
    heads_.init(host);
}

bool CellTable::add(const GridSetup& grid, const CellContent& content, const GridPlacement& place,
                    uint32_t* out_cell)
{
    uint64_t hash = mix(14695981039346656037ull, content.grid);
    hash = mix(hash, uint32_t(place.level));
    for (int axis = 0; axis < 3; ++axis) hash = mix(hash, uint32_t(place.coord[axis]));
    hash = mix(hash, content.set);

    const bool proxy = (grid.flags & AGES_STREAM_GRID_PROXY) != 0;
    const uint32_t block = !proxy && (content.block_on_slow || (grid.flags & AGES_STREAM_GRID_BLOCK_ON_SLOW))
                               ? AGES_STREAM_CELL_BLOCK_ON_SLOW
                               : 0u;

    uint32_t head = kNone;
    heads_.find(hash, &head);
    for (uint32_t i = head; i != kNone; i = cells_[i].next) {
        Cell& cell = cells_[i];
        if (cell.grid != content.grid || cell.set != content.set || cell.place.level != place.level ||
            cell.place.coord[0] != place.coord[0] || cell.place.coord[1] != place.coord[1] ||
            cell.place.coord[2] != place.coord[2])
            continue;
        if (content.priority < cell.priority) cell.priority = content.priority;
        cell.flags |= block;
        ground_box_add(&cell.content, content.bounds);
        *out_cell = i;
        return true;
    }

    Cell cell = {};
    cell.grid = content.grid;
    cell.set = content.set;
    cell.place = place;
    cell.priority = content.priority;
    cell.flags = (place.always_loaded ? AGES_STREAM_CELL_ALWAYS_LOADED : AGES_STREAM_CELL_SPATIAL) | block |
                 (proxy ? AGES_STREAM_CELL_PROXY : 0u) | (grid_is_2d(grid) ? AGES_STREAM_CELL_2D : 0u);
    cell.content = content.bounds;
    cell.next = head;
    const uint32_t index = cells_.size();
    if (!cells_.push(cell) || !heads_.set(hash, index)) return false;
    *out_cell = index;
    return true;
}

GroundBox cell_streaming_bounds(const GridSetup& grid, const Cell& cell, uint32_t bounds_mode)
{
    if (bounds_mode == AGES_STREAM_BOUNDS_CONTENT || cell.place.always_loaded) return cell.content;
    GroundBox out = cell.content;
    const int axes = grid_is_2d(grid) ? 2 : 3;  // 2D: any height
    for (int axis = 0; axis < axes; ++axis) {
        const double lo = cell.place.cell_min[axis];
        const double hi = cell.place.cell_max[axis];
        if (bounds_mode == AGES_STREAM_BOUNDS_CELL) {
            out.min[axis] = lo;
            out.max[axis] = hi;
        } else {  // MIN_CONTENT: the cell box clipped to the content
            out.min[axis] = out.min[axis] < lo ? lo : (out.min[axis] > hi ? hi : out.min[axis]);
            out.max[axis] = out.max[axis] > hi ? hi : (out.max[axis] < lo ? lo : out.max[axis]);
        }
    }
    return out;
}

}  // namespace stream
}  // namespace ages
