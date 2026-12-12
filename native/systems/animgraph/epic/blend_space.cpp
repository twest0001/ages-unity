// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/BlendSpace.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From FBlendSpaceData::GetSamples1D / GetSamples2D, the sample list clean-up of
// GetSamplesFromBlendInput, InterpolateWeightOfSampleData and
// GetAnimationLengthFromSampleData. Changed: a linear scan over the cooked
// elements instead of the neighbour walk; at most 8 active samples; weight
// smoothing at constant speed only (no ease, no per-bone weights); input
// smoothing is a critically damped spring in place of FBlendFilter's kinds.
#include <string.h>

#include "../src/media_blob.hpp"
#include "ages/animcore/math.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr float kMinWeight = 0.00001f;

struct Vec2 {
    float x, y;
};

float normalized_axis(const ages_blend_axis& axis, float value)
{
    const float range = axis.max_value - axis.min_value;
    if (!anim::finitef(value)) value = axis.min_value;
    float t = (value - axis.min_value) / range;
    if (axis.flags & AGES_BLEND_AXIS_WRAP) t -= __builtin_floorf(t);
    return anim::saturate(t);
}

Vec2 sample_point(const SpaceView& s, uint32_t i)
{
    return {normalized_axis(s.h->axis_x, s.samples[i].x),  // AGES-AXIS-OK: blend input, not a world axis
            s.h->dimensions == 2 ? normalized_axis(s.h->axis_y, s.samples[i].y) : 0.0f};  // AGES-AXIS-OK: blend input, not a world axis
}

struct Hit {
    uint32_t sample[3];
    float weight[3];
    float distance;  // squared, 0 when inside
};

// Closest point of the segment a-b to p.
void segment_hit(Vec2 p, Vec2 a, Vec2 b, uint32_t sa, uint32_t sb, Hit* best)
{
    const float dx = b.x - a.x, dy = b.y - a.y;  // AGES-AXIS-OK: blend input, not a world axis
    const float length = dx * dx + dy * dy;
    const float t = length > 0.0f ? anim::saturate(((p.x - a.x) * dx + (p.y - a.y) * dy) / length) : 0.0f;  // AGES-AXIS-OK: blend input, not a world axis
    const float ex = p.x - (a.x + dx * t), ey = p.y - (a.y + dy * t);  // AGES-AXIS-OK: blend input, not a world axis
    const float distance = ex * ex + ey * ey;
    if (distance < best->distance) *best = {{sa, sb, sb}, {1.0f - t, t, 0.0f}, distance};
}

uint32_t find_samples(const SpaceView& s, Vec2 p, ages_blend_weight* out)
{
    Hit best = {{0, 0, 0}, {1.0f, 0.0f, 0.0f}, 1e30f};  // AGES-AXIS-OK: placeholder before the first hit
    for (uint32_t e = 0; e < s.h->element_count; ++e) {
        const uint32_t* v = s.elements[e].v;
        const Vec2 a = sample_point(s, v[0]), b = sample_point(s, v[1]), c = sample_point(s, v[2]);
        if (v[1] == v[2]) {
            segment_hit(p, a, b, v[0], v[1], &best);
        } else {
            const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);  // AGES-AXIS-OK: blend input, not a world axis
            if (area != 0.0f) {
                const float wb = ((p.x - a.x) * (c.y - a.y) - (p.y - a.y) * (c.x - a.x)) / area;  // AGES-AXIS-OK: blend input, not a world axis
                const float wc = ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / area;  // AGES-AXIS-OK: blend input, not a world axis
                const float wa = 1.0f - wb - wc;
                if (wa >= -1e-5f && wb >= -1e-5f && wc >= -1e-5f) {
                    best = {{v[0], v[1], v[2]}, {wa, wb, wc}, 0.0f};
                    break;
                }
            }
            segment_hit(p, a, b, v[0], v[1], &best);
            segment_hit(p, b, c, v[1], v[2], &best);
            segment_hit(p, c, a, v[2], v[0], &best);
        }
        if (best.distance == 0.0f) break;
    }

    uint32_t n = 0;
    float total = 0.0f;
    for (uint32_t k = 0; k < 3; ++k) {
        const float w = anim::saturate(best.weight[k]);
        if (!(w > kMinWeight)) continue;
        uint32_t i = 0;
        while (i < n && out[i].sample != best.sample[k]) ++i;
        if (i == n) out[n++] = {best.sample[k], 0.0f};
        out[i].weight += w;
        total += w;
    }
    if (n == 0) {
        out[0] = {best.sample[0], 1.0f};
        return 1;
    }
    for (uint32_t i = 0; i < n; ++i) out[i].weight /= total;
    for (uint32_t i = 1; i < n; ++i)
        for (uint32_t j = i; j > 0 && out[j].weight > out[j - 1].weight; --j) {
            const ages_blend_weight t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

float smooth(float current, float target, float* velocity, float time, float dt, bool wrap, float range)
{
    if (wrap) {
        float delta = target - current;
        delta -= range * __builtin_floorf(delta / range + 0.5f);
        target = current + delta;
    }
    if (!(time > 0.0f) || !(dt > 0.0f)) {
        if (!(time > 0.0f)) {
            *velocity = 0.0f;
            return target;
        }
        return current;
    }
    const float omega = 2.0f / time;
    const float x = omega * dt;
    const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float change = current - target;
    const float temp = (*velocity + omega * change) * dt;
    *velocity = (*velocity - omega * temp) * decay;
    return target + (change + temp) * decay;
}

void smooth_weights(BlendSpaceState* state, const ages_blend_weight* target, uint32_t target_count,
                    float speed, float dt)
{
    ages_blend_weight merged[kMaxBlendSpaceActive + 3];
    uint32_t n = 0;
    const float step = speed * dt;
    for (uint32_t i = 0; i < state->count && i < kMaxBlendSpaceActive; ++i) {
        const ages_blend_weight old = state->active[i];
        float goal = 0.0f;
        for (uint32_t k = 0; k < target_count; ++k)
            if (target[k].sample == old.sample) goal = target[k].weight;
        const float w = old.weight + anim::clampf(goal - old.weight, -step, step);
        if (w > kMinWeight) merged[n++] = {old.sample, w};
    }
    for (uint32_t k = 0; k < target_count; ++k) {
        bool known = false;
        for (uint32_t i = 0; i < state->count && i < kMaxBlendSpaceActive; ++i)
            known = known || state->active[i].sample == target[k].sample;
        const float w = anim::minf(target[k].weight, step);
        if (!known && w > kMinWeight) merged[n++] = {target[k].sample, w};
    }
    while (n > kMaxBlendSpaceActive) {  // drop the lightest
        uint32_t lightest = 0;
        for (uint32_t i = 1; i < n; ++i)
            if (merged[i].weight < merged[lightest].weight) lightest = i;
        merged[lightest] = merged[--n];
    }
    float total = 0.0f;
    for (uint32_t i = 0; i < n; ++i) total += merged[i].weight;
    if (!(total > kMinWeight)) return;
    for (uint32_t i = 0; i < n; ++i) state->active[i] = {merged[i].sample, merged[i].weight / total};
    for (uint32_t i = n; i < kMaxBlendSpaceActive; ++i) state->active[i] = {0, 0.0f};
    state->count = n;
}

}  // namespace

uint32_t blend_space_weights(const anim::Registry& registry, ages_asset_id space, float x, float y,
                             ages_blend_weight* out, uint32_t capacity)
{
    const SpaceView* s = find_space(registry, space);
    if (!s) return 0;
    ages_blend_weight found[3];
    const Vec2 p = {normalized_axis(s->h->axis_x, x),
                    s->h->dimensions == 2 ? normalized_axis(s->h->axis_y, y) : 0.0f};
    const uint32_t n = find_samples(*s, p, found);
    for (uint32_t i = 0; i < n && i < capacity; ++i) out[i] = found[i];
    return n;
}

float blend_space_update(const anim::Registry& registry, ages_asset_id space, float x, float y, float dt,
                         BlendSpaceState* state)
{
    const SpaceView* s = find_space(registry, space);
    if (!s || !state) return 0.0f;
    const SpaceHeader& h = *s->h;
    if (!anim::finitef(x)) x = h.axis_x.min_value;
    if (!anim::finitef(y)) y = h.dimensions == 2 ? h.axis_y.min_value : 0.0f;
    const bool first = !state->initialized;
    if (first) {
        state->x = x; // AGES-AXIS-OK: blend-space parameter
        state->y = y; // AGES-AXIS-OK: blend-space parameter
        state->velocity_x = state->velocity_y = 0.0f;
    } else {
        state->x = smooth(state->x, x, &state->velocity_x, h.axis_x.smoothing_time, dt, // AGES-AXIS-OK: blend-space parameter
                          (h.axis_x.flags & AGES_BLEND_AXIS_WRAP) != 0, h.axis_x.max_value - h.axis_x.min_value);
        if (h.dimensions == 2)
            state->y = smooth(state->y, y, &state->velocity_y, h.axis_y.smoothing_time, dt, // AGES-AXIS-OK: blend-space parameter
                              (h.axis_y.flags & AGES_BLEND_AXIS_WRAP) != 0,
                              h.axis_y.max_value - h.axis_y.min_value);
    }

    ages_blend_weight target[3];
    const uint32_t n = blend_space_weights(registry, space, state->x, state->y, target, 3);  // AGES-AXIS-OK: blend-space parameters, not world axes
    if (first || !(h.weight_speed > 0.0f)) {
        state->count = n < 3 ? n : 3;
        memset(state->active, 0, sizeof state->active);
        for (uint32_t i = 0; i < state->count; ++i) state->active[i] = target[i];
    } else {
        smooth_weights(state, target, n < 3 ? n : 3, h.weight_speed, dt);
    }
    state->initialized = 1;

    float length = 0.0f, total = 0.0f;
    for (uint32_t i = 0; i < state->count && i < kMaxBlendSpaceActive; ++i) {
        const ages_blend_weight w = state->active[i];
        anim::ClipView clip;
        if (w.sample >= h.sample_count || !registry.clip(s->samples[w.sample].clip, &clip)) continue;
        length += clip.duration / s->samples[w.sample].rate * w.weight;
        total += w.weight;
    }
    return total > kMinWeight ? length / total : 0.0f;
}

uint32_t blend_space_clips(const anim::Registry& registry, ages_asset_id space, const BlendSpaceState& state,
                           float time0, float time1, int32_t loops, ClipSample* out, uint32_t capacity)
{
    const SpaceView* s = find_space(registry, space);
    if (!s) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < state.count && i < kMaxBlendSpaceActive && n < capacity; ++i) {
        const ages_blend_weight w = state.active[i];
        anim::ClipView clip;
        if (w.sample >= s->h->sample_count || !registry.clip(s->samples[w.sample].clip, &clip)) continue;
        ClipSample c = {};
        c.clip = s->samples[w.sample].clip;
        c.t0 = time0 * clip.duration;
        c.t1 = time1 * clip.duration;
        c.loops = loops;
        c.weight = w.weight;
        out[n++] = c;
    }
    return n;
}

bool blend_space_is_aim_offset(const anim::Registry& registry, ages_asset_id space)
{
    const SpaceView* s = find_space(registry, space);
    return s && (s->h->flags & AGES_BLEND_SPACE_AIM_OFFSET) != 0;
}

}  // namespace animgraph
}  // namespace ages
