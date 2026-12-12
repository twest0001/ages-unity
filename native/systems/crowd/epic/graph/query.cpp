// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/ZoneGraph/Source/ZoneGraph/Private/ZoneGraphQuery.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed; zones are rejected by their bounds instead of
// walking a bounding-volume tree; ties go to the lower lane index.

#include "src/crowd_internal.h"

namespace ages {
namespace crowd {

namespace dm = ages::dmath;

float lane_length(const Graph& g, uint32_t lane) { return g.points[g.lanes[lane].points_end - 1].distance; }

uint32_t lane_segment(const Graph& g, uint32_t lane, float distance)
{
    const GraphLane& l = g.lanes[lane];
    // Last point whose distance is <= `distance`, kept within [begin, end - 2].
    uint32_t lo = l.points_begin, hi = l.points_end - 1;
    while (hi - lo > 1) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (g.points[mid].distance <= distance) lo = mid;
        else hi = mid;
    }
    return lo;
}

void lane_sample(const Graph& g, uint32_t lane, float distance, ages_vec3* position, ages_vec3* tangent, ages_vec3* up)
{
    const uint32_t i = lane_segment(g, lane, distance);
    const GraphPoint& a = g.points[i];
    const GraphPoint& b = g.points[i + 1];
    const float length = b.distance - a.distance;
    float t = length > 1e-6f ? (distance - a.distance) / length : 0.0f;
    t = !(t > 0.0f) ? 0.0f : (t > 1.0f ? 1.0f : t);
    if (position) *position = dm::lerp(a.position, b.position, t);
    if (tangent) *tangent = dm::normalize(dm::lerp(a.tangent, b.tangent, t), a.tangent);
    if (up) *up = dm::normalize(dm::lerp(a.up, b.up, t), a.up);
}

void lane_nearest(const Graph& g, uint32_t lane, const ages_vec3& p, float* out_distance, float* out_distance_sq)
{
    const GraphLane& l = g.lanes[lane];
    float best_sq = 3.4e38f, best = 0.0f;
    for (uint32_t i = l.points_begin; i + 1 < l.points_end; ++i) {
        const GraphPoint& a = g.points[i];
        const GraphPoint& b = g.points[i + 1];
        const ages_vec3 ab = dm::sub(b.position, a.position);
        const float len_sq = dm::length_sq(ab);
        float t = len_sq > 0.0f ? dm::dot(dm::sub(p, a.position), ab) / len_sq : 0.0f;
        t = !(t > 0.0f) ? 0.0f : (t > 1.0f ? 1.0f : t);
        const float d = dm::distance_sq(p, dm::add(a.position, dm::scale(ab, t)));
        if (d < best_sq) {
            best_sq = d;
            best = a.distance + (b.distance - a.distance) * t;
        }
    }
    if (out_distance) *out_distance = best;
    if (out_distance_sq) *out_distance_sq = best_sq;
}

bool graph_nearest(const Graph& g, const ages_vec3& p, float radius, const ages_crowd_tag_filter* filter,
                   ages_crowd_lane_location* out)
{
    float best_sq = radius * radius;
    float best_distance = 0.0f;
    uint32_t best_lane = AGES_CROWD_NO_LANE;
    for (uint32_t z = 0; z < g.zones.size(); ++z) {
        const GraphZone& zone = g.zones[z];
        // Distance from p to the zone box.
        const float dx = max_f(0.0f, max_f(zone.bounds_min.x - p.x, p.x - zone.bounds_max.x));
        const float dy = max_f(0.0f, max_f(zone.bounds_min.y - p.y, p.y - zone.bounds_max.y));
        const float dz = max_f(0.0f, max_f(zone.bounds_min.z - p.z, p.z - zone.bounds_max.z));
        if (dx * dx + dy * dy + dz * dz > best_sq) continue;
        for (uint32_t lane = zone.lanes_begin; lane < zone.lanes_end; ++lane) {
            if (filter && !tags_pass(*filter, g.lanes[lane].tags)) continue;
            float distance, distance_sq;
            lane_nearest(g, lane, p, &distance, &distance_sq);
            // Lanes are visited in ascending index order, so < keeps the lower one.
            if (distance_sq < best_sq || (best_lane == AGES_CROWD_NO_LANE && distance_sq <= best_sq)) {
                best_sq = distance_sq;
                best_distance = distance;
                best_lane = lane;
            }
        }
    }
    *out = {};
    out->lane = best_lane;
    if (best_lane == AGES_CROWD_NO_LANE) return false;
    out->distance = best_distance;
    out->distance_sq = best_sq;
    lane_sample(g, best_lane, best_distance, &out->position, &out->direction, &out->up);
    return true;
}

}  // namespace crowd
}  // namespace ages
