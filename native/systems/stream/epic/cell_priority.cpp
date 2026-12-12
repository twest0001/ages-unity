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
// See cell_priority.hpp for the changes.
#include "epic/cell_priority.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace stream {

namespace dm = ages::dmath;

namespace {

float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

// x^(2/5): the fifth root of x squared, by Newton's method (no libm pow, so the
// result is the same everywhere).
float pow_two_fifths(float x)
{
    const double target = double(x) * double(x);
    if (!(target > 0.0)) return 0.0f;
    double y = 1.0;  // x <= 1, so starting at 1 converges from above
    for (int i = 0; i < 64; ++i) {
        const double y4 = y * y * y * y;
        const double next = y - (y4 * y - target) / (5.0 * y4);
        if (!(next < y)) break;
        y = next;
    }
    return float(y);
}

bool segment_meets_box(const float a[2], const float b[2], const float lo[2], const float hi[2])
{
    float t0 = 0.0f, t1 = 1.0f;
    for (int i = 0; i < 2; ++i) {
        const float d = b[i] - a[i];
        if (d == 0.0f) {
            if (a[i] < lo[i] || a[i] > hi[i]) return false;
            continue;
        }
        float near = (lo[i] - a[i]) / d, far = (hi[i] - a[i]) / d;
        if (near > far) {
            const float t = near;
            near = far;
            far = t;
        }
        if (near > t0) t0 = near;
        if (far < t1) t1 = far;
        if (t0 > t1) return false;
    }
    return true;
}

}  // namespace

void append_source_info(CellSourceInfo* info, const SourceContribution& s, const float content_min[3],
                        const float content_max[3], bool cell_blocks_on_slow, float ratio)
{
    // Cosine angle from cell to source direction.
    float to_source[3];
    float dist_sq = 0.0f;
    bool inside = true;
    for (int i = 0; i < 3; ++i) {
        const float c = s.center[i];
        to_source[i] = c - clampf(c, content_min[i], content_max[i]);
        dist_sq += to_source[i] * to_source[i];
        inside = inside && c >= content_min[i] && c <= content_max[i];
    }

    float cos_angle = -1.0f;
    if (!inside) {
        float axis[3] = {s.axis[0], s.axis[1], s.axis[2]};
        if (s.velocity_sort) {
            float len_sq = 0.0f;
            for (int i = 0; i < 3; ++i) {
                axis[i] += s.velocity_cm[i];
                len_sq += axis[i] * axis[i];
            }
            const float inv = len_sq > 1e-8f ? 1.0f / dm::sqrt(len_sq) : 0.0f;
            for (float& a : axis) a *= inv;
        }
        const float inv = dist_sq > 1e-8f ? 1.0f / dm::sqrt(dist_sq) : 0.0f;
        cos_angle = (axis[0] * to_source[0] + axis[1] * to_source[1] + axis[2] * to_source[2]) * inv;
    }
    const float cos_ratio = cos_angle * 0.5f + 0.5f;

    const uint8_t priority = uint8_t(s.priority < 0 ? 0 : s.priority > 255 ? 255 : s.priority);
    if (priority < info->source_priority) info->source_priority = priority;

    if (cell_blocks_on_slow && s.block_on_slow) {
        info->blocking = 1;
        if (ratio < info->block_ratio) info->block_ratio = ratio;
    }
    if (dist_sq < info->dist_sq) info->dist_sq = dist_sq;
    if (ratio < info->slow_ratio) info->slow_ratio = ratio;

    // Distance from cell to source ratio, then the priority for this source.
    const float radius_sq = s.radius * s.radius;
    const float distance_ratio = radius_sq > 1e-8f ? clampf(dist_sq / radius_sq, 0.0f, 1.0f) : 0.0f;
    const float spatial = distance_ratio * cos_ratio;
    if (spatial < info->spatial) info->spatial = spatial;
}

float source_to_cell_angle_factor(const float source_uv[2], const float axis_uv[2], float radius,
                                  const float cell_center_uv[2], float cell_extent)
{
    const float lo[2] = {cell_center_uv[0] - cell_extent, cell_center_uv[1] - cell_extent};
    const float hi[2] = {cell_center_uv[0] + cell_extent, cell_center_uv[1] + cell_extent};
    const float end[2] = {source_uv[0] + axis_uv[0] * radius, source_uv[1] + axis_uv[1] * radius};

    float angle = 0.0f;
    if (!segment_meets_box(source_uv, end, lo, hi)) {
        // Smallest angle over the four corners and the centre of the cell.
        float max_dot = 0.0f;
        float fu = axis_uv[0], fv = axis_uv[1];
        const float flen = dm::sqrt(fu * fu + fv * fv);
        if (flen > 1e-8f) {
            fu /= flen;
            fv /= flen;
        }
        const float points[5][2] = {{lo[0], lo[1]}, {lo[0], hi[1]}, {hi[0], lo[1]}, {hi[0], hi[1]},
                                    {cell_center_uv[0], cell_center_uv[1]}};
        for (const auto& p : points) {
            float u = p[0] - source_uv[0], v = p[1] - source_uv[1];
            const float len = dm::sqrt(u * u + v * v);
            if (len > 1e-8f) {
                u /= len;
                v /= len;
            }
            const float dot = fu * u + fv * v;
            if (dot > max_dot) max_dot = dot;
        }
        if (max_dot > 1.0f) max_dot = 1.0f;
        angle = dm::atan2(dm::sqrt(1.0f - max_dot * max_dot), max_dot) / dm::kPi;  // acos
        if (angle < 0.0f) angle = -angle;
    }
    const float normalized = clampf(angle, dm::kPi / 180.0f, 1.0f);
    return pow_two_fifths(normalized);
}

float merge_sorting_distance(const SourceWeight* sources, uint32_t count)
{
    float total = 0.0f;
    for (uint32_t i = 0; i < count; ++i) total += 1.0f - float(sources[i].priority) / 255.0f;

    float best_weight = 0.0f, best = 0.0f, weighted = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float factor = sources[i].angle_factor;
        const float modulated = sources[i].dist_sq * factor * factor;
        const float weight = 1.0f - float(sources[i].priority) / 255.0f;
        if (total > 0.0f) weighted += modulated * weight / total;
        // The highest priority source with the smallest modulated distance.
        if (i == 0 || (modulated < best && weight >= best_weight)) {
            best = modulated;
            best_weight = weight;
        }
    }
    if (!(total > 0.0f)) return best;
    return best < weighted ? best : weighted;
}

bool sort_before(const ExtentSortKey& a, const ExtentSortKey& b)
{
    if (a.source_priority != b.source_priority) return a.source_priority < b.source_priority;
    if (a.extent != b.extent) return a.extent > b.extent;
    if (a.priority != b.priority) return a.priority < b.priority;
    if (a.sorting_distance != b.sorting_distance) return a.sorting_distance < b.sorting_distance;
    if (a.raw_dist_sq != b.raw_dist_sq) return a.raw_dist_sq < b.raw_dist_sq;
    return a.cell < b.cell;
}

}  // namespace stream
}  // namespace ages
