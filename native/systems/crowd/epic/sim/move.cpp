// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/MassGameplay/Source/MassMovement/Private/MassMovementProcessors.cpp
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassSmoothOrientationProcessors.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed; heading is measured on the ground plane; a
// standing agent with no velocity keeps to the move target's heading; height
// follows the lane with the movement fragment's smoothing time.

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kHeightSmoothingTime = 0.2f;

float wrap_angle(float a)
{
    // Inputs are differences of atan2 results, so a turn or two at most.
    for (int i = 0; i < 4 && a > kPi; ++i) a -= 2.0f * kPi;
    for (int i = 0; i < 4 && a < -kPi; ++i) a += 2.0f * kPi;
    return a;
}

bool finite(const ages_vec3& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

float inv_exp(float x) { return 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x); }

// Positive towards the right of frame.forward.
float heading_of(const Frame& f, const ages_vec3& dir)
{
    return dm::atan2(dm::dot(dir, f.right), dm::dot(dir, f.forward));
}

ages_quat rotation_of(const Frame& f, float heading)
{
    return dm::quat_axis_angle(f.up, f.handedness == AGES_HANDED_LEFT ? heading : -heading);
}

void orient(const World& w, AgentRow& row, float dt)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    const MoveTarget& target = row.target;
    float target_weight = 0.95f, velocity_weight = 0.05f;  // standing
    if (target.action == AGES_CROWD_ACTION_MOVE) {
        const float anticipation = type.orientation_lookahead_time * target.desired_speed;
        if (target.intent_at_goal == AGES_CROWD_ACTION_STAND && target.distance_to_goal < anticipation) {
            float fade = clampf(target.distance_to_goal / anticipation, 0.0f, 1.0f);
            fade *= fade;  // zero at the end of the path
            target_weight = 0.95f + (0.4f - 0.95f) * fade;
            velocity_weight = 0.05f + (0.6f - 0.05f) * fade;
        } else {
            target_weight = 0.4f;
            velocity_weight = 0.6f;
        }
    }
    const float movement = heading_of(f, target.forward);
    const float velocity = dm::length_sq(row.desired_velocity) > cm(f, 1.0f) * cm(f, 1.0f)
        ? heading_of(f, row.desired_velocity) : movement;
    const float ratio = target_weight / (target_weight + velocity_weight);
    const float desired = velocity + wrap_angle(movement - velocity) * ratio;
    const float current = heading_of(f, dm::quat_rotate(row.rotation, f.forward));
    float heading = desired;
    if (type.orientation_smoothing_time > 0.0f)
        heading = desired + wrap_angle(current - desired) * inv_exp(dt / type.orientation_smoothing_time);
    if (__builtin_isfinite(heading)) row.rotation = rotation_of(f, wrap_angle(heading));
}

void move(const World& w, AgentRow& row)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    if (row.target.action == AGES_CROWD_ACTION_STAND) row.flags |= AGES_CROWD_AGENT_STANDING;
    else row.flags &= ~uint32_t(AGES_CROWD_AGENT_STANDING);

    if (row.lod == AGES_CROWD_LOD_OFF) {  // follow the move target exactly
        row.velocity = {};
        if (row.target.action == AGES_CROWD_ACTION_MOVE) {
            row.position = row.target.center;
            row.velocity = dm::scale(row.target.forward, row.target.desired_speed);
            row.rotation = rotation_of(f, heading_of(f, row.target.forward));
        }
        row.desired_velocity = row.velocity;
        return;
    }

    const float dt = minf(0.1f, row.tick_dt);
    const ages_vec3 before = row.position;
    row.desired_velocity = clamp_length(
        flat(f, dm::add(row.desired_velocity, dm::scale(row.steering_force, dt))), type.max_speed);
    row.velocity = row.desired_velocity;
    row.position = dm::add(row.position, dm::scale(row.velocity, dt));

    if (row.lane != AGES_CROWD_NO_LANE) {
        ages_vec3 lane_position = {};
        lane_sample(*w.graph, row.lane, row.distance, &lane_position, nullptr, nullptr);
        const float height = dm::dot(dm::sub(lane_position, row.position), f.up);
        row.position = dm::add(row.position,
                               dm::scale(f.up, height * (1.0f - inv_exp(dt / kHeightSmoothingTime))));
    }
    // Absurd inputs (an agent teleported astronomically far) overflow the
    // steering maths: stay put instead of carrying NaN into the next frame.
    if (!finite(row.position) || !finite(row.velocity)) {
        row.position = before;
        row.velocity = {};
        row.desired_velocity = {};
        row.steering_force = {};  // NaN in a row would make the state unloadable
        row.avoidance_force = {};
        return;
    }
    orient(w, row, dt);
}

}  // namespace

void sim_move_range(World& w, uint32_t begin, uint32_t end)
{
    for (uint32_t i = begin; i < end; ++i) {
        AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && row.tick_dt > 0.0f) move(w, row);
    }
}

}  // namespace crowd
}  // namespace ages
