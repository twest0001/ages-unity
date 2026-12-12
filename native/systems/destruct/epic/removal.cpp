// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/GeometryCollectionEngine/Private/GeometryCollection/GeometryCollectionEngineRemoval.cpp, GeometryCollectionObject.cpp (default values)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences from 5.9: a removed cluster shrinks as one piece (5.9 crumbles a
// sleeping cluster into its children, which then time out on their own); "slow"
// uses the body's velocity (5.9 differences positions).

#include "ages/epic/ages_destruct_epic.h"

namespace ages::destruct::epic {

namespace {

// Our own 64-bit mix (splitmix64), so each node picks the same time on every run.
float unit_random(uint64_t seed)
{
    uint64_t z = seed + 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return float(uint32_t(z >> 40)) * (1.0f / 16777216.0f);
}

float pick(const float range[2], uint64_t seed)
{
    const float lo = range[0] > 0.0f ? range[0] : 0.0f;
    const float hi = range[1] > lo ? range[1] : lo;
    return lo + (hi - lo) * unit_random(seed);
}

float decay(float timer, float wait, float duration)
{
    if (timer < wait) return 0.0f;
    if (duration <= 1e-8f) return 1.0f;
    const float d = (timer - wait) / duration;
    return d < 1.0f ? d : 1.0f;
}

} // namespace

float advance_removal(const ages_destruct_cook_desc& settings, uint64_t node_seed, bool asleep, float dt, RemovalState& state)
{
    const float duration = pick(settings.removal_duration, node_seed ^ 0x1ull);
    float amount = 0.0f;
    if (settings.removal_flags & AGES_DESTRUCT_REMOVE_ON_BREAK) {
        state.broken_time += dt;
        amount = decay(state.broken_time, pick(settings.break_time, node_seed ^ 0x2ull), duration);
    }
    if (settings.removal_flags & AGES_DESTRUCT_REMOVE_ON_SLEEP) {
        // As 5.9: the sleep timer accumulates, is not reset by waking, and keeps
        // running once the piece has started to shrink.
        if (asleep || state.removing_time >= 0.0f) state.asleep_time += dt;
        if (state.asleep_time > 0.0f) {
            const float sleep = decay(state.asleep_time, pick(settings.sleep_time, node_seed ^ 0x3ull), duration);
            if (sleep > amount) amount = sleep;
        }
    }
    if (amount > 0.0f) state.removing_time = state.removing_time < 0.0f ? 0.0f : state.removing_time + dt;
    return 1.0f - amount;
}

void default_cook(float meters_per_unit, ages_destruct_cook_desc* out)
{
    // 5.9 values are for centimetres: strain is kg*cm/s, lengths are cm.
    const float cm = 0.01f / (meters_per_unit > 0.0f ? meters_per_unit : 1.0f); // one UE unit in host units
    *out = ages_destruct_cook_desc{};
    out->size = sizeof(ages_destruct_cook_desc);
    out->version = AGES_DESTRUCT_COOK_DESC_VERSION;
    out->damage_model = AGES_DESTRUCT_DAMAGE_THRESHOLD;
    out->flags = AGES_DESTRUCT_COOK_PROPAGATION;
    out->density = 2500.0f;
    out->threshold_count = 3;
    out->thresholds[0] = 500000.0f * cm;
    out->thresholds[1] = 50000.0f * cm;
    out->thresholds[2] = 5000.0f * cm;
    out->break_factor = 1.0f;
    out->shock_factor = 0.0f;
    out->connection_type = AGES_DESTRUCT_CONNECT_DELAUNAY_MST;
    out->max_hull_points = 64;
    out->removal_flags = 0;
    out->slow_speed = 1.0f * cm;
    out->sleep_time[0] = 5.0f;
    out->sleep_time[1] = 10.0f;
    out->removal_duration[0] = 2.5f;
    out->removal_duration[1] = 5.0f;
    // tensile_strength has no 5.9 equivalent here (it comes from the physical
    // material); 0 means a STRENGTH asset must set it.
}

} // namespace ages::destruct::epic
