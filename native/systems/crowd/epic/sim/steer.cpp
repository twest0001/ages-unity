// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassAvoidanceProcessors.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed; "Z = 0" becomes projection onto the ground
// plane; neighbours come from the frame snapshot; lane-edge segments are built
// from the lane the agent walks; no debug drawing, colliders or ignore lists.
// A standing agent inside its dead zone brakes instead of coasting.

#include "epic/sim/steer.h"

namespace ages {
namespace crowd {

namespace {

// Speed allowed for walking towards `steer` while facing `forward`: an ellipse
// that is full speed ahead, half sideways and a quarter backwards.
float directional_speed_scale(const Frame& f, const ages_vec3& forward, const ages_vec3& steer)
{
    constexpr float kForward = 1.0f, kBackward = 0.25f, kSide = 0.5f;
    const float x = dm::dot(left_of(f, forward), steer);
    const float y = dm::dot(forward, steer);
    const float b = y > 0.0f ? kForward : kBackward;
    const float disc = kSide * kSide * y * y + b * b * x * x;
    return disc > 1e-8f ? kSide * b / dm::sqrt(disc) : 0.0f;
}

void steer_moving(const World& w, AgentRow& row)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    const MoveTarget& target = row.target;
    const float look_ahead = maxf(cm(f, 1.0f), type.look_ahead_time * target.desired_speed);
    const bool stops = target.intent_at_goal == AGES_CROWD_ACTION_STAND;
    const float arrival = stops ? clampf(target.distance_to_goal / look_ahead, 0.0f, 1.0f) : 1.0f;
    const float prediction = look_ahead * arrival;

    const ages_vec3 side = left_of(f, target.forward);
    const ages_vec3 delta = dm::sub(row.position, target.center);
    const float forward_offset = dm::dot(target.forward, delta);
    const float side_offset = dm::dot(side, delta);
    const float steer_forward = dm::sqrt(maxf(0.0f, prediction * prediction - side_offset * side_offset));
    const ages_vec3 steer_target = dm::add(
        target.center, dm::scale(target.forward, clampf(forward_offset + steer_forward, 0.0f, prediction)));
    ages_vec3 direction = flat(f, dm::sub(steer_target, row.position));
    const float to_target = dm::length(direction);
    if (to_target > cm(f, 0.01f)) direction = dm::scale(direction, 1.0f / to_target);

    float speed = target.desired_speed;
    if ((type.flags & AGES_CROWD_TYPE_SPEED_VARIANCE) != 0) {
        speed *= directional_speed_scale(f, dm::quat_rotate(row.rotation, f.forward), direction);
        // Speed up when behind the move target, slow down when ahead of it.
        float catch_up = speed;
        if (forward_offset < 0.0f) {
            const float t = minf(-forward_offset / look_ahead, 1.0f);
            catch_up = speed + (type.max_speed - speed) * t;
        } else if (forward_offset > 0.0f) {
            const float t = minf(forward_offset / look_ahead, 1.0f);
            catch_up = speed - speed * (1.0f - (1.0f - t) * (1.0f - t));
        }
        const float deviation = minf(__builtin_fabsf(side_offset) / look_ahead, 1.0f) * speed;
        speed = maxf(catch_up, deviation);
    }
    if (stops) speed *= dm::sqrt(maxf(arrival, clampf(to_target / look_ahead, 0.0f, 1.0f)));

    if (forward_offset < -look_ahead * 0.8f) row.steer_flags |= kSteerFallingBehind;
    else row.steer_flags &= ~kSteerFallingBehind;

    const ages_vec3 steering = dm::scale(direction, speed);
    row.steering_force = dm::scale(dm::sub(steering, row.desired_velocity), 1.0f / type.reaction_time);
}

// Standing agents hold a spot and shuffle after their "ghost" when it moves.
void steer_standing(const World& w, AgentRow& row, uint32_t slot)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    const ages_crowd_standing& p = type.standing;
    const float dt = minf(row.tick_dt, 0.1f);
    ages_vec3& spot = row.path.points[2].position;  // where the agent is heading
    row.steer_flags &= ~kSteerFallingBehind;

    const uint32_t seen = row.steer_flags >> 8;
    if (seen != (row.target.action_id & 0xFFFFFFu)) {
        row.ghost_position = row.target.center;
        row.ghost_velocity = {};
        spot = row.target.center;
        row.tracked_target_speed = 0.0f;
        const float v = p.target_selection_cooldown_variance;
        row.target_cooldown = p.target_selection_cooldown * (1.0f - v + 2.0f * v * row.rng.next_float());
        row.steer_flags = (row.target.action_id << 8) | kSteerFromMove;
    }
    row.target_cooldown = maxf(0.0f, row.target_cooldown - dt);

    const float per_agent = float((slot * 2654435761u) >> 16) * (1.0f / 65536.0f);
    const float threshold = p.target_move_threshold
        * (1.0f - p.target_move_threshold_variance + per_agent * p.target_move_threshold_variance * 2.0f);
    if ((row.steer_flags & kSteerUpdating) == 0) {
        if (row.target_cooldown <= 0.0f && dm::distance_sq(spot, row.ghost_position) > threshold * threshold) {
            spot = row.ghost_position;
            row.tracked_target_speed = 0.0f;
            row.steer_flags = (row.steer_flags | kSteerUpdating) & ~kSteerFromMove;
        }
    } else {
        spot = row.ghost_position;
        const float ghost_speed = dm::length(row.ghost_velocity);
        if (ghost_speed > row.tracked_target_speed * p.target_speed_hysteresis_scale) {
            row.tracked_target_speed = maxf(row.tracked_target_speed, ghost_speed);
        } else {
            const float v = p.target_selection_cooldown_variance;
            row.target_cooldown = p.target_selection_cooldown * (1.0f - v + 2.0f * v * row.rng.next_float());
            row.steer_flags &= ~kSteerUpdating;
        }
    }

    const ages_vec3 delta = flat(f, dm::sub(spot, row.position));
    const float distance = dm::length(delta);
    row.steering_force = {};
    if (distance > p.dead_zone_radius) {
        const ages_vec3 direction = dm::scale(delta, 1.0f / distance);
        const float look_ahead = maxf(cm(f, 1.0f), type.look_ahead_time * row.target.desired_speed);
        const float range = maxf(cm(f, 1.0f), look_ahead - p.dead_zone_radius);
        float speed = row.target.desired_speed
            * dm::sqrt(clampf((distance - p.dead_zone_radius) / range, 0.0f, 1.0f));
        if ((row.steer_flags & kSteerFromMove) != 0)
            speed *= directional_speed_scale(f, dm::quat_rotate(row.rotation, f.forward), direction);
        const ages_vec3 steering = dm::scale(direction, speed);
        row.steering_force = clamp_length(
            dm::scale(dm::sub(steering, row.desired_velocity), 1.0f / type.reaction_time), type.max_acceleration);
    } else if (dm::length_sq(row.desired_velocity) < p.low_speed_threshold * p.low_speed_threshold) {
        row.desired_velocity = {};
    } else {  // on the spot: brake
        row.steering_force = dm::scale(row.desired_velocity, -1.0f / type.reaction_time);
    }
}

}  // namespace

void sim_steer_range(World& w, uint32_t begin, uint32_t end)
{
    for (uint32_t i = begin; i < end; ++i) {
        AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0 || row.tick_dt <= 0.0f || row.lod == AGES_CROWD_LOD_OFF)
            continue;
        const ages_crowd_agent_type& type = type_of(w, row);
        const bool detailed = row.lod <= AGES_CROWD_LOD_MEDIUM;
        row.avoidance_force = {};
        if (row.target.action == AGES_CROWD_ACTION_MOVE) {
            steer_moving(w, row);
            if (detailed && (type.flags & AGES_CROWD_TYPE_AVOIDANCE) != 0) avoid_moving(w, row, i);
        } else {
            steer_standing(w, row, i);
            if (detailed && (type.flags & AGES_CROWD_TYPE_STANDING_AVOIDANCE) != 0) avoid_standing(w, row, i);
        }
    }
}

}  // namespace crowd
}  // namespace ages
