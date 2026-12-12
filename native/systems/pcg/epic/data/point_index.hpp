// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Data/PCGBasePointData.cpp (point octree queries)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A sorted-cell index over boxes, used where the original uses an octree. Query
// results come back in ascending index order, whatever the cell layout.
#ifndef AGES_PCG_EPIC_POINT_INDEX_HPP
#define AGES_PCG_EPIC_POINT_INDEX_HPP

#include "ages/core/array.hpp"
#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

struct PointData;

struct PointIndex {
    struct Entry {
        uint64_t key;
        uint32_t index;
        uint32_t _pad;
    };
    ages::Array<Box> boxes;  // by item index
    ages::Array<Entry> entries;
    double inv_cell;
    Vec3 max_half;

    void init(ages::Host host)
    {
        boxes.init(host, AGES_MEM_GENERAL);
        entries.init(host, AGES_MEM_GENERAL);
        inv_cell = 1.0;
        max_half = v3(0, 0, 0);
    }
    // Index the boxes already pushed into `boxes`. `min_cell` bounds the cell size.
    bool build(double min_cell = 0.0);
    // Indices of boxes touching `q`, ascending. Clears `out`.
    bool query(const Box& q, ages::Array<uint32_t>& out) const;
};

// The index of a point item's density bounds (host space), built on first use.
const PointIndex* point_index(const PointData* d);
void point_index_free(ages::Host& host, PointIndex* index);

}  // namespace pcg
}  // namespace ages

#endif
