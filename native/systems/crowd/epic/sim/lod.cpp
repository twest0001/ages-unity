// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/MassGameplay/Source/MassLOD/Public/MassLODCalculator.h
// Original: Engine/Plugins/Runtime/MassGameplay/Source/MassLOD/Public/MassLODTickRateController.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed. The visibility test and the hysteresis rule are
// kept; count caps sort agents by distance instead of using distance buckets.

#include <stdlib.h>

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

namespace {

// How far outside a viewer's frustum a point is; negative or zero inside.
float distance_to_frustum(const Frame& f, const ages_crowd_viewer& v, const ages_vec3& p)
{
    const ages_vec3 forward = dm::normalize(v.forward, f.forward);
    const ages_vec3 up = dm::normalize(v.up, f.up);
    ages_vec3 right = dm::normalize(dm::cross(up, forward), f.right);
    if (f.handedness != AGES_HANDED_LEFT) right = dm::scale(right, -1.0f);
    const ages_vec3 rel = dm::sub(p, v.position);
    const float x = dm::dot(rel, right), y = dm::dot(rel, up), z = dm::dot(rel, forward);
    const float sx = dm::sin(v.half_fov_x), cx = dm::cos(v.half_fov_x);
    const float sy = dm::sin(v.half_fov_y), cy = dm::cos(v.half_fov_y);
    float d = maxf(__builtin_fabsf(x) * cx - z * sx, __builtin_fabsf(y) * cy - z * sy);
    if (v.far_distance > 0.0f) d = maxf(d, z - v.far_distance);
    return d;
}

uint32_t lod_from_distance(const ages_crowd_lod_params& p, const float* table, uint32_t previous, float distance_sq)
{
    uint32_t lod = AGES_CROWD_LOD_COUNT - 1;
    for (; lod > 0; --lod) {
        if (distance_sq >= table[lod] * table[lod]) {
            // Going one level up in detail needs to be clearly inside the band.
            if (previous < AGES_CROWD_LOD_COUNT && int(previous) - int(lod) == 1) {
                const float keep = table[lod] + (table[lod + 1] - table[lod]) * (1.0f - p.hysteresis_ratio);
                if (distance_sq >= keep * keep) lod = previous;
            }
            break;
        }
    }
    return lod;
}

int by_distance(const void* a, const void* b)
{
    const LodKey& x = *static_cast<const LodKey*>(a);
    const LodKey& y = *static_cast<const LodKey*>(b);
    if (x.distance_sq != y.distance_sq) return x.distance_sq < y.distance_sq ? -1 : 1;
    return x.slot < y.slot ? -1 : 1;
}

}  // namespace

void sim_lod_range(World& w, uint32_t begin, uint32_t end)
{
    const ages_crowd_lod_params& p = w.lod;
    for (uint32_t i = begin; i < end; ++i) {
        AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0) continue;
        row.prev_lod = row.lod;
        if (w.viewers.size() == 0) {
            row.lod = AGES_CROWD_LOD_HIGH;
            row.visibility = AGES_CROWD_VIS_UNKNOWN;
            row.viewer_distance_sq = 0.0f;
            row.significance = 0.0f;
            continue;
        }
        float distance_sq = 3.4e38f, outside = 3.4e38f;
        for (uint32_t v = 0; v < w.viewers.size(); ++v) {
            distance_sq = minf(distance_sq, dm::distance_sq(row.position, w.viewers[v].position));
            outside = minf(outside, distance_to_frustum(w.frame, w.viewers[v], row.position));
        }
        const bool was_visible = row.visibility == AGES_CROWD_VIS_VISIBLE;
        const bool visible = outside < p.frustum_distance + (was_visible ? p.frustum_hysteresis : 0.0f);
        const float* table = visible ? p.visible_distance : p.distance;
        row.lod = lod_from_distance(p, table, row.prev_lod, distance_sq);
        const float limit = p.visible_distance[AGES_CROWD_LOD_OFF];
        const bool in_range = visible ? row.lod != AGES_CROWD_LOD_OFF : distance_sq < limit * limit;
        row.visibility = !in_range ? AGES_CROWD_VIS_DISTANCE_CULLED
                                   : (visible ? AGES_CROWD_VIS_VISIBLE : AGES_CROWD_VIS_FRUSTUM_CULLED);
        row.viewer_distance_sq = distance_sq;
        row.significance = float(row.lod);
    }
}

void sim_lod_commit(World& w)
{
    const ages_crowd_lod_params& p = w.lod;
    SimWorld& s = *w.sim;
    s.order.clear();
    for (uint32_t i = 0; i < w.slot_count; ++i) {
        const AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0) s.order.push({ row.viewer_distance_sq, i });
    }

    if (w.viewers.size() != 0 && (p.max_count[0] | p.max_count[1] | p.max_count[2]) != 0) {
        qsort(s.order.data(), s.order.size(), sizeof(LodKey), by_distance);
        uint32_t used[AGES_CROWD_LOD_COUNT] = {};
        for (uint32_t k = 0; k < s.order.size(); ++k) {
            AgentRow& row = w.rows[s.order[k].slot];
            uint32_t lod = row.lod;
            while (lod < AGES_CROWD_LOD_OFF && p.max_count[lod] != 0 && used[lod] >= p.max_count[lod]) ++lod;
            row.lod = lod;
            ++used[lod];
        }
    }

    for (uint32_t k = 0; k < s.order.size(); ++k) {
        AgentRow& row = w.rows[s.order[k].slot];
        row.prev_representation = row.representation;
        row.representation = type_of(w, row).lod_representation[row.lod];
        // Agents further out update less often and catch up with the sum.
        row.tick_accumulator += w.dt;
        if (w.dt > 0.0f && row.tick_accumulator >= p.tick_interval[row.lod] - 1e-6f) {
            row.tick_dt = row.tick_accumulator;
            row.tick_accumulator = 0.0f;
        } else {
            row.tick_dt = 0.0f;
        }
    }
}

}  // namespace crowd
}  // namespace ages
