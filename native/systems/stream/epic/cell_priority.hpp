// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/WorldPartitionRuntimeCellData.h,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeCellData.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeCellDataSpatialHash.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeCellDataHashSet.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-cell streaming source info and the cell sort order.
// Changes: plain structs in place of the cell data objects; float, ground-plane
// coordinates (u, v, h); source velocity is converted to centimetres per second
// before it bends the facing; the streaming ratios are computed in stream_perf;
// the sort compares the spatial term exactly (no "nearly equal" band) and breaks
// ties on the cell index; grid priority sorts between cell priority and the
// spatial term. The extent-first variant (base of the fixed-grid cell data) is
// here too; the runtime uses the base order.
#ifndef AGES_STREAM_EPIC_CELL_PRIORITY_HPP
#define AGES_STREAM_EPIC_CELL_PRIORITY_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

constexpr float kNoValue = 3.402823466e+38f;  // "no source yet"

// What the sources hitting one cell add up to.
struct CellSourceInfo {
    float spatial = kNoValue;       // lowest distance ratio x angle ratio
    float dist_sq = kNoValue;       // to the closest source, from the content bounds
    float slow_ratio = kNoValue;    // lowest streaming ratio
    float block_ratio = kNoValue;   // lowest streaming ratio of a blocking source
    uint8_t source_priority = 255;  // lowest number wins
    uint8_t blocking = 0;           // requested by a blocking source, and the cell may block
};

struct SourceContribution {
    int32_t priority;       // 0..255
    bool block_on_slow;     // the source may block
    bool velocity_sort;
    float velocity_cm[3];   // ground coordinates, centimetres per second
    float center[3];        // shape centre, ground coordinates
    float axis[3];          // shape axis, unit
    float radius;
};

// `ratio` is this source's streaming ratio for the cell (stream_perf).
void append_source_info(CellSourceInfo* info, const SourceContribution& s, const float content_min[3],
                        const float content_max[3], bool cell_blocks_on_slow, float ratio);

// Sort order of the base cell data:
//   source priority (low first), level (high first), cell + layer priority
//   (low first), grid priority (low first), spatial term (low first), index.
struct CellSortKey {
    int64_t priority;
    int32_t level;
    int32_t grid_priority;
    float spatial;
    uint32_t cell;
    uint8_t source_priority;
};

inline bool sort_before(const CellSortKey& a, const CellSortKey& b)
{
    if (a.source_priority != b.source_priority) return a.source_priority < b.source_priority;
    if (a.level != b.level) return a.level > b.level;
    if (a.priority != b.priority) return a.priority < b.priority;
    if (a.grid_priority != b.grid_priority) return a.grid_priority < b.grid_priority;
    if (a.spatial != b.spatial) return a.spatial < b.spatial;
    return a.cell < b.cell;
}

/* ---- the extent-first variant ---------------------------------------------- */
// How much looking away from a cell pushes it back, 0..1 of the angle.
constexpr float kAngleContribution = 0.4f;

// (angle / pi)^0.4, angle 0 when the forward segment crosses the cell.
float source_to_cell_angle_factor(const float source_uv[2], const float axis_uv[2], float radius,
                                  const float cell_center_uv[2], float cell_extent);

// One source's share of a cell's sorting distance.
struct SourceWeight {
    float dist_sq;       // 2D distance to the cell position, squared
    float angle_factor;
    int32_t priority;    // 0..255
};

float merge_sorting_distance(const SourceWeight* sources, uint32_t count);

struct ExtentSortKey {
    int64_t priority;
    float extent;            // cell half size: larger cells first
    float sorting_distance;  // merge_sorting_distance
    float raw_dist_sq;
    uint32_t cell;
    uint8_t source_priority;
};

bool sort_before(const ExtentSortKey& a, const ExtentSortKey& b);

}  // namespace stream
}  // namespace ages

#endif
