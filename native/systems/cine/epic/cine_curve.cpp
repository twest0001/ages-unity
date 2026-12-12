// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Channels/MovieSceneCurveChannelImpl.cpp (CycleTime,
//   CacheExtrapolation, GetInterpolationForTime, GetInterpolationForKey), MovieSceneInterpolation.cpp
//   (FCubicBezierInterpolation, FWeightedCubicInterpolation), MovieScene/Public/Channels/MovieSceneChannel.h (FCycleParams),
//   Engine/Source/Runtime/Engine/Public/Curves/CurveEvaluation.h and Private/Curves/CurveEvaluation.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: evaluates directly instead of building a cached interpolation,
// frame time is one double, and AGES_CINE_EXTRAP_NONE really yields no value
// (the original falls through to the cycled lookup).

#include "ages/epic/ages_cine_epic.h"

#include <math.h>

#include "cine_curve_math.hpp"

namespace cine_epic {

CycleParams cycle_time(int32_t min_tick, int32_t max_tick, double time)
{
    CycleParams params = {time, 0.0, 0, 0, false};
    const int64_t duration = int64_t(max_tick) - int64_t(min_tick);
    if (duration > INT32_MAX) return params;
    params.duration = static_cast<int32_t>(duration);
    if (duration == 0) {
        params.time = max_tick;
        return params;
    }
    const int64_t frame = static_cast<int64_t>(floor(time));
    if (time < min_tick) {
        const int64_t cycles = (int64_t(max_tick) - frame) / duration;
        params.cycle_count = static_cast<int32_t>(-cycles);
        params.time = time + static_cast<double>(duration * cycles);
    } else if (time > max_tick) {
        const int64_t cycles = (frame - int64_t(min_tick)) / duration;
        params.cycle_count = static_cast<int32_t>(cycles);
        params.time = time - static_cast<double>(duration * cycles);
    }
    return params;
}

/* Odd cycles run backwards. */
void oscillate(CycleParams& params, int32_t min_tick, int32_t max_tick)
{
    const int32_t count = params.cycle_count < 0 ? -params.cycle_count : params.cycle_count;
    if (count % 2 == 1) {
        params.mirror = true;
        params.time = double(min_tick) + double(max_tick) - params.time;
    }
}

/* Index of the last key at or before `time`, or -1. */
int64_t key_before(const ages_cine_key* keys, uint32_t count, double time)
{
    uint32_t lo = 0, hi = count;
    const double frame = floor(time);
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (frame < keys[mid].tick) hi = mid;
        else lo = mid + 1;
    }
    return int64_t(lo) - 1;
}

} // namespace cine_epic

namespace {

using cine_epic::CycleParams;

constexpr bool kAvoidOverlappingWeightedTangents = true;

double lerp(double a, double b, float alpha) { return a + double(alpha) * (b - a); }

double bezier_interp(double p0, double p1, double p2, double p3, float alpha)
{
    const double p01 = lerp(p0, p1, alpha);
    const double p12 = lerp(p1, p2, alpha);
    const double p23 = lerp(p2, p3, alpha);
    return lerp(lerp(p01, p12, alpha), lerp(p12, p23, alpha), alpha);
}

void bezier_to_power(double a1, double b1, double c1, double d1, double* a2, double* b2, double* c2, double* d2)
{
    const double a = b1 - a1;
    const double b = c1 - b1;
    const double c = d1 - c1;
    const double d = b - a;
    *a2 = c - b - d;
    *b2 = 3.0 * d;
    *c2 = 3.0 * a;
    *d2 = a1;
}

bool nearly_zero(double x) { return fabs(x) <= 1e-8; }

double cube_root(double x) { return x > 0.0 ? pow(x, 1.0 / 3.0) : (x < 0.0 ? -pow(-x, 1.0 / 3.0) : 0.0); }

/* coeff[0] + coeff[1] x + coeff[2] x^2 + coeff[3] x^3 = 0. Returns the number of real roots. */
int solve_cubic(const double coeff[4], double solution[3])
{
    const double pi = 3.14159265358979323846;
    int count = 0;

    // Normal form: x^3 + Ax^2 + Bx + C = 0
    const double denominator = coeff[3] != 0.0 ? coeff[3] : 1e-8 * 1e-8;
    const double a = coeff[2] / denominator;
    const double b = coeff[1] / denominator;
    const double c = coeff[0] / denominator;

    // Substitute x = y - A/3 to eliminate the quadratic term: x^3 + px + q = 0
    const double sq_a = a * a;
    const double p = 1.0 / 3 * (-1.0 / 3 * sq_a + b);
    const double q = 1.0 / 2 * (2.0 / 27 * a * sq_a - 1.0 / 3 * a * b + c);

    // Cardano's formula
    const double cube_p = p * p * p;
    const double d = q * q + cube_p;
    if (nearly_zero(d)) {
        if (nearly_zero(q)) { // one triple solution
            solution[0] = 0;
            count = 1;
        } else { // one single and one double solution
            const double u = cube_root(-q);
            solution[0] = 2 * u;
            solution[1] = -u;
            count = 2;
        }
    } else if (d < 0) { // three real solutions
        const double phi = 1.0 / 3 * acos(-q / sqrt(-cube_p));
        const double t = 2 * sqrt(-p);
        solution[0] = t * cos(phi);
        solution[1] = -t * cos(phi + pi / 3);
        solution[2] = -t * cos(phi - pi / 3);
        count = 3;
    } else { // one real solution
        const double sqrt_d = sqrt(d);
        const double u = cube_root(sqrt_d - q);
        const double v = -cube_root(sqrt_d + q);
        solution[0] = u + v;
        count = 1;
    }

    const double sub = 1.0 / 3 * a;
    for (int i = 0; i < count; ++i) solution[i] -= sub;
    return count;
}

struct ControlPoint {
    double value;
    double tangent; /* value per tick */
    double weight;  /* seconds, value space */
    bool weighted;
};

/* Segment [time1, time2] in ticks with weighted tangents, at `time`. */
double weighted_cubic(ages_cine_rate tick_rate, double time1_ticks, double time2_ticks, const ControlPoint& start,
                      const ControlPoint& end, double time)
{
    const float time_interval = static_cast<float>(double(tick_rate.den) / double(tick_rate.num));
    const float to_seconds = 1.0f / time_interval;

    const double time1 = time1_ticks * tick_rate.den / tick_rate.num;
    const double time2 = time2_ticks * tick_rate.den / tick_rate.num;
    const double dx = time2 - time1;

    const double start_angle = atan(start.tangent * to_seconds);
    double start_weight = start.weight;
    if (!start.weighted) {
        const double dy = start.tangent / time_interval * dx;
        start_weight = sqrt(dx * dx + dy * dy) * (1.0 / 3.0);
    }
    double start_x = cos(start_angle) * start_weight + time1;
    double start_y = sin(start_angle) * start_weight + start.value;

    const double end_angle = atan(end.tangent * to_seconds);
    double end_weight = end.weight;
    if (!end.weighted) {
        const double dy = end.tangent / time_interval * dx;
        end_weight = sqrt(dx * dx + dy * dy) * (1.0 / 3.0);
    }
    double end_x = -cos(end_angle) * end_weight + time2;
    double end_y = -sin(end_angle) * end_weight + end.value;

    if (kAvoidOverlappingWeightedTangents && end_x < start_x) {
        // Shrink both handles in proportion to their length along time.
        const double overlap = start_x - end_x;
        double first = start_x - time1;
        double second = time2 - end_x;
        const double total = first + second;
        const double move_first = overlap * (first / total);
        const double move_second = overlap * (second / total);

        start_x -= move_first;
        first = start_x - time1;
        start_y = first * tan(start_angle) + start.value;

        end_x += move_second;
        second = time2 - end_x;
        end_y = second * -tan(end_angle) + end.value;
    }

    const double interp = (time - time1_ticks) / (time2_ticks - time1_ticks);
    double coeff[4];
    bezier_to_power(0.0, (start_x - time1) / dx, (end_x - time1) / dx, 1.0, &coeff[3], &coeff[2], &coeff[1],
                    &coeff[0]);
    coeff[0] -= interp;

    double results[3] = {0.0, 0.0, 0.0};
    const int count = solve_cubic(coeff, results);
    double new_interp = interp;
    if (count == 1) {
        new_interp = results[0];
    } else {
        new_interp = -1.7976931348623157e308; // out of range
        for (int i = 0; i < count; ++i) {
            const double r = results[i];
            if ((r > 0.0 || nearly_zero(r)) && (r < 1.0 || fabs(r - 1.0) <= 1e-8)) {
                if (new_interp < 0.0 || r > new_interp) new_interp = r;
            }
        }
        if (new_interp == -1.7976931348623157e308) new_interp = 0.0;
    }
    return bezier_interp(start.value, start_y, end_y, end.value, static_cast<float>(new_interp));
}

uint32_t interp_of(const ages_cine_key& key) { return key.flags & AGES_CINE_KEY_INTERP_MASK; }

/* The segment between keys[i1] and keys[i1 + 1], moved by the cycle, at the original time. */
double segment_eval(const ages_cine_key* keys, uint32_t count, uint32_t i1, ages_cine_rate tick_rate,
                    const CycleParams& params, double time)
{
    const ages_cine_key& key1 = keys[i1];
    const ages_cine_key& key2 = keys[i1 + 1];
    const double dx = double(key2.tick) - double(key1.tick);
    const double cycle_offset = double(params.cycle_count) * double(params.duration);
    const int32_t min_tick = keys[0].tick, max_tick = keys[count - 1].tick;

    ControlPoint p1 = {params.value_offset + key1.value, key1.leave_tangent, key1.leave_weight,
                       (key1.flags & AGES_CINE_KEY_WEIGHTED_LEAVE) != 0};
    ControlPoint p2 = {params.value_offset + key2.value, key2.arrive_tangent, key2.arrive_weight,
                       (key2.flags & AGES_CINE_KEY_WEIGHTED_ARRIVE) != 0};

    double time1, time2;
    if (params.mirror) { // oscillation: swap and mirror the control points
        const ControlPoint t = p1;
        p1 = p2;
        p2 = t;
        p1.tangent = -p1.tangent;
        p2.tangent = -p2.tangent;
        time1 = double(min_tick) + (double(max_tick) - double(key2.tick)) + cycle_offset;
        time2 = double(min_tick) + (double(max_tick) - double(key1.tick)) + cycle_offset;
    } else {
        time1 = double(key1.tick) + cycle_offset;
        time2 = double(key2.tick) + cycle_offset;
    }

    // The unmirrored keys decide the interpolation mode.
    uint32_t mode = interp_of(key1);
    if (mode == AGES_CINE_INTERP_LINEAR && interp_of(key2) == AGES_CINE_INTERP_CUBIC)
        mode = AGES_CINE_INTERP_CUBIC;

    if (mode == AGES_CINE_INTERP_CUBIC) {
        if (p1.value == p2.value && p1.tangent == 0 && p2.tangent == 0 && p1.weight == 0 && p2.weight == 0)
            return p1.value;
        if (p1.weighted || p2.weighted) return weighted_cubic(tick_rate, time1, time2, p1, p2, time);
        const float alpha = static_cast<float>((time - time1) / dx);
        return bezier_interp(p1.value, p1.value + p1.tangent * dx * (1.0 / 3.0),
                             p2.value - p2.tangent * dx * (1.0 / 3.0), p2.value, alpha);
    }
    if (mode == AGES_CINE_INTERP_LINEAR) {
        const double dy = p2.value - p1.value;
        return dy == 0.0 ? p1.value : dy / dx * (time - time1) + p1.value;
    }
    return p1.value;
}

/* Linear extrapolation from the first (pre) or last (post) key. */
double linear_extrapolate(const ages_cine_key* keys, uint32_t count, bool pre, double time)
{
    const ages_cine_key& end = pre ? keys[0] : keys[count - 1];
    double slope = 0.0;
    if (interp_of(end) == AGES_CINE_INTERP_CUBIC) {
        slope = pre ? end.arrive_tangent : end.leave_tangent;
    } else if (interp_of(end) == AGES_CINE_INTERP_LINEAR) {
        const ages_cine_key& a = pre ? keys[0] : keys[count - 2];
        const ages_cine_key& b = pre ? keys[1] : keys[count - 1];
        const double dx = double(b.tick) - double(a.tick);
        slope = dx == 0.0 ? 0.0 : (b.value - a.value) / dx;
    }
    return slope * (time - end.tick) + end.value;
}

} // namespace

extern "C" int32_t ages_cine_epic_curve_eval(const ages_cine_channel_desc* channel, const ages_cine_key* all_keys,
                                             ages_cine_rate tick_rate, double time, double* out_value)
{
    const uint32_t count = channel->key_count;
    if (count == 0) {
        if (!(channel->flags & AGES_CINE_CHANNEL_HAS_DEFAULT)) return 0;
        *out_value = channel->default_value;
        return 1;
    }
    const ages_cine_key* keys = all_keys + channel->first_key;
    if (count == 1) { // a single key is the value everywhere
        *out_value = keys[0].value;
        return 1;
    }

    const int32_t min_tick = keys[0].tick, max_tick = keys[count - 1].tick;
    const bool pre = time < min_tick;
    const bool post = time > max_tick;
    const int32_t extrap = pre ? channel->pre_extrap : (post ? channel->post_extrap : AGES_CINE_EXTRAP_CONSTANT);
    if (pre || post) {
        if (extrap == AGES_CINE_EXTRAP_NONE) return 0;
        if (extrap == AGES_CINE_EXTRAP_CONSTANT) {
            *out_value = pre ? keys[0].value : keys[count - 1].value;
            return 1;
        }
        if (extrap == AGES_CINE_EXTRAP_LINEAR) {
            *out_value = linear_extrapolate(keys, count, pre, time);
            return 1;
        }
    }

    CycleParams params = cine_epic::cycle_time(min_tick, max_tick, time);
    if (pre || post) {
        if (extrap == AGES_CINE_EXTRAP_CYCLE_OFFSET)
            params.value_offset = (keys[count - 1].value - keys[0].value) * params.cycle_count;
        else if (extrap == AGES_CINE_EXTRAP_OSCILLATE)
            cine_epic::oscillate(params, min_tick, max_tick);
    }

    const int64_t index = cine_epic::key_before(keys, count, params.time);
    if (index < 0) {
        *out_value = params.value_offset + keys[0].value;
        return 1;
    }
    if (index >= int64_t(count) - 1) {
        *out_value = params.value_offset + keys[count - 1].value;
        return 1;
    }
    *out_value = segment_eval(keys, count, static_cast<uint32_t>(index), tick_rate, params, time);
    return 1;
}
