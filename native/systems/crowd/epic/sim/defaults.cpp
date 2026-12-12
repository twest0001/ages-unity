// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Public/Steering/MassSteeringFragments.h
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Public/Avoidance/MassAvoidanceFragments.h
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Public/MassSmoothOrientationFragments.h
// Original: Engine/Plugins/Runtime/MassGameplay/Source/MassMovement/Public/MassMovementFragments.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: parameter defaults only, converted from centimetres to host units.
// Radius, LOD distances and the wander step are our own values.

#include <string.h>

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

void sim_default_agent_type(const ages_space& space, ages_crowd_agent_type* out)
{
    const float u = 0.01f / space.meters_per_unit;  // one centimetre
    *out = {};
    out->size = sizeof(*out);
    out->version = AGES_CROWD_AGENT_TYPE_VERSION;
    out->radius = 40.0f * u;
    out->walk_speed = 140.0f * u;
    out->speed_variance = 0.1f;
    out->max_speed = 200.0f * u;
    out->max_acceleration = 250.0f * u;
    out->reaction_time = 0.3f;
    out->look_ahead_time = 1.0f;
    out->prevent_slowdown_distance = 50.0f * u;
    out->orientation_smoothing_time = 0.3f;
    out->orientation_lookahead_time = 1.0f;
    out->wander_distance = 500.0f * u;
    out->wander_distance_deviation = 100.0f * u;
    out->flags = AGES_CROWD_TYPE_SPEED_VARIANCE | AGES_CROWD_TYPE_AVOIDANCE | AGES_CROWD_TYPE_STANDING_AVOIDANCE
               | AGES_CROWD_TYPE_WAIT_SLOTS;
    out->lod_representation[0] = AGES_CROWD_REP_ACTOR_HIGH;
    out->lod_representation[1] = AGES_CROWD_REP_ACTOR_LOW;
    out->lod_representation[2] = AGES_CROWD_REP_INSTANCE;
    out->lod_representation[3] = AGES_CROWD_REP_NONE;

    ages_crowd_avoidance& a = out->avoidance;
    a.detection_distance = 400.0f * u;
    a.start_of_path_duration = 1.0f;
    a.end_of_path_duration = 0.5f;
    a.start_of_path_scale = 0.0f;
    a.end_of_path_scale = 0.1f;
    a.standing_obstacle_scale = 0.65f;
    a.static_obstacle_clearance_scale = 0.7f;
    a.separation_radius_scale = 0.9f;
    a.separation_stiffness = 250.0f * u;
    a.separation_distance = 75.0f * u;
    a.edge_separation_stiffness = 500.0f * u;
    a.edge_separation_distance = 50.0f * u;
    a.edge_behind_distance_scale = 1.0f;
    a.predictive_time = 2.5f;
    a.edge_predictive_time = 1.0f;
    a.predictive_radius_scale = 0.65f;
    a.predictive_distance = 75.0f * u;
    a.edge_predictive_distance = 30.0f * u;
    a.predictive_stiffness = 700.0f * u;
    a.edge_predictive_stiffness = 200.0f * u;

    ages_crowd_standing& s = out->standing;
    s.detection_distance = 300.0f * u;
    s.max_deviation = 80.0f * u;
    s.reaction_time = 2.0f;
    s.slowdown_radius = 15.0f * u;
    s.max_speed = 250.0f * u;
    s.max_acceleration = 300.0f * u;
    s.velocity_damping_time = 0.4f;
    s.separation_radius_scale = 0.8f;
    s.separation_distance = 20.0f * u;
    s.separation_stiffness = 200.0f * u;
    s.moving_avoidance_scale = 3.0f;
    s.moving_directional_scale = 0.1f;
    s.moving_personal_space_scale = 3.0f;
    s.target_move_threshold = 15.0f * u;
    s.target_move_threshold_variance = 0.1f;
    s.low_speed_threshold = 3.0f * u;
    s.target_speed_hysteresis_scale = 0.85f;
    s.target_selection_cooldown = 1.5f;
    s.target_selection_cooldown_variance = 0.5f;
    s.dead_zone_radius = 15.0f * u;
}

void sim_default_lod_params(const ages_space& space, ages_crowd_lod_params* out)
{
    const float u = 1.0f / space.meters_per_unit;
    *out = {};
    out->size = sizeof(*out);
    out->version = AGES_CROWD_LOD_PARAMS_VERSION;
    const float distance[4] = { 0.0f, 20.0f, 50.0f, 150.0f };
    const float visible[4] = { 0.0f, 30.0f, 80.0f, 250.0f };
    for (int i = 0; i < 4; ++i) {
        out->distance[i] = distance[i] * u;
        out->visible_distance[i] = visible[i] * u;
    }
    out->tick_interval[2] = 0.1f;
    out->tick_interval[3] = 0.5f;
    out->hysteresis_ratio = 0.1f;
    out->frustum_distance = 2.0f * u;
    out->frustum_hysteresis = 1.0f * u;
}

namespace {

bool in_range(float v, float lo, float hi) { return __builtin_isfinite(v) && v >= lo && v <= hi; }

bool all_finite_non_negative(const float* v, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!in_range(v[i], 0.0f, 1e9f)) return false;
    return true;
}

}  // namespace

bool sim_agent_type_valid(const ages_crowd_agent_type& t)
{
    const float scalars[] = { t.radius,           t.walk_speed,
                              t.max_speed,        t.max_acceleration,
                              t.reaction_time,    t.look_ahead_time,
                              t.prevent_slowdown_distance, t.orientation_smoothing_time,
                              t.orientation_lookahead_time, t.wander_distance,
                              t.wander_distance_deviation };
    // Both parameter blocks are plain floats.
    float avoidance[20], standing[20];
    static_assert(sizeof(avoidance) == sizeof(ages_crowd_avoidance), "avoidance layout");
    static_assert(sizeof(standing) == sizeof(ages_crowd_standing), "standing layout");
    memcpy(avoidance, &t.avoidance, sizeof(avoidance));
    memcpy(standing, &t.standing, sizeof(standing));
    if (!all_finite_non_negative(scalars, 11) || !all_finite_non_negative(avoidance, 20)
        || !all_finite_non_negative(standing, 20) || !in_range(t.speed_variance, 0.0f, 0.99f))
        return false;
    for (int i = 0; i < 4; ++i)
        if (t.lod_representation[i] > AGES_CROWD_REP_INSTANCE) return false;
    return t.reaction_time > 0.0f;
}

bool sim_lod_params_valid(const ages_crowd_lod_params& p)
{
    float last = 0.0f, last_visible = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (!in_range(p.distance[i], last, 1e12f) || !in_range(p.visible_distance[i], last_visible, 1e12f)
            || !in_range(p.tick_interval[i], 0.0f, 60.0f))
            return false;
        last = p.distance[i];
        last_visible = p.visible_distance[i];
    }
    return in_range(p.hysteresis_ratio, 0.0f, 10.0f) && in_range(p.frustum_distance, 0.0f, 1e12f)
        && in_range(p.frustum_hysteresis, 0.0f, 1e12f);
}

}  // namespace crowd
}  // namespace ages
