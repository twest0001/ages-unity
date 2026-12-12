// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp,
//   Public/Steering/MassSteeringFragments.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Steering toward a move target. Changes from the original: one agent per call
// with plain structs; the ground plane comes from the host's up; the previous
// desired velocity is passed in; speed variance (directional scale and catch-up),
// the slowdown-prevention tag, the ghost target of standing agents and the
// animation action are left out. NOT YET COMPILED OR TESTED.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_nav_epic.h"

namespace {

using namespace ages::dmath;

float minf(float a, float b) { return a < b ? a : b; }
float maxf(float a, float b) { return a > b ? a : b; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

ages_vec3 flatten(ages_vec3 v, ages_vec3 up) { return sub(v, scale(up, dot(v, up))); }

ages_vec3 clamp_length(ages_vec3 v, float mag)
{
    const float len_sq = length_sq(v);
    if (len_sq > mag * mag) return scale(v, mag / sqrt(len_sq));
    return v;
}

// Speed envelope when approaching a point; x in [0, 1].
float arrival_envelope(float x) { return sqrt(x); }

constexpr float kDeadZoneM = 0.15f;   // standing: ignore smaller offsets
constexpr float kLowSpeedM = 0.03f;   // standing: below this, stop dead

}  // namespace

extern "C" void ages_nav_epic_steer(const ages_nav_epic_space* space, const ages_nav_epic_steer_input* in,
                                    ages_nav_epic_steer_output* out)
{
    const ages_vec3 up = space->up;
    const float u = 1.0f / space->meters_per_unit;
    const float gain = 1.0f / maxf(in->reaction_s, 0.01f);
    const float desired = in->max_speed;
    const ages_vec3 velocity = flatten(in->velocity, up);
    const float look_ahead = maxf(0.01f * u, in->look_ahead_s * desired);

    ages_nav_epic_steer_output o = {};

    if (!in->standing) {
        // Slow down when arriving at a goal to stand on.
        float arrival_fade = 1.0f;
        if (in->stop_at_goal) arrival_fade = clampf(in->distance_to_goal / look_ahead, 0.0f, 1.0f);
        const float prediction = look_ahead * arrival_fade;

        // Far from the line through the target along the path, head for the line;
        // close to it, align with it.
        const ages_vec3 forward = normalize(flatten(in->target_forward, up));
        const ages_vec3 side = cross(forward, up);
        const ages_vec3 delta = flatten(sub(in->position, in->target), up);
        const float forward_offset = dot(forward, delta);
        const float side_offset = dot(side, delta);
        const float steer_forward = sqrt(maxf(0.0f, prediction * prediction - side_offset * side_offset));
        const ages_vec3 steer_target =
            add(in->target, scale(forward, clampf(forward_offset + steer_forward, 0.0f, prediction)));

        ages_vec3 direction = flatten(sub(steer_target, in->position), up);
        const float distance = length(direction);
        direction = distance > 1.0e-4f ? scale(direction, 1.0f / distance) : v3(0.0f, 0.0f, 0.0f);

        float speed = desired;
        if (in->stop_at_goal) {
            const float normalized = clampf(distance / look_ahead, 0.0f, 1.0f);
            speed *= arrival_envelope(maxf(arrival_fade, normalized));
        }
        o.accel = clamp_length(scale(sub(scale(direction, speed), velocity), gain), in->max_accel);
        o.facing = direction;
        o.desired_speed = speed;
    } else {
        const float dead_zone = kDeadZoneM * u;
        const ages_vec3 delta = flatten(sub(in->target, in->position), up);
        const float distance = length(delta);
        if (distance > dead_zone) {
            const ages_vec3 direction = scale(delta, 1.0f / distance);
            const float range = maxf(0.01f * u, look_ahead - dead_zone);
            const float fade = minf(1.0f, maxf(0.0f, (distance - dead_zone) / range));
            const float speed = desired * arrival_envelope(fade);
            o.accel = clamp_length(scale(sub(scale(direction, speed), velocity), gain), in->max_accel);
            o.desired_speed = speed;
        } else {
            const float low = kLowSpeedM * u;
            if (length_sq(velocity) < low * low)
                o.halt = 1;
            else
                o.accel = clamp_length(scale(velocity, -gain), in->max_accel);
        }
    }
    *out = o;
}
