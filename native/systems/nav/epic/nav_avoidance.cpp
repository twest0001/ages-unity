// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassAvoidanceProcessors.cpp,
//   Public/Avoidance/MassAvoidanceFragments.h, Public/MassNavigationUtils.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Moving-agent avoidance. Changes from the original: plain structs instead of
// entity fragments; metres instead of centimetres in the parameters; the ground
// plane comes from the host's up and forward; relative velocity is flattened
// like the relative position; the "prevent backward movement" option, pill
// colliders and debug drawing are left out. NOT YET COMPILED OR TESTED.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_nav_epic.h"

namespace {

using namespace ages::dmath;

constexpr float kSmall = 1.0e-4f;   // KINDA_SMALL_NUMBER
constexpr float kTiny = 1.0e-8f;    // SMALL_NUMBER

float minf(float a, float b) { return a < b ? a : b; }
float maxf(float a, float b) { return a > b ? a : b; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float square(float v) { return v * v; }
float smooth(float x) { return x * x * (3.0f - 2.0f * x); }

ages_vec3 clamp_length(ages_vec3 v, float mag)
{
    const float len_sq = length_sq(v);
    if (len_sq > mag * mag) return scale(v, mag / sqrt(len_sq));
    return v;
}

ages_vec3 flatten(ages_vec3 v, ages_vec3 up) { return sub(v, scale(up, dot(v, up))); }

// Parameter of the point of segment [start, end] nearest to `point`; all flat.
float project_point_segment(ages_vec3 point, ages_vec3 start, ages_vec3 end)
{
    const ages_vec3 seg = sub(end, start);
    const float seg_sq = length_sq(seg);
    const float d = dot(seg, sub(point, start));
    if (d < 0.0f) return 0.0f;
    if (d > seg_sq) return 1.0f;
    return seg_sq > 0.0f ? d / seg_sq : 0.0f;
}

// First time a disc of radius `rad` moving at `vel` comes closest to a segment,
// within [0, horizon]. Inputs are flat. The original credits the ray-capsule
// intersection described at iquilezles.org.
float time_to_segment(ages_vec3 pos, ages_vec3 vel, float rad, ages_vec3 seg_start, ages_vec3 seg_end,
                      float horizon)
{
    const ages_vec3 seg = sub(seg_end, seg_start);
    const ages_vec3 rel = sub(pos, seg_start);
    const float vel_sq = dot(vel, vel);
    const float seg_sq = dot(seg, seg);
    const float seg_vel = dot(seg, vel);
    const float seg_rel = dot(seg, rel);
    const float vel_rel = dot(vel, rel);
    const float rel_sq = dot(rel, rel);
    const float a = seg_sq * vel_sq - seg_vel * seg_vel;
    const float b = seg_sq * vel_rel - seg_rel * seg_vel;
    const float c = seg_sq * rel_sq - seg_rel * seg_rel - square(rad) * seg_sq;
    const float h = maxf(0.0f, b * b - a * c);
    const float t = __builtin_fabsf(a) > kTiny ? (-b - sqrt(h)) / a : 0.0f;
    const float y = seg_rel + t * seg_vel;
    if (y > 0.0f && y < seg_sq) return clampf(t, 0.0f, horizon);

    // End caps.
    const ages_vec3 cap = y <= 0.0f ? rel : sub(pos, seg_end);
    const float cb = dot(vel, cap);
    const float cc = dot(cap, cap) - square(rad);
    const float ch = maxf(0.0f, cb * cb - vel_sq * cc);
    const float t1 = vel_sq > kTiny ? (-cb - sqrt(ch)) / vel_sq : 0.0f;
    return clampf(t1, 0.0f, horizon);
}

// Closest point of approach of two discs; the time of impact if they would hit.
float time_to_agent(ages_vec3 rel_pos, ages_vec3 rel_vel, float total_radius, float horizon)
{
    const float a = dot(rel_vel, rel_vel);
    const float inv_2a = a > kTiny ? 1.0f / (2.0f * a) : 0.0f;
    const float b = minf(0.0f, 2.0f * dot(rel_vel, rel_pos));
    const float c = dot(rel_pos, rel_pos) - square(total_radius);
    const float discr = sqrt(maxf(0.0f, b * b - 4.0f * a * c));
    return clampf((-b - discr) * inv_2a, 0.0f, horizon);
}

struct Collider {
    const ages_nav_epic_neighbour* n;
    float dist_sq;
};

}  // namespace

extern "C" void ages_nav_epic_avoid_params_default(ages_nav_avoid_params* out)
{
    ages_nav_avoid_params p = {};
    p.size = sizeof(p);
    p.version = AGES_NAV_STRUCT_VERSION;
    p.detection_distance_m = 4.0f;
    p.start_of_path_s = 1.0f;
    p.end_of_path_s = 0.5f;
    p.start_of_path_scale = 0.0f;
    p.end_of_path_scale = 0.1f;
    p.standing_scale = 0.65f;
    p.static_clearance_scale = 0.7f;
    p.separation_radius_scale = 0.9f;
    p.separation_accel = 2.5f;
    p.separation_distance_m = 0.75f;
    p.wall_separation_accel = 5.0f;
    p.wall_separation_distance_m = 0.5f;
    p.wall_behind_scale = 1.0f;
    p.predictive_time_s = 2.5f;
    p.wall_predictive_time_s = 1.0f;
    p.predictive_radius_scale = 0.65f;
    p.predictive_distance_m = 0.75f;
    p.wall_predictive_distance_m = 0.3f;
    p.predictive_accel = 7.0f;
    p.wall_predictive_accel = 2.0f;
    *out = p;
}

extern "C" void ages_nav_epic_avoid_params_validate(ages_nav_avoid_params* io)
{
    // NaN falls to the lower bound.
    const auto bound = [](float& v, float lo, float hi) { v = !(v > lo) ? lo : (v > hi ? hi : v); };
    ages_nav_avoid_params& p = *io;
    bound(p.detection_distance_m, 0.0f, 1000.0f);
    bound(p.start_of_path_s, kSmall, 60.0f);
    bound(p.end_of_path_s, kSmall, 60.0f);
    bound(p.start_of_path_scale, 0.0f, 1.0f);
    bound(p.end_of_path_scale, 0.0f, 1.0f);
    bound(p.standing_scale, 0.0f, 1.0f);
    bound(p.static_clearance_scale, 0.0f, 1.0f);
    bound(p.separation_radius_scale, 0.0f, 10.0f);
    bound(p.separation_accel, 0.0f, 1000.0f);
    bound(p.separation_distance_m, kSmall, 100.0f);
    bound(p.wall_separation_accel, 0.0f, 1000.0f);
    bound(p.wall_separation_distance_m, kSmall, 100.0f);
    bound(p.wall_behind_scale, kSmall, 10.0f);
    bound(p.predictive_time_s, kSmall, 60.0f);
    bound(p.wall_predictive_time_s, kSmall, 60.0f);
    bound(p.predictive_radius_scale, 0.0f, 10.0f);
    bound(p.predictive_distance_m, kSmall, 100.0f);
    bound(p.wall_predictive_distance_m, kSmall, 100.0f);
    bound(p.predictive_accel, 0.0f, 1000.0f);
    bound(p.wall_predictive_accel, 0.0f, 1000.0f);
}

// `params` must have passed ages_nav_epic_avoid_params_validate.
extern "C" void ages_nav_epic_avoid(const ages_nav_epic_space* space, const ages_nav_avoid_params* params,
                                    const ages_nav_epic_avoid_input* in, ages_nav_epic_avoid_output* out)
{
    const ages_nav_avoid_params& p = *params;
    const ages_vec3 up = space->up;
    const float u = 1.0f / space->meters_per_unit;  // host units per metre
    const float radius = in->radius;
    const float dt = in->dt;
    const ages_vec3 position = in->position;
    const ages_vec3 velocity = flatten(in->velocity, up);

    const float separation_accel = p.separation_accel * u;
    const float separation_distance = p.separation_distance_m * u;
    const float wall_separation_accel = p.wall_separation_accel * u;
    const float wall_separation_distance = p.wall_separation_distance_m * u;
    const float predictive_distance = p.predictive_distance_m * u;
    const float wall_predictive_distance = p.wall_predictive_distance_m * u;
    const float predictive_accel = p.predictive_accel * u;
    const float wall_predictive_accel = p.wall_predictive_accel * u;
    const float inv_predictive_time = 1.0f / p.predictive_time_s;
    const float inv_wall_predictive_time = 1.0f / p.wall_predictive_time_s;

    // Avoidance is subdued just after starting and just before arriving.
    const float start_fade = clampf(in->time_since_move_start / p.start_of_path_s, 0.0f, 1.0f);
    float end_fade = 1.0f;
    if (in->stop_at_goal) {
        const float approach = maxf(0.01f * u, p.end_of_path_s * in->desired_speed);
        end_fade = clampf(in->distance_to_goal / approach, 0.0f, 1.0f);
    }
    const float start_scaling = p.start_of_path_scale + (1.0f - p.start_of_path_scale) * start_fade;
    const float end_scaling = p.end_of_path_scale + (1.0f - p.end_of_path_scale) * end_fade;

    ages_vec3 steer = in->steer_accel;
    const uint32_t edge_count =
        in->edge_count < AGES_NAV_MAX_WALL_EDGES ? in->edge_count : AGES_NAV_MAX_WALL_EDGES;

    // ---- walls ---------------------------------------------------------------
    ages_vec3 wall_separation = v3(0.0f, 0.0f, 0.0f);
    {
        const float extruded = in->edges_extruded ? radius : 0.0f;
        const float separation_radius = radius * p.separation_radius_scale - extruded;
        const float predictive_radius = radius * p.predictive_radius_scale - extruded;
        const float disc_radius = in->edges_extruded ? 0.0f : radius;
        const float valid_behind = p.wall_behind_scale * radius;
        const ages_vec3 desired_accel = clamp_length(steer, in->max_accel);
        const ages_vec3 desired_velocity =
            clamp_length(add(velocity, scale(desired_accel, dt)), in->max_speed);

        for (uint32_t i = 0; i < edge_count; ++i) {
            const ages_nav_epic_edge& edge = in->edges[i];
            const ages_vec3 span = sub(edge.end, edge.start);
            const float edge_length = length(span);
            const ages_vec3 dir = normalize(span);
            const ages_vec3 rel = sub(position, edge.start);
            const float along = dot(dir, rel);
            const float away = dot(edge.inward, rel);
            const bool behind = away < 0.0f;
            const bool beside = along >= 0.0f && along <= edge_length;

            if (!behind) {
                // Predictive force.
                const ages_vec3 flat_position = flatten(position, up);
                const ages_vec3 flat_start = flatten(edge.start, up);
                const ages_vec3 flat_end = flatten(edge.end, up);
                const float cpa = time_to_segment(flat_position, flatten(desired_velocity, up), disc_radius,
                                                  flat_start, flat_end, p.wall_predictive_time_s);
                const ages_vec3 hit_agent = add(position, scale(desired_velocity, cpa));
                const float edge_t = project_point_segment(flatten(hit_agent, up), flat_start, flat_end);
                const ages_vec3 hit_wall = lerp(edge.start, edge.end, edge_t);
                const ages_vec3 rel_hit = flatten(sub(hit_agent, hit_wall), up);
                const float dist = length(rel_hit);
                const ages_vec3 normal = dist > kSmall ? scale(rel_hit, 1.0f / dist) : edge.inward;
                const float penetration = (predictive_radius + wall_predictive_distance) - dist;
                const float mag = square(clampf(penetration / wall_predictive_distance, 0.0f, 1.0f));
                const float mag_dist = 1.0f + square(1.0f - cpa * inv_wall_predictive_time);
                steer = add(steer, scale(normal, mag * mag_dist * wall_predictive_accel * end_scaling));
            }
            // Separation force, only beside the edge and not too far behind it.
            if (beside && away > -valid_behind) {
                const float penalty = (separation_radius + wall_separation_distance) - away;
                float mag;
                if (away < -0.25f * radius)
                    mag = 10.0f;  // well behind: overrule everything else
                else
                    mag = smooth(clampf(penalty / wall_separation_distance, 0.0f, 1.0f));
                wall_separation = add(wall_separation, scale(edge.inward, wall_separation_accel * mag));
            }
        }
        steer = add(steer, wall_separation);
    }
    const ages_vec3 wall_total = sub(steer, in->steer_accel);

    // ---- other agents ----------------------------------------------------------
    Collider closest[AGES_NAV_EPIC_MAX_COLLIDERS] = {};
    uint32_t collider_count = 0;
    const float detection = p.detection_distance_m * u;
    for (uint32_t i = 0; i < in->neighbour_count; ++i) {
        const ages_nav_epic_neighbour* n = &in->neighbours[i];
        const float dist_sq = distance_sq(position, n->position);
        if (!(dist_sq <= detection * detection)) continue;
        uint32_t at = collider_count;
        while (at > 0 && (dist_sq < closest[at - 1].dist_sq ||
                          (dist_sq == closest[at - 1].dist_sq && n->id < closest[at - 1].n->id)))
            --at;
        if (at >= AGES_NAV_EPIC_MAX_COLLIDERS) continue;
        if (collider_count < AGES_NAV_EPIC_MAX_COLLIDERS) ++collider_count;
        for (uint32_t j = collider_count - 1; j > at; --j) closest[j] = closest[j - 1];
        closest[at].n = n;
        closest[at].dist_sq = dist_sq;
    }

    const float separation_radius = radius * p.separation_radius_scale;
    const float predictive_radius = radius * p.predictive_radius_scale;
    const ages_vec3 desired_accel = clamp_length(steer, in->max_accel);
    const ages_vec3 desired_velocity =
        flatten(clamp_length(add(velocity, scale(desired_accel, dt)), in->max_speed), up);

    ages_vec3 separation_total = v3(0.0f, 0.0f, 0.0f);
    ages_vec3 predictive_total = v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < collider_count; ++i) {
        const ages_nav_epic_neighbour& other = *closest[i].n;

        // An agent that will not step aside next to a wall: do not try the gap.
        bool forced = false;
        ages_vec3 forced_normal = v3(0.0f, 0.0f, 0.0f);
        if (!other.can_avoid) {
            const float min_clearance = 2.0f * radius * p.static_clearance_scale;
            float best = -1.0f;
            ages_vec3 best_point = v3(0.0f, 0.0f, 0.0f);
            for (uint32_t e = 0; e < edge_count; ++e) {
                const ages_nav_epic_edge& edge = in->edges[e];
                const float t = project_point_segment(other.position, edge.start, edge.end);
                const ages_vec3 point = lerp(edge.start, edge.end, t);
                const ages_vec3 offset = sub(other.position, point);
                if (dot(offset, edge.inward) < 0.0f) continue;  // behind the edge
                const float len = length(offset);
                if (len - other.radius < min_clearance && len > best) {
                    best = len;
                    best_point = point;
                }
            }
            if (best != -1.0f) {
                forced_normal = normalize(sub(other.position, best_point));
                forced = true;
            }
        }

        const ages_vec3 rel_pos = flatten(sub(position, other.position), up);
        const ages_vec3 rel_vel = sub(desired_velocity, flatten(other.velocity, up));
        const float dist = length(rel_pos);
        const ages_vec3 contact = dist > 0.0f ? scale(rel_pos, 1.0f / dist) : space->forward;
        // The more head-on, the more the forced direction wins.
        const ages_vec3 rel_dir = normalize(rel_vel);
        ages_vec3 separation_normal = contact;
        if (forced)
            separation_normal = normalize(lerp(contact, forced_normal, maxf(0.0f, -dot(contact, rel_dir))));

        const float standing = other.is_moving ? 1.0f : p.standing_scale;

        const float penetration = (separation_radius + other.radius + separation_distance) - dist;
        const float separation_mag = square(clampf(penetration / separation_distance, 0.0f, 1.0f));
        const ages_vec3 separation =
            scale(separation_normal, separation_accel * separation_mag * standing);
        steer = add(steer, separation);
        separation_total = add(separation_total, separation);

        const float cpa =
            time_to_agent(rel_pos, rel_vel, predictive_radius + other.radius, p.predictive_time_s);
        const ages_vec3 future = add(rel_pos, scale(rel_vel, cpa));
        const float future_dist = length(future);
        ages_vec3 avoid_normal = future_dist > kSmall ? scale(future, 1.0f / future_dist) : space->forward;
        if (forced)
            avoid_normal =
                normalize(lerp(avoid_normal, forced_normal, maxf(0.0f, -dot(avoid_normal, rel_dir))));
        const float future_penetration =
            (predictive_radius + other.radius + predictive_distance) - future_dist;
        const float mag = square(clampf(future_penetration / predictive_distance, 0.0f, 1.0f));
        const float mag_time = 1.0f - cpa * inv_predictive_time;
        const ages_vec3 avoid = scale(avoid_normal, mag * mag_time * predictive_accel * standing);
        steer = add(steer, avoid);
        predictive_total = add(predictive_total, avoid);
    }

    // Only the added forces are faded; the steering input is kept whole.
    const float fade = start_scaling * end_scaling;
    const ages_vec3 added = scale(sub(steer, in->steer_accel), fade);
    out->accel = clamp_length(add(in->steer_accel, added), in->max_accel);
    out->wall_accel = scale(wall_total, fade);
    out->separation_accel = scale(separation_total, fade);
    out->predictive_accel = scale(predictive_total, fade);
}
