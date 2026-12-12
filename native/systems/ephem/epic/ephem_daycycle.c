// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DaySequence/Source/DaySequence/Private/DaySequenceActor.cpp,
//           .../Private/DaySequenceStaticTime.cpp, .../Private/DaySequenceModifierComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Day clock and blend rules, without the original's Sequencer player. Changed:
// the clock is advanced from the host's delta time; ramps use accumulated time
// instead of world time; a modifier at weight 0 does not vote on the static
// time (the original counts it in its priority group's average, so a far-off
// volume halves a near one of the same priority).

#include <math.h>

#include "ages/epic/ages_ephem_epic.h"

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

double ages_ephem_epic_wrap_time(double hours, double day_length_hours)
{
    return ages_ephem_epic_mod_positive(hours, day_length_hours);
}

double ages_ephem_epic_clock_advance(double time_hours, double day_length_hours, double time_per_cycle_s, double dt_s,
                                     int32_t* out_days)
{
    // One cycle of `time_per_cycle_s` real seconds covers a whole day; at least one second.
    const double cycle = time_per_cycle_s < 1.0 ? 1.0 : time_per_cycle_s;
    const double next = time_hours + dt_s * (day_length_hours / cycle);
    double days = floor(next / day_length_hours);
    if (days < 0.0) {
        days = 0.0;
    }
    if (days > 1000000.0) {
        days = 1000000.0;
    }
    *out_days = (int32_t)days;
    return ages_ephem_epic_wrap_time(next, day_length_hours);
}

float ages_ephem_epic_volume_weight(float signed_distance, float blend_distance)
{
    if (!(signed_distance < 0.0f)) {
        return 0.0f;
    }
    if (!(blend_distance > 0.0f)) {
        return 1.0f;
    }
    return clampf(-signed_distance / blend_distance, 0.0f, 1.0f);
}

float ages_ephem_epic_ramp_step(ephem_epic_ramp* ramp, float wanted, float blend_time_s, float dt_s, int32_t timed_mode)
{
    if (!(blend_time_s > 0.0f)) {
        ramp->start_weight = ramp->target_weight = ramp->weight = wanted;
        ramp->elapsed_s = 0.0f;
        return wanted;
    }
    float range;
    if (timed_mode) {
        // A constant rate towards 0 or 1 from wherever the weight is now.
        ramp->target_weight = wanted > 0.0f ? 1.0f : 0.0f;
        ramp->start_weight = ramp->weight;
        range = wanted > 0.0f ? 1.0f : -1.0f;
        ramp->elapsed_s = dt_s;
    } else {
        if (fabsf(wanted - ramp->target_weight) > 0.0f) {
            ramp->target_weight = wanted;
            ramp->start_weight = ramp->weight;
            ramp->elapsed_s = 0.0f;
        }
        ramp->elapsed_s += dt_s;
        range = ramp->target_weight - ramp->start_weight;
    }
    const float ratio = clampf(ramp->elapsed_s / blend_time_s, 0.0f, 1.0f);
    const float lo = range >= 0.0f ? ramp->start_weight : ramp->target_weight;
    const float hi = range >= 0.0f ? ramp->target_weight : ramp->start_weight;
    ramp->weight = clampf(ramp->start_weight + range * ratio, lo, hi);
    return ramp->weight;
}

static void reset_blend(ephem_epic_time_blend* state)
{
    state->last_delta = 0.0f;
    state->last_direction = 0;
    state->offset = 0;
}

static int32_t wrap_offset(int32_t value) // into [-1, 1]
{
    while (value > 1) value -= 3;
    while (value < -1) value += 3;
    return value;
}

float ages_ephem_epic_static_time(const ephem_epic_time_vote* votes, uint32_t count, float initial_time_hours,
                                  float day_length_hours, ephem_epic_time_blend* state)
{
    float accumulated_weight = 0.0f;
    float accumulated_time = 0.0f;

    // Priority groups, highest first; each takes what the ones above left over.
    for (uint32_t start = 0; start < count;) {
        const int32_t priority = votes[start].priority;
        float weight = 0.0f, time = 0.0f;
        int32_t active = 0;
        uint32_t end = start;
        for (; end < count && votes[end].priority == priority; ++end) {
            if (votes[end].weight > 0.0f) {
                ++active;
                weight += votes[end].weight;
                time += votes[end].time_hours;
            }
        }
        if (active > 0) {
            weight /= (float)active;
            time /= (float)active;
            const float effective = (1.0f - accumulated_weight) * weight;
            accumulated_weight += effective;
            accumulated_time += effective * time;
        }
        start = end;
    }

    // Blend along the shortest way round the clock, remembering windings so a
    // running clock does not pop inside a partial blend.
    const float half = 0.5f * day_length_hours;
    const float target = accumulated_weight > 0.0f ? accumulated_time / accumulated_weight : initial_time_hours;
    float delta = initial_time_hours - target;
    if (delta > half) {
        delta -= day_length_hours;
    } else if (delta < -half) {
        delta += day_length_hours;
    }
    const int32_t direction = delta >= 0.0f ? 1 : -1;

    if (state->last_direction != 0 && state->last_direction != direction) {
        const float change = delta - state->last_delta;
        if (fabsf(change) > half) { // crossed target +- half a day
            state->offset = wrap_offset(state->offset + (change < 0.0f ? 1 : -1));
        } else if (state->offset != 0) { // crossed the target
            state->offset = wrap_offset(state->offset + (change > 0.0f ? 1 : -1));
        }
    }

    float result = accumulated_time;
    if (accumulated_weight < 1.0f) {
        const float from = target + delta + state->offset * day_length_hours;
        result = (float)ages_ephem_epic_mod_positive(from + (target - from) * accumulated_weight, day_length_hours);
        if (result >= day_length_hours) {
            result -= day_length_hours;
        }
    } else {
        result = target;
        reset_blend(state);
    }
    state->last_delta = delta;
    state->last_direction = direction;
    return result;
}
