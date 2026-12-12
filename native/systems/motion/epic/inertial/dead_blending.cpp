// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimNode_DeadBlending.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The vector operations here are component by component on bone-local data, which
// is unchanged by renaming or flipping the host's axes.
#include "epic/inertial/inertialization.hpp"

#include "epic/blend_ease.hpp"
#include "src/mathx.hpp"

namespace ages {
namespace motion {
namespace inertial {

namespace {

constexpr float kSmall = 1.0e-4f;       // velocity of rotation and scale
constexpr float kVerySmall = 1.0e-8f;

float clip_magnitude(float x, float epsilon)
{
    if (x >= 0.0f && x < epsilon) return epsilon;
    if (x < 0.0f && x > -epsilon) return -epsilon;
    return x;
}

// Half-life from how far the target is relative to how fast the source moves
// towards it: moving away gives the minimum.
float half_life_of(const Config& config, float diff, float velocity, float epsilon)
{
    return mathx::clampf(config.half_life * (diff / clip_magnitude(velocity, epsilon)), config.half_life_min,
                         config.half_life_max);
}

ages_vec3 half_life_of(const Config& config, ages_vec3 diff, ages_vec3 velocity, float epsilon)
{
    return mathx::zip(diff, velocity,
                      [&](float d, float v) { return half_life_of(config, d, v, epsilon); });
}

// Travel of a velocity that decays with the given half-lives, after `time`.
ages_vec3 decayed_travel(ages_vec3 velocity, ages_vec3 half_life, float time)
{
    return mathx::zip(velocity, half_life, [time](float v, float h) {
        const float c = mathx::kLn2 / mathx::maxf(h, kVerySmall);
        return v / mathx::maxf(c, kVerySmall) * (1.0f - inv_exp_approx(c * time));
    });
}

float extrapolate_curve(float value, float velocity, float time, float half_life)
{
    if (!(velocity * velocity > kVerySmall)) return value;
    const float c = mathx::kLn2 / mathx::maxf(half_life, kVerySmall);
    return value + mathx::maxf(velocity / c, kVerySmall) * (1.0f - inv_exp_approx(c * time));
}

// Geometric interpolation of scales.
ages_vec3 eerp(ages_vec3 v, ages_vec3 w, float alpha)
{
    const bool close = dmath::distance_sq(v, w) < kVerySmall;
    return mathx::zip(v, w, [alpha, close](float a, float b) {
        a = mathx::maxf(a, kVerySmall);
        b = mathx::maxf(b, kVerySmall);
        return close ? mathx::lerpf(a, b, alpha) : mathx::pow(a, 1.0f - alpha) * mathx::pow(b, alpha);
    });
}

ages_vec3 divide_max(ages_vec3 a, ages_vec3 b)
{
    return mathx::zip(a, b, [](float x, float y) { return x / mathx::maxf(y, kVerySmall); });
}

}  // namespace

void dead_blend_init(const Config& config, State& state, Buffers& buffers, const ages_transform* pose,
                     const float* curves, const ages_transform& world, int32_t space)
{
    const uint32_t curr_slot = state.newest;
    const uint32_t prev_slot = state.history >= 2 ? curr_slot ^ 1u : curr_slot;
    const ages_transform* curr = buffers.snapshot_pose[curr_slot];
    const ages_transform* prev = buffers.snapshot_pose[prev_slot];
    const float dt = state.snapshot_dt[curr_slot];
    const float eps = config.translation_epsilon;

    for (uint32_t i = 0; i < config.bone_count; ++i) {
        ages_transform c = curr[i];
        ages_transform p = prev[i];
        if (config.is_root[i]) {
            c = rebase_root(space, buffers.snapshot_world[curr_slot], world, c);
            p = rebase_root(space, buffers.snapshot_world[prev_slot], world, p);
        }
        DeadBone b = {};
        b.translation = c.pos;
        b.rotation = c.rot;
        b.rotation_direction = dmath::quat_identity();
        b.scale = c.scale;
        const ages_vec3 minimum = mathx::splat(config.half_life_min);
        b.translation_half_life = b.rotation_half_life = b.scale_half_life = minimum;

        if (dt > kVerySmall) {
            const float inv_dt = 1.0f / dt;
            const ages_quat turn =
                mathx::quat_near(dmath::quat_mul(c.rot, dmath::quat_conjugate(p.rot)), dmath::quat_identity());
            b.translation_velocity = dmath::scale(dmath::sub(c.pos, p.pos), inv_dt);
            b.rotation_velocity = dmath::scale(mathx::quat_to_rotation_vector(turn), inv_dt);
            if (config.linear_scales) {
                b.scale_velocity = dmath::scale(dmath::sub(c.scale, p.scale), inv_dt);
            } else {
                const ages_vec3 ratio = divide_max(c.scale, p.scale);
                b.scale_velocity = dmath::scale(
                    mathx::map(ratio, [](float x) { return mathx::log(mathx::maxf(x, kVerySmall)); }), inv_dt);
            }
            b.translation_velocity = mathx::clamp_size(b.translation_velocity, config.max_translation_velocity);
            b.rotation_velocity = mathx::clamp_size(b.rotation_velocity, config.max_rotation_velocity);
            b.scale_velocity = mathx::clamp_size(b.scale_velocity, config.max_scale_velocity);

            const ages_transform& target = pose[i];
            const ages_quat to_target =
                mathx::quat_near(dmath::quat_mul(target.rot, dmath::quat_conjugate(c.rot)), dmath::quat_identity());
            b.translation_half_life =
                half_life_of(config, dmath::sub(target.pos, c.pos), b.translation_velocity, eps);
            b.rotation_half_life =
                half_life_of(config, mathx::quat_to_rotation_vector(to_target), b.rotation_velocity, kSmall);
            b.scale_half_life =
                half_life_of(config, divide_max(target.scale, c.scale), b.scale_velocity, kSmall);
        }
        buffers.dead[i] = b;
    }

    for (uint32_t i = 0; i < config.curve_count; ++i) {
        DeadCurve c = {};
        c.value = buffers.snapshot_curves[curr_slot][i];
        c.half_life = config.half_life_min;
        if (dt > kVerySmall) {
            c.velocity = mathx::clampf((c.value - buffers.snapshot_curves[prev_slot][i]) / dt,
                                       -config.max_curve_velocity, config.max_curve_velocity);
        }
        c.half_life = half_life_of(config, curves[i] - c.value, c.velocity, kSmall);
        buffers.dead_curve[i] = c;
    }
}

void dead_blend_apply(const Config& config, const State& state, Buffers& buffers, ages_transform* pose,
                      float* curves)
{
    const float time = state.elapsed;
    const float translation_eps_sq = config.translation_epsilon * config.translation_epsilon;
    for (uint32_t i = 0; i < config.bone_count; ++i) {
        if (config.filtered[i]) continue;
        DeadBone& b = buffers.dead[i];
        ages_transform& out = pose[i];

        ages_vec3 translation = b.translation;
        if (dmath::length_sq(b.translation_velocity) > translation_eps_sq)
            translation = dmath::add(translation,
                                     decayed_travel(b.translation_velocity, b.translation_half_life, time));
        ages_quat rotation = b.rotation;
        if (dmath::length_sq(b.rotation_velocity) > kVerySmall)
            rotation = dmath::quat_mul(mathx::quat_from_rotation_vector(
                                           decayed_travel(b.rotation_velocity, b.rotation_half_life, time)),
                                       rotation);
        ages_vec3 scale = b.scale;
        if (dmath::length_sq(b.scale_velocity) > kVerySmall) {
            const ages_vec3 travel = decayed_travel(b.scale_velocity, b.scale_half_life, time);
            scale = config.linear_scales
                        ? dmath::add(scale, travel)
                        : dmath::mul(mathx::map(travel, [](float x) { return mathx::exp(x); }), scale);
        }

        // Keep turning the same way round from frame to frame.
        const ages_quat diff = mathx::quat_near(dmath::quat_mul(rotation, dmath::quat_conjugate(out.rot)),
                                                b.rotation_direction);
        b.rotation_direction = diff;

        const float duration = mathx::maxf(buffers.duration[i], kVerySmall);
        const float alpha = 1.0f - blend_ease(time / duration, state.ease);
        if (alpha != 0.0f) {
            out.pos = dmath::lerp(out.pos, translation, alpha);
            const ages_quat step =
                mathx::quat_from_rotation_vector(dmath::scale(mathx::quat_to_rotation_vector(diff), alpha));
            out.rot = dmath::quat_normalize(dmath::quat_mul(step, out.rot));
            out.scale = config.linear_scales ? dmath::lerp(out.scale, scale, alpha) : eerp(out.scale, scale, alpha);
        }
    }

    const float curve_alpha =
        1.0f - blend_ease(time / mathx::maxf(state.duration, kVerySmall), state.ease);
    for (uint32_t i = 0; i < config.curve_count; ++i) {
        const DeadCurve& c = buffers.dead_curve[i];
        curves[i] = mathx::lerpf(curves[i], extrapolate_curve(c.value, c.velocity, time, c.half_life), curve_alpha);
    }
}

}  // namespace inertial
}  // namespace motion
}  // namespace ages
