// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Channels/MovieSceneCurveChannelImpl.cpp (ClampTangent,
//   CalcSmartTangent, TryGetDegenerateNeighborTangent, AutoSetTangentsForIndex, AutoSetTangents)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: only the shipped default is kept (auto tangent interpolation mode 2,
// flatten without overshoot; tension 0), over a plain key array.

#include "ages/epic/ages_cine_epic.h"

#include <math.h>

namespace {

constexpr double kKindaSmallNumber = 1e-4;
constexpr float kTension = 0.0f;

uint32_t interp_of(const ages_cine_key& key) { return key.flags & AGES_CINE_KEY_INTERP_MASK; }
uint32_t tangent_of(const ages_cine_key& key) { return key.flags & AGES_CINE_KEY_TANGENT_MASK; }

bool is_auto_cubic(const ages_cine_key& key)
{
    return interp_of(key) == AGES_CINE_INTERP_CUBIC &&
           (tangent_of(key) == AGES_CINE_TANGENT_AUTO || tangent_of(key) == AGES_CINE_TANGENT_SMART_AUTO);
}

void clear_weights(ages_cine_key& key) { key.flags &= ~(AGES_CINE_KEY_WEIGHTED_ARRIVE | AGES_CINE_KEY_WEIGHTED_LEAVE); }

double ticks_between(const ages_cine_key& a, const ages_cine_key& b)
{
    return fmax(kKindaSmallNumber, double(b.tick) - double(a.tick));
}

int sign_no_zero(double v) { return 0.0 < v ? -1 : 1; }

double clamp_tangent(double tangent, double previous_slope, double next_slope)
{
    if (sign_no_zero(previous_slope) != sign_no_zero(next_slope) ||
        sign_no_zero(tangent) != sign_no_zero(next_slope))
        return 0.0;
    if (next_slope >= 0) return fmin(fmin(tangent, next_slope), previous_slope);
    return fmax(fmax(tangent, next_slope), previous_slope);
}

float smart_tangent(const ages_cine_key* keys, uint32_t index)
{
    const ages_cine_key& key = keys[index];
    const ages_cine_key& prev = keys[index - 1];
    const ages_cine_key& next = keys[index + 1];
    const double one_third = 1.0 / 3.0;
    const double two_third = 2.0 / 3.0;
    const double to_prev = ticks_between(prev, key);
    const double prev_y = prev.value + prev.leave_tangent * (one_third * to_prev);
    const double to_next = ticks_between(key, next);
    const double next_y = next.value - next.arrive_tangent * (one_third * to_next);
    float tangent = static_cast<float>(((key.value - prev_y) + (next_y - key.value)) /
                                       (two_third * to_prev + two_third * to_next));
    if (fabs(key.value - next.value) <= 1e-8 && is_auto_cubic(next)) return 0.0f;
    const double previous_slope = (key.value - prev_y) / (two_third * to_prev);
    const double next_slope = (next_y - key.value) / (two_third * to_next);
    return static_cast<float>(clamp_tangent(tangent, previous_slope, next_slope));
}

/* A neighbour within two ticks has no meaningful slope; use the other side's. */
bool degenerate_neighbor_tangent(const ages_cine_key* keys, uint32_t index, float* out)
{
    const bool ignore_prev = keys[index].tick - int64_t(keys[index - 1].tick) <= 2;
    const bool ignore_next = keys[index + 1].tick - int64_t(keys[index].tick) <= 2;
    if (ignore_prev && ignore_next) {
        *out = 0.0f;
        return true;
    }
    if (ignore_prev) {
        *out = static_cast<float>((1.0f - kTension) * (keys[index + 1].value - keys[index].value) /
                                  ticks_between(keys[index], keys[index + 1]));
        return true;
    }
    if (ignore_next) {
        *out = static_cast<float>((1.0f - kTension) * (keys[index].value - keys[index - 1].value) /
                                  ticks_between(keys[index - 1], keys[index]));
        return true;
    }
    return false;
}

void set_tangents_for_index(ages_cine_key* keys, uint32_t count, uint32_t index)
{
    if (index == 0) {
        ages_cine_key& first = keys[0];
        if (interp_of(first) == AGES_CINE_INTERP_LINEAR) {
            clear_weights(first);
            first.leave_tangent = (keys[1].value - first.value) / ticks_between(first, keys[1]);
        } else if (is_auto_cubic(first)) {
            first.leave_tangent = first.arrive_tangent = 0.0;
            clear_weights(first);
        }
        return;
    }
    if (index == count - 1) {
        ages_cine_key& last = keys[index];
        if (interp_of(last) == AGES_CINE_INTERP_LINEAR) {
            clear_weights(last);
            last.arrive_tangent = (last.value - keys[index - 1].value) / ticks_between(keys[index - 1], last);
        } else if (is_auto_cubic(last)) {
            last.leave_tangent = last.arrive_tangent = 0.0;
            clear_weights(last);
        }
        return;
    }

    const ages_cine_key& prev = keys[index - 1];
    ages_cine_key& key = keys[index];
    const ages_cine_key& next = keys[index + 1];
    if (interp_of(key) == AGES_CINE_INTERP_CUBIC && tangent_of(key) == AGES_CINE_TANGENT_AUTO) {
        float tangent = 0.0f;
        if (!degenerate_neighbor_tangent(keys, index, &tangent)) {
            // Flat unless the key lies strictly between its neighbours.
            if ((key.value > prev.value && key.value < next.value) ||
                (key.value < prev.value && key.value > next.value)) {
                tangent = static_cast<float>((1.0f - kTension) * ((key.value - prev.value) + (next.value - key.value)));
                tangent = static_cast<float>(tangent / ticks_between(prev, next));
                const double two_third = 2.0 / 3.0;
                const double previous_slope = (key.value - prev.value) / (two_third * ticks_between(prev, key));
                const double next_slope = (next.value - key.value) / (two_third * ticks_between(key, next));
                tangent = static_cast<float>(clamp_tangent(tangent, previous_slope, next_slope));
            }
        }
        key.leave_tangent = key.arrive_tangent = static_cast<double>(tangent);
        clear_weights(key);
    } else if (interp_of(key) == AGES_CINE_INTERP_LINEAR) {
        clear_weights(key);
        key.arrive_tangent = (key.value - prev.value) / ticks_between(prev, key);
        key.leave_tangent = (next.value - key.value) / ticks_between(key, next);
    }
}

} // namespace

extern "C" void ages_cine_epic_auto_tangents(ages_cine_key* keys, uint32_t count, ages_cine_rate tick_rate)
{
    (void)tick_rate; /* tangents are per tick */
    if (count < 2) return;
    set_tangents_for_index(keys, count, 0);
    set_tangents_for_index(keys, count, count - 1);

    // Smart-auto tangents depend on their neighbours' tangents: step back and
    // redo the previous key while a non-zero tangent keeps changing.
    const int max_iterations = 10;
    int iterations = 0;
    for (int64_t index = 1; index < int64_t(count) - 1; ++index) {
        ages_cine_key& key = keys[index];
        if (interp_of(key) != AGES_CINE_INTERP_CUBIC || tangent_of(key) != AGES_CINE_TANGENT_SMART_AUTO) {
            set_tangents_for_index(keys, count, static_cast<uint32_t>(index));
            continue;
        }
        float tangent = 0.0f;
        if (!degenerate_neighbor_tangent(keys, static_cast<uint32_t>(index), &tangent)) {
            tangent = smart_tangent(keys, static_cast<uint32_t>(index));
            if (fabs(key.arrive_tangent) > 1e-3 && fabs(key.arrive_tangent - tangent) > 1e-3) {
                if (iterations < max_iterations && index >= 2) {
                    ++iterations;
                    key.leave_tangent = key.arrive_tangent = static_cast<double>(tangent);
                    clear_weights(key);
                    index -= 2;
                    continue;
                }
                iterations = 0;
            } else {
                iterations = 0;
            }
        }
        key.leave_tangent = key.arrive_tangent = static_cast<double>(tangent);
        clear_weights(key);
    }
}
