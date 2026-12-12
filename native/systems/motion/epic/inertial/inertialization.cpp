// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimNode_Inertialization.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/inertial/inertialization.hpp"

#include <string.h>

#include "src/mathx.hpp"

namespace ages {
namespace motion {
namespace inertial {

namespace {

constexpr float kTimeEpsilon = 1.0e-7f;
constexpr float kSmall = 1.0e-4f;

inline uint64_t aligned(uint64_t n) { return (n + 15u) & ~uint64_t(15); }

template <class T>
T* carve(uint8_t* block, uint64_t* at, uint64_t count)
{
    T* p = block ? reinterpret_cast<T*>(block + *at) : nullptr;
    *at += aligned(count * sizeof(T));
    return p;
}

void deactivate(State& state)
{
    state.active = 0;
    state.elapsed = 0.0f;
    state.duration = 0.0f;
    state.max_duration = 0.0f;
    state.deficit = 0.0f;
}

void capture(const Config& config, Buffers& buffers, const State& state, const ages_transform* pose,
             const float* curves, const ages_transform& world, int32_t space)
{
    const uint32_t first = state.newest;
    const uint32_t second = state.history >= 2 ? first ^ 1u : first;
    const ages_transform* prev1 = buffers.snapshot_pose[first];
    const ages_transform* prev2 = buffers.snapshot_pose[second];
    const float dt = state.snapshot_dt[first];
    const float eps = config.translation_epsilon;

    for (uint32_t i = 0; i < config.bone_count; ++i) {
        ages_transform a = prev1[i];
        ages_transform b = prev2[i];
        if (config.is_root[i]) {
            a = rebase_root(space, buffers.snapshot_world[first], world, a);
            b = rebase_root(space, buffers.snapshot_world[second], world, b);
        }
        const ages_transform& now = pose[i];
        BoneDiff d = {};

        // translation
        const ages_vec3 t = dmath::sub(a.pos, now.pos);
        d.translation_magnitude = dmath::length(t);
        if (d.translation_magnitude > eps) d.translation_direction = dmath::scale(t, 1.0f / d.translation_magnitude);
        if (dt > kSmall && d.translation_magnitude > eps) {
            const float prev = dmath::dot(dmath::sub(b.pos, now.pos), d.translation_direction);
            d.translation_speed = (d.translation_magnitude - prev) / dt;
        }

        // rotation
        const ages_quat q = dmath::quat_mul(a.rot, dmath::quat_conjugate(now.rot));
        mathx::quat_to_axis_angle(q, &d.rotation_axis, &d.rotation_angle);
        if (dt > kSmall && d.rotation_angle > kSmall) {
            const ages_quat pq = dmath::quat_mul(b.rot, dmath::quat_conjugate(now.rot));
            const float prev = mathx::quat_twist_angle(pq, d.rotation_axis);
            d.rotation_speed = mathx::unwind(d.rotation_angle - prev) / dt;
        }

        // scale
        const ages_vec3 s = dmath::sub(a.scale, now.scale);
        d.scale_magnitude = dmath::length(s);
        if (d.scale_magnitude > kSmall) d.scale_axis = dmath::scale(s, 1.0f / d.scale_magnitude);
        if (dt > kSmall && d.scale_magnitude > kSmall) {
            const float prev = dmath::dot(dmath::sub(b.scale, now.scale), d.scale_axis);
            d.scale_speed = (d.scale_magnitude - prev) / dt;
        }
        buffers.diff[i] = d;
    }

    for (uint32_t i = 0; i < config.curve_count; ++i) {
        CurveDiff d = {};
        d.delta = buffers.snapshot_curves[first][i] - curves[i];
        if (dt > kSmall) d.derivative = (buffers.snapshot_curves[first][i] - buffers.snapshot_curves[second][i]) / dt;
        buffers.curve_diff[i] = d;
    }
}

void apply(const Config& config, const State& state, const Buffers& buffers, ages_transform* pose, float* curves)
{
    const float t = state.elapsed;
    for (uint32_t i = 0; i < config.bone_count; ++i) {
        if (config.filtered[i]) continue;
        const BoneDiff& d = buffers.diff[i];
        const float duration = buffers.duration[i];
        ages_transform& out = pose[i];

        const float x = inertial_float(d.translation_magnitude, d.translation_speed, t, duration,
                                       config.translation_epsilon);
        out.pos = dmath::add(out.pos, dmath::scale(d.translation_direction, x));

        const float angle = inertial_float(d.rotation_angle, d.rotation_speed, t, duration, kSmall);
        if (angle != 0.0f)
            out.rot = dmath::quat_normalize(dmath::quat_mul(dmath::quat_axis_angle(d.rotation_axis, angle), out.rot));

        const float s = inertial_float(d.scale_magnitude, d.scale_speed, t, duration, kSmall);
        out.scale = dmath::add(out.scale, dmath::scale(d.scale_axis, s));
    }
    for (uint32_t i = 0; i < config.curve_count; ++i) {
        const CurveDiff& d = buffers.curve_diff[i];
        curves[i] += inertial_float(d.delta, d.derivative, t, state.duration, kSmall);
    }
}

void record(const Config& config, State& state, Buffers& buffers, float dt, const ages_transform* pose,
            const float* curves, const ages_transform& world)
{
    const uint32_t slot = state.history ? state.newest ^ 1u : 0u;
    ages_transform* to = buffers.snapshot_pose[slot];
    for (uint32_t i = 0; i < config.bone_count; ++i) {
        to[i] = pose[i];
        to[i]._pad0 = 0.0f;
        to[i]._pad1 = 0.0f;
    }
    if (config.curve_count)
        memcpy(buffers.snapshot_curves[slot], curves, size_t(config.curve_count) * sizeof(float));
    buffers.snapshot_world[slot] = world;
    buffers.snapshot_world[slot]._pad0 = 0.0f;
    buffers.snapshot_world[slot]._pad1 = 0.0f;
    state.snapshot_dt[slot] = dt;
    state.newest = slot;
    if (state.history < 2) ++state.history;
}

}  // namespace

uint64_t bind(const Config& config, uint8_t* block, Buffers* out)
{
    const uint64_t bones = config.bone_count;
    const uint64_t curves = config.curve_count;
    const bool dead = config.method == kMethodDeadBlend;
    Buffers b = {};
    uint64_t at = 0;
    b.snapshot_pose[0] = carve<ages_transform>(block, &at, bones);
    b.snapshot_pose[1] = carve<ages_transform>(block, &at, bones);
    b.snapshot_world = carve<ages_transform>(block, &at, 2);
    b.snapshot_curves[0] = carve<float>(block, &at, curves);
    b.snapshot_curves[1] = carve<float>(block, &at, curves);
    b.duration = carve<float>(block, &at, bones);
    b.pending_duration = carve<float>(block, &at, bones);
    b.diff = carve<BoneDiff>(block, &at, dead ? 0 : bones);
    b.curve_diff = carve<CurveDiff>(block, &at, dead ? 0 : curves);
    b.dead = carve<DeadBone>(block, &at, dead ? bones : 0);
    b.dead_curve = carve<DeadCurve>(block, &at, dead ? curves : 0);
    if (out) *out = b;
    return at;
}

float inertial_float(float x0, float v0, float t, float t1, float velocity_epsilon)
{
    if (t < 0.0f) t = 0.0f;
    if (!(t < t1 - kTimeEpsilon)) return 0.0f;

    // Assume x0 >= 0; otherwise invert both input and output.
    float sign = 1.0f;
    if (x0 < 0.0f) {
        x0 = -x0;
        v0 = -v0;
        sign = -1.0f;
    }
    // Moving away from zero would overshoot.
    if (v0 > 0.0f) v0 = 0.0f;
    if (!(x0 >= 0.0f && v0 <= 0.0f && mathx::finitef(x0) && mathx::finitef(v0))) return 0.0f;

    // Shorten t1 so the curve never goes below zero.
    if (v0 < -velocity_epsilon) t1 = mathx::minf(t1, -5.0f * x0 / v0);
    if (!(t < t1 - kTimeEpsilon)) return 0.0f;

    const float t1_2 = t1 * t1;
    const float t1_3 = t1 * t1_2;
    const float t1_4 = t1 * t1_3;
    const float t1_5 = t1 * t1_4;

    const float a0 = mathx::maxf(0.0f, (-8.0f * t1 * v0 - 20.0f * x0) / t1_2);

    const float A = -0.5f * (a0 * t1_2 + 6.0f * t1 * v0 + 12.0f * x0) / t1_5;
    const float B = 0.5f * (3.0f * a0 * t1_2 + 16.0f * t1 * v0 + 30.0f * x0) / t1_4;
    const float C = -0.5f * (3.0f * a0 * t1_2 + 12.0f * t1 * v0 + 20.0f * x0) / t1_3;
    const float D = 0.5f * a0;

    const float x = (((((A * t) + B) * t + C) * t + D) * t + v0) * t + x0;
    return x * sign;
}

ages_transform rebase_root(int32_t space, const ages_transform& snapshot_world, const ages_transform& world,
                           const ages_transform& root)
{
    if (space == kSpaceWorld)
        return dmath::transform_compose(mathx::relative_to(world, snapshot_world), root);
    ages_transform out = root;
    if (space == kSpaceWorldRotation)
        out.rot = dmath::quat_mul(dmath::quat_mul(dmath::quat_conjugate(world.rot), snapshot_world.rot), root.rot);
    return out;
}

void request(const Config& config, State& state, Buffers& buffers, float duration, int32_t space, int32_t ease,
             const float* scale)
{
    if (!(duration >= 0.0f)) duration = config.default_duration;
    const float* factors = scale ? scale : config.bone_scale;
    if (ease < 0) ease = config.default_ease;

    if (config.method == kMethodDeadBlend) {
        // The shortest request wins outright; the first of equals.
        const float d = config.blend_time_multiplier * duration;
        if (state.pending && !(d < state.pending_duration)) return;
        state.pending_duration = d;
        state.pending_space = space;
        state.pending_ease = ease;
        for (uint32_t i = 0; i < config.bone_count; ++i)
            buffers.pending_duration[i] = d * mathx::maxf(factors[i], 0.0f);
    } else {
        // Time lost to repeated interruptions shortens the new blend.
        float lost = 0.0f;
        if (state.active && state.deficit > 0.0f) lost = state.duration - state.elapsed;
        const float d = mathx::maxf(duration - lost, 0.0f);
        const bool first = !state.pending;
        if (first || d < state.pending_duration) {
            state.pending_duration = d;
            state.pending_space = space;
            state.pending_ease = ease;
        }
        for (uint32_t i = 0; i < config.bone_count; ++i) {
            const float bone = d * mathx::maxf(factors[i], 0.0f);
            buffers.pending_duration[i] = first ? bone : mathx::minf(buffers.pending_duration[i], bone);
        }
    }
    state.pending = 1;
}

bool evaluate(const Config& config, State& state, Buffers& buffers, float dt, bool reset, ages_transform* pose,
              float* curves, const ages_transform& world)
{
    if (!(dt > 0.0f) || !mathx::finitef(dt)) dt = 0.0f;
    if (reset) {
        deactivate(state);
        state.pending = 0;
        state.history = 0;
    }

    const bool dead = config.method == kMethodDeadBlend;
    bool start = false;
    int32_t space = kSpaceLocal;
    if (state.pending && state.history) {
        if (!dead && state.active) state.deficit = state.duration - state.elapsed;
        state.elapsed = 0.0f;
        state.duration = state.pending_duration;
        state.ease = state.pending_ease;
        space = state.pending_space;
        float longest = state.duration;
        for (uint32_t i = 0; i < config.bone_count; ++i) {
            buffers.duration[i] = buffers.pending_duration[i];
            longest = mathx::maxf(longest, buffers.duration[i]);
        }
        state.max_duration = longest;
        state.active = 1;
        start = true;
    }
    state.pending = 0;

    if (state.active) {
        state.elapsed += dt;
        if (!dead) {
            if (state.elapsed >= state.duration)
                state.deficit = 0.0f;
            else
                state.deficit -= mathx::minf(state.deficit, dt);
        }
        if (state.elapsed >= state.max_duration) deactivate(state);
    }

    if (state.active) {
        if (dead) {
            if (start) dead_blend_init(config, state, buffers, pose, curves, world, space);
            dead_blend_apply(config, state, buffers, pose, curves);
        } else {
            if (start) capture(config, buffers, state, pose, curves, world, space);
            apply(config, state, buffers, pose, curves);
        }
    }

    record(config, state, buffers, dt, pose, curves, world);
    return state.active != 0;
}

}  // namespace inertial
}  // namespace motion
}  // namespace ages
