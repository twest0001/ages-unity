// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationFragments.cpp
// Original: Engine/Plugins/AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationProcessors.cpp
// Original: Engine/Plugins/AI/MassCrowd/Source/MassCrowd/Private/Tasks/MassZoneGraphFindWanderTarget.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed. The three-point cached path is replaced by a
// lane span with a start and an end offset, sampled from the graph each tick;
// the offset clamps and the stop-while-falling-behind rule are kept. Lane
// choice is uniform (density weights are milestone 2), and at a dead end only
// an adjacent lane flagged opposite is taken. Agents stopped by a closed lane
// queue one behind the other (see queue_stop_distance) instead of sharing the
// lane's end point.

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

namespace {

float deflated_half_width(const World& w, const AgentRow& row)
{
    return maxf(0.0f, w.graph->lanes[row.lane].width - type_of(w, row).radius) * 0.5f;
}

// The next lane after this one: an outgoing lane that passes the type's filter,
// preferring open ones; at a dead end, the opposite lane beside this one.
void choose_next(const World& w, AgentRow& row)
{
    const Graph& g = *w.graph;
    const GraphLane& lane = g.lanes[row.lane];
    const ages_crowd_tag_filter& filter = type_of(w, row).lane_filter;
    row.path.next_lane = AGES_CROWD_NO_LANE;
    row.path.next_link = 0;
    for (int pass = 0; pass < 3; ++pass) {
        const uint32_t want = pass < 2 ? AGES_CROWD_LINK_OUTGOING : AGES_CROWD_LINK_ADJACENT;
        uint32_t count = 0;
        uint32_t chosen = AGES_CROWD_NO_LANE;
        for (uint32_t i = lane.links_begin; i < lane.links_end; ++i) {
            const ages_crowd_link& link = g.links[i];
            if (link.type != want || !tags_pass(filter, g.lanes[link.lane].tags)) continue;
            if (pass == 0 && w.lane_closed[link.lane]) continue;
            if (pass == 2 && ((link.flags & AGES_CROWD_LINK_OPPOSITE) == 0 || w.lane_closed[link.lane])) continue;
            // Reservoir choice: every candidate is equally likely.
            if (row.rng.next_below(++count) == 0) chosen = link.lane;
        }
        if (chosen != AGES_CROWD_NO_LANE) {
            row.path.next_lane = chosen;
            row.path.next_link = want;
            return;
        }
    }
}

// Plan from the current distance to the end of the lane (or the goal on it).
void request_path(const World& w, AgentRow& row)
{
    const Graph& g = *w.graph;
    const Frame& f = w.frame;
    const float length = lane_length(g, row.lane);
    float end = length;
    if (row.goal.kind == AGES_CROWD_GOAL_LANE_POINT && row.goal.lane == row.lane && row.goal.distance >= row.distance)
        end = minf(row.goal.distance, length);

    ages_vec3 position = {}, tangent = {};
    lane_sample(g, row.lane, row.distance, &position, &tangent, nullptr);
    const float half = deflated_half_width(w, row);
    const float offset = dm::dot(left_of(f, tangent), dm::sub(row.position, position));
    const float start_offset = clampf(offset, -half, half);

    // A small random drift across the lane, never steeper than 1 in 10.
    const float slope = (end - row.distance) * 0.1f;
    const float drift = clampf((row.rng.next_float() * 2.0f - 1.0f) * half, -slope, slope);

    row.path.points[0].lane_distance = row.distance;
    row.path.points[0].path_distance = start_offset;
    row.path.points[1].lane_distance = end;
    row.path.points[1].path_distance = clampf(start_offset + drift, -half, half);
    row.path.point_count = 2;
    row.path.flags = 0;
    if (end < length) {
        row.path.next_lane = AGES_CROWD_NO_LANE;
        row.path.next_link = 0;
    } else {
        choose_next(w, row);
    }
}

// Where an agent stops in front of a closed lane: the queue slot it holds, or the
// tail of the queue when it has none yet, counted back from the lane's end.
float queue_stop_distance(const World& w, const AgentRow& row, float end)
{
    const uint32_t queued = row.wait_slot >= 0 ? uint32_t(row.wait_slot) : w.sim->wait_count[row.lane];
    return maxf(0.0f, end - float(queued) * kQueueSpacing * type_of(w, row).radius);
}

void begin_action(const World& w, AgentRow& row, uint32_t action)
{
    if (row.target.action == action) return;
    row.target.action = action;
    row.target.action_time = float(w.time);
    ++row.target.action_id;
}

void stand(const World& w, AgentRow& row)
{
    if (row.target.action != AGES_CROWD_ACTION_STAND || row.target.action_id == 0) {
        begin_action(w, row, AGES_CROWD_ACTION_STAND);
        if (row.target.action_id == 0) row.target.action_id = 1;
        row.target.center = row.position;
        row.target.forward = dm::quat_rotate(row.rotation, w.frame.forward);
    }
    row.target.distance_to_goal = 0.0f;
    row.target.intent_at_goal = AGES_CROWD_ACTION_STAND;
    row.target.desired_speed = row.speed;
}

void follow(const World& w, AgentRow& row)
{
    const Graph& g = *w.graph;
    const Frame& f = w.frame;
    row.flags &= ~uint32_t(AGES_CROWD_AGENT_WAITING);
    if (row.lane == AGES_CROWD_NO_LANE || row.goal.kind == AGES_CROWD_GOAL_STAND) {
        stand(w, row);
        return;
    }
    if (row.path.point_count < 2) request_path(w, row);

    const bool falling_behind = (row.steer_flags & 4u) != 0 && row.lod != AGES_CROWD_LOD_OFF;
    const float speed = row.goal.desired_speed > 0.0f ? row.goal.desired_speed : row.speed;
    if (!falling_behind) row.distance += speed * row.tick_dt;

    if (row.path.next_lane != AGES_CROWD_NO_LANE && w.lane_closed[row.path.next_lane]) {
        const float stop = queue_stop_distance(w, row, row.path.points[1].lane_distance);
        if (row.distance >= stop) {
            row.distance = stop;
            row.flags |= AGES_CROWD_AGENT_WAITING;
            stand(w, row);
            choose_next(w, row);  // look again: another way may have opened
            return;
        }
    }

    for (int hop = 0; hop < 8; ++hop) {
        const float end = row.path.points[1].lane_distance;
        if (row.distance < end) break;
        if (row.goal.kind == AGES_CROWD_GOAL_LANE_POINT && row.goal.lane == row.lane
            && end >= minf(row.goal.distance, lane_length(g, row.lane))) {
            row.distance = end;
            row.goal.kind = AGES_CROWD_GOAL_STAND;
            row.flags |= AGES_CROWD_AGENT_ARRIVED;
            row.pending |= AGES_CROWD_PENDING_ARRIVED;
            stand(w, row);
            return;
        }
        if (row.path.next_lane == AGES_CROWD_NO_LANE) {
            row.distance = end;
            row.goal.kind = AGES_CROWD_GOAL_STAND;
            row.pending |= AGES_CROWD_PENDING_GOAL_FAILED;
            stand(w, row);
            return;
        }
        if (w.lane_closed[row.path.next_lane]) {
            row.distance = end;
            row.flags |= AGES_CROWD_AGENT_WAITING;
            stand(w, row);
            // Look again: another way may have opened.
            choose_next(w, row);
            return;
        }
        const float over = row.path.next_link == AGES_CROWD_LINK_ADJACENT ? 0.0f : row.distance - end;
        row.prev_lane = row.lane;
        row.lane = row.path.next_lane;
        row.distance = minf(over, lane_length(g, row.lane));
        row.pending |= AGES_CROWD_PENDING_LANE_CHANGED;
        request_path(w, row);
    }

    const PathPoint& a = row.path.points[0];
    const PathPoint& b = row.path.points[1];
    const float span = b.lane_distance - a.lane_distance;
    const float t = span > 0.0f ? clampf((row.distance - a.lane_distance) / span, 0.0f, 1.0f) : 1.0f;
    const float offset = a.path_distance + (b.path_distance - a.path_distance) * t;
    ages_vec3 position = {}, tangent = {};
    lane_sample(g, row.lane, row.distance, &position, &tangent, nullptr);

    begin_action(w, row, AGES_CROWD_ACTION_MOVE);
    row.target.center = dm::add(position, dm::scale(left_of(f, tangent), offset));
    row.target.forward = dm::normalize(flat(f, tangent), f.forward);
    row.target.distance_to_goal = maxf(0.0f, b.lane_distance - row.distance);
    const bool stops = row.path.next_lane == AGES_CROWD_NO_LANE || w.lane_closed[row.path.next_lane] != 0;
    row.target.intent_at_goal = stops ? AGES_CROWD_ACTION_STAND : AGES_CROWD_ACTION_MOVE;
    row.target.desired_speed = speed;
}

}  // namespace

void sim_follow_range(World& w, uint32_t begin, uint32_t end)
{
    for (uint32_t i = begin; i < end; ++i) {
        AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && row.tick_dt > 0.0f) follow(w, row);
    }
}

}  // namespace crowd
}  // namespace ages
