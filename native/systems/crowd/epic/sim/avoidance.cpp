// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassAvoidanceProcessors.cpp
// Original: Engine/Plugins/AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationProcessors.cpp (lane edges)
// Original: Engine/Plugins/AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationFragments.cpp (width of adjacent lanes)
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Public/MassNavigationUtils.h (miter normal)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed; "Z = 0" becomes projection onto the ground
// plane; neighbours come from the frame snapshot; lane-edge segments are built
// from the lane the agent walks; no debug drawing, pill colliders or ignore
// lists; the forced normal for obstacles in narrow places and the opt-in guard
// against being pushed backwards are left out.

#include "epic/sim/steer.h"

namespace ages {
namespace crowd {

namespace {

constexpr uint32_t kMaxColliders = 6;

struct Edge {
    ages_vec3 start, end;
};

float smooth(float x) { return x * x * (3.0f - 2.0f * x); }

// Time of closest approach of two moving discs, within [0, horizon].
float approach_time(const ages_vec3& rel_pos, const ages_vec3& rel_vel, float radius, float horizon)
{
    const float a = dm::dot(rel_vel, rel_vel);
    const float inv_2a = a > 1e-8f ? 1.0f / (2.0f * a) : 0.0f;
    const float b = minf(0.0f, 2.0f * dm::dot(rel_vel, rel_pos));
    const float c = dm::dot(rel_pos, rel_pos) - radius * radius;
    const float root = dm::sqrt(maxf(0.0f, b * b - 4.0f * a * c));
    return clampf((-b - root) * inv_2a, 0.0f, horizon);
}

// The same for a disc against a segment (everything already in the plane).
float approach_time_segment(const ages_vec3& pos, const ages_vec3& vel, float radius, const Edge& edge,
                            float horizon)
{
    const ages_vec3 seg = dm::sub(edge.end, edge.start);
    const ages_vec3 rel = dm::sub(pos, edge.start);
    const float vel_sq = dm::dot(vel, vel);
    const float seg_sq = dm::dot(seg, seg);
    const float seg_vel = dm::dot(seg, vel);
    const float seg_rel = dm::dot(seg, rel);
    const float vel_rel = dm::dot(vel, rel);
    const float rel_sq = dm::dot(rel, rel);
    const float a = seg_sq * vel_sq - seg_vel * seg_vel;
    const float b = seg_sq * vel_rel - seg_rel * seg_vel;
    const float c = seg_sq * rel_sq - seg_rel * seg_rel - radius * radius * seg_sq;
    const float h = maxf(0.0f, b * b - a * c);
    const float t = __builtin_fabsf(a) > 1e-8f ? (-b - dm::sqrt(h)) / a : 0.0f;
    const float y = seg_rel + t * seg_vel;
    if (y > 0.0f && y < seg_sq) return clampf(t, 0.0f, horizon);
    const ages_vec3 cap = y <= 0.0f ? rel : dm::sub(pos, edge.end);
    const float cb = dm::dot(vel, cap);
    const float cc = dm::dot(cap, cap) - radius * radius;
    const float ch = maxf(0.0f, cb * cb - vel_sq * cc);
    const float t1 = vel_sq > 1e-8f ? (-cb - dm::sqrt(ch)) / vel_sq : 0.0f;
    return clampf(t1, 0.0f, horizon);
}

// Left normals of two joined segments, scaled so both offset edges stay parallel to their segments.
ages_vec3 miter_normal(const ages_vec3& a, const ages_vec3& b)
{
    const ages_vec3 mid = dm::scale(dm::add(a, b), 0.5f);
    const float mid_sq = dm::dot(mid, mid);
    return mid_sq > 1e-4f ? dm::scale(mid, minf(1.0f / mid_sq, 20.0f)) : mid;
}

// Where segments a0-a1 and b0-b1 cross, seen in the ground plane.
bool segments_cross(const Frame& f, const ages_vec3& a0, const ages_vec3& a1, const ages_vec3& b0,
                    const ages_vec3& b1, ages_vec3* out)
{
    const ages_vec3 r = flat(f, dm::sub(a1, a0)), s = flat(f, dm::sub(b1, b0)), q = flat(f, dm::sub(b0, a0));
    const ages_vec3 side = left_of(f, r);
    const float denom = dm::dot(side, s);
    const float r_sq = dm::dot(r, r);
    if (!(__builtin_fabsf(denom) > 1e-6f * r_sq) || !(r_sq > 0.0f)) return false;
    const float u = -dm::dot(side, q) / denom;  // along b
    const float t = dm::dot(dm::add(q, dm::scale(s, u)), r) / r_sq;  // along a
    if (u < 0.0f || u > 1.0f || t < 0.0f || t > 1.0f) return false;
    *out = dm::add(a0, dm::scale(dm::sub(a1, a0), t));
    return true;
}

constexpr uint32_t kMaxLaneSegments = 3;
constexpr uint32_t kMaxEdges = 2 * kMaxLaneSegments;

// The borders of the walkable band around the agent, each with the walkable side
// on its left: the current lane segment and its neighbours, mitred, widened by
// the lanes beside this one. Returns the edge count.
uint32_t lane_edges(const World& w, const AgentRow& row, Edge out[kMaxEdges])
{
    const Graph& g = *w.graph;
    const Frame& f = w.frame;
    if (row.lane == AGES_CROWD_NO_LANE) return 0;
    const GraphLane& lane = g.lanes[row.lane];
    if (lane.points_end - lane.points_begin < 2) return 0;

    float left_width = lane.width * 0.5f, right_width = left_width;
    for (uint32_t i = lane.links_begin; i < lane.links_end; ++i) {
        const ages_crowd_link& link = g.links[i];
        if (link.type != AGES_CROWD_LINK_ADJACENT) continue;
        if (link.flags & AGES_CROWD_LINK_LEFT) left_width += g.lanes[link.lane].width;
        else if (link.flags & AGES_CROWD_LINK_RIGHT) right_width += g.lanes[link.lane].width;
    }

    const uint32_t current = lane_segment(g, row.lane, row.distance);
    const uint32_t first = current > lane.points_begin ? current - 1 : current;
    const uint32_t last = current + 2 < lane.points_end ? current + 1 : current;  // last segment
    const uint32_t count = last - first + 2;                                     // points

    ages_vec3 normals[kMaxLaneSegments];
    for (uint32_t i = 0; i + 1 < count; ++i)
        normals[i] = left_of(f, dm::normalize(flat(f, dm::sub(g.points[first + i + 1].position,
                                                                g.points[first + i].position))));
    ages_vec3 left[kMaxLaneSegments + 1], right[kMaxLaneSegments + 1];
    for (uint32_t i = 0; i < count; ++i) {
        const ages_vec3 miter = i == 0 ? normals[0]
                              : (i + 1 == count ? normals[count - 2] : miter_normal(normals[i - 1], normals[i]));
        left[i] = dm::add(g.points[first + i].position, dm::scale(miter, left_width));
        right[i] = dm::sub(g.points[first + i].position, dm::scale(miter, right_width));
    }

    // On a tight bend the first and third edge of a side can cross: cut the loop off.
    uint32_t left_count = count, right_count = count;
    if (count == kMaxLaneSegments + 1) {
        ages_vec3 hit = {};
        if (segments_cross(f, left[0], left[1], left[2], left[3], &hit)) {
            left[1] = hit;
            left[2] = left[3];
            --left_count;
        }
        if (segments_cross(f, right[0], right[1], right[2], right[3], &hit)) {
            right[1] = hit;
            right[2] = right[3];
            --right_count;
        }
    }

    uint32_t n = 0;
    for (uint32_t i = 0; i + 1 < left_count; ++i) out[n++] = { left[i + 1], left[i] };  // reversed: normal points in
    for (uint32_t i = 0; i + 1 < right_count; ++i) out[n++] = { right[i], right[i + 1] };
    return n;
}

}  // namespace

void avoid_moving(const World& w, AgentRow& row, uint32_t slot)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    const ages_crowd_avoidance& p = type.avoidance;
    const MoveTarget& target = row.target;
    const float dt = minf(row.tick_dt, 0.1f);
    const float radius = type.radius;
    const ages_vec3 location = row.position;
    const ages_vec3 velocity = flat(f, row.velocity);
    const ages_vec3 goal_force = row.steering_force;
    ages_vec3 force = goal_force;

    // Avoidance fades in at the start of a path and out towards a stop.
    const float start_fade = p.start_of_path_duration > 0.0f
        ? clampf((float(w.time) - target.action_time) / p.start_of_path_duration, 0.0f, 1.0f) : 1.0f;
    float end_fade = 1.0f;
    if (target.intent_at_goal == AGES_CROWD_ACTION_STAND) {
        const float approach = maxf(cm(f, 1.0f), p.end_of_path_duration * target.desired_speed);
        end_fade = clampf(target.distance_to_goal / approach, 0.0f, 1.0f);
    }
    const float start_scale = p.start_of_path_scale + (1.0f - p.start_of_path_scale) * start_fade;
    const float end_scale = p.end_of_path_scale + (1.0f - p.end_of_path_scale) * end_fade;

    // Lane edges.
    Edge edges[kMaxEdges];
    const uint32_t edge_count = p.edge_predictive_time > 0.0f ? lane_edges(w, row, edges) : 0u;
    if (edge_count > 0) {
        const float separation_radius = radius * p.separation_radius_scale;
        const float predictive_radius = radius * p.predictive_radius_scale;
        const ages_vec3 desired_acc = clamp_length(force, type.max_acceleration);
        const ages_vec3 desired_vel = clamp_length(dm::add(velocity, dm::scale(desired_acc, dt)), type.max_speed);
        for (uint32_t e = 0; e < edge_count; ++e) {
            const Edge& edge = edges[e];
            const ages_vec3 diff = dm::sub(edge.end, edge.start);
            const float length = dm::length(diff);
            if (!(length > 0.0f)) continue;
            const ages_vec3 dir = dm::scale(diff, 1.0f / length);
            const ages_vec3 normal = dm::normalize(left_of(f, dir));
            const ages_vec3 to_agent = dm::sub(location, edge.start);
            const float along = dm::dot(dir, to_agent);
            const float away = dm::dot(normal, to_agent);

            if (away >= 0.0f) {  // predictive: not once behind the edge
                const float cpa = approach_time_segment(flat(f, location), desired_vel, radius,
                                                        { flat(f, edge.start), flat(f, edge.end) },
                                                        p.edge_predictive_time);
                const ages_vec3 hit_agent = dm::add(location, dm::scale(desired_vel, cpa));
                const float edge_t =
                    clampf(dm::dot(dm::sub(hit_agent, edge.start), dir) / length, 0.0f, 1.0f);
                const ages_vec3 rel = flat(f, dm::sub(hit_agent, dm::lerp(edge.start, edge.end, edge_t)));
                const float distance = dm::length(rel);
                const ages_vec3 push = distance > cm(f, 0.01f) ? dm::scale(rel, 1.0f / distance) : normal;
                const float pen = predictive_radius + p.edge_predictive_distance - distance;
                float magnitude = 1.0f;
                if (p.edge_predictive_distance > 0.0f) {
                    const float k = clampf(pen / p.edge_predictive_distance, 0.0f, 1.0f);
                    magnitude = k * k;
                }
                const float late = 1.0f - cpa / p.edge_predictive_time;
                force = dm::add(force, dm::scale(push, magnitude * (1.0f + late * late)
                                                           * p.edge_predictive_stiffness * end_scale));
            }
            if (along >= 0.0f && along <= length && away > -p.edge_behind_distance_scale * radius) {
                const float penalty = separation_radius + p.edge_separation_distance - away;
                float magnitude = 1.0f;
                if (away < -0.25f * radius) magnitude = 10.0f;
                else if (p.edge_separation_distance > 0.0f)
                    magnitude = smooth(clampf(penalty / p.edge_separation_distance, 0.0f, 1.0f));
                force = dm::add(force, dm::scale(normal, p.edge_separation_stiffness * magnitude));
            }
        }
    }

    // Other agents and obstacles.
    const float separation_radius = radius * p.separation_radius_scale;
    const float predictive_radius = radius * p.predictive_radius_scale;
    const ages_vec3 desired_acc = clamp_length(force, type.max_acceleration);
    const ages_vec3 desired_vel = clamp_length(dm::add(velocity, dm::scale(desired_acc, dt)), type.max_speed);

    Near closest[kMaxNeighbors];
    const uint32_t count = sim_grid_query(w, location, p.detection_distance, slot, closest);
    for (uint32_t i = 0; i < count && i < kMaxColliders; ++i) {
        const Neighbor& other = w.sim->items[closest[i].item];
        const ages_vec3 rel_pos = flat(f, dm::sub(location, other.position));
        const ages_vec3 rel_vel = dm::sub(desired_vel, other.velocity);
        const float distance = dm::length(rel_pos);
        const ages_vec3 normal = distance > cm(f, 0.01f) ? dm::scale(rel_pos, 1.0f / distance) : f.forward;
        const float standing =
            (other.flags & AGES_CROWD_NEIGHBOR_MOVING) != 0 ? 1.0f : p.standing_obstacle_scale;

        if (p.separation_distance > 0.0f) {
            const float pen = separation_radius + other.radius + p.separation_distance - distance;
            const float k = clampf(pen / p.separation_distance, 0.0f, 1.0f);
            force = dm::add(force, dm::scale(normal, p.separation_stiffness * k * k * standing));
        }
        if (p.predictive_distance > 0.0f && p.predictive_time > 0.0f) {
            const float cpa = approach_time(rel_pos, rel_vel, predictive_radius + other.radius, p.predictive_time);
            const ages_vec3 future = dm::add(rel_pos, dm::scale(rel_vel, cpa));
            const float future_distance = dm::length(future);
            const ages_vec3 push =
                future_distance > cm(f, 0.01f) ? dm::scale(future, 1.0f / future_distance) : f.forward;
            const float pen = predictive_radius + other.radius + p.predictive_distance - future_distance;
            const float k = clampf(pen / p.predictive_distance, 0.0f, 1.0f);
            const float urgency = 1.0f - cpa / p.predictive_time;
            force = dm::add(force, dm::scale(push, k * k * urgency * p.predictive_stiffness * standing));
        }
    }

    const ages_vec3 avoidance = dm::scale(dm::sub(force, goal_force), start_scale * end_scale);
    row.avoidance_force = avoidance;
    row.steering_force = clamp_length(dm::add(goal_force, avoidance), type.max_acceleration);
}

// Moves the ghost of a standing agent away from its neighbours.
void avoid_standing(const World& w, AgentRow& row, uint32_t slot)
{
    const Frame& f = w.frame;
    const ages_crowd_agent_type& type = type_of(w, row);
    const ages_crowd_standing& p = type.standing;
    const float dt = minf(row.tick_dt, 0.1f);
    if (!(p.reaction_time > 0.0f) || !(p.separation_distance > 0.0f)) return;

    const ages_vec3 center = row.target.center;
    const ages_vec3 delta = flat(f, dm::sub(center, row.ghost_position));
    const float distance = dm::length(delta);
    ages_vec3 desired = {};
    if (distance > cm(f, 1.0f)) {
        const float fade = clampf(distance / maxf(cm(f, 0.01f), p.slowdown_radius), 0.0f, 1.0f);
        desired = dm::scale(delta, p.max_speed * fade / distance);
    }
    ages_vec3 force = dm::scale(dm::sub(desired, row.ghost_velocity), 1.0f / p.reaction_time);

    const float moving_distance = p.separation_distance * p.moving_avoidance_scale;
    const float moving_stiffness = p.separation_stiffness * p.moving_avoidance_scale;
    const float ghost_radius = type.radius * p.separation_radius_scale;

    Near closest[kMaxNeighbors];
    const uint32_t count = sim_grid_query(w, row.position, p.detection_distance, slot, closest);
    for (uint32_t i = 0; i < count && i < kMaxColliders; ++i) {
        const Neighbor& other = w.sim->items[closest[i].item];
        const float total = ghost_radius + other.radius;
        ages_vec3 rel;
        float gap, stiffness;
        if ((other.flags & AGES_CROWD_NEIGHBOR_GHOST) != 0) {
            const float fade = p.max_deviation > 0.0f
                ? clampf(dm::distance(other.ghost, other.center) / p.max_deviation, 0.0f, 1.0f) : 1.0f;
            rel = flat(f, dm::sub(row.ghost_position, other.ghost));
            gap = p.separation_distance;
            stiffness = p.separation_stiffness + (moving_stiffness - p.separation_stiffness) * fade;
        } else {
            const ages_vec3 to_other = dm::normalize(dm::sub(other.position, row.ghost_position));
            const float ahead = maxf(0.0f, dm::dot(row.target.forward, to_other));
            const float scale = p.moving_directional_scale + (1.0f - p.moving_directional_scale) * ahead * ahead;
            // A moving neighbour takes up extra space in front of itself.
            const ages_vec3 tip = dm::add(
                other.position, dm::scale(other.forward, other.radius * p.moving_personal_space_scale * scale));
            const ages_vec3 seg = dm::sub(tip, other.position);
            const float seg_sq = dm::length_sq(seg);
            const float t = seg_sq > 0.0f
                ? clampf(dm::dot(dm::sub(row.ghost_position, other.position), seg) / seg_sq, 0.0f, 1.0f) : 0.0f;
            rel = flat(f, dm::sub(row.ghost_position, dm::add(other.position, dm::scale(seg, t))));
            gap = moving_distance;
            stiffness = moving_stiffness;
        }
        const float separation = dm::length(rel);
        const ages_vec3 normal = separation > cm(f, 0.01f) ? dm::scale(rel, 1.0f / separation) : f.forward;
        const float k = smooth(clampf((total + gap - separation) / gap, 0.0f, 1.0f));
        force = dm::add(force, dm::scale(normal, stiffness * k));
    }

    force = clamp_length(flat(f, force), p.max_acceleration);
    row.ghost_velocity = flat(f, dm::add(row.ghost_velocity, dm::scale(force, dt)));
    if (p.velocity_damping_time > 0.0f) {
        const float a = dt / p.velocity_damping_time;
        row.ghost_velocity = dm::scale(row.ghost_velocity, 1.0f / (1.0f + a + 0.48f * a * a + 0.235f * a * a * a));
    }
    row.ghost_position = dm::add(row.ghost_position, dm::scale(row.ghost_velocity, dt));

    const ages_vec3 drift = dm::sub(row.ghost_position, center);
    const float length = dm::length(drift);
    if (length > p.max_deviation && length > 0.0f)
        row.ghost_position = dm::add(center, dm::scale(drift, p.max_deviation / length));
}

}  // namespace crowd
}  // namespace ages
