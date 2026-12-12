// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Everything the simulation does outside the RANGE phases: world and agent
// bookkeeping, events and state checks.

#include <stdlib.h>
#include <string.h>

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

namespace {

constexpr float kLaneSearchMeters = 20.0f;

bool finite3(const ages_vec3& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

// Turn the agent to face `dir` on the ground plane.
void face(const Frame& f, AgentRow& row, const ages_vec3& dir)
{
    const float h = dm::atan2(dm::dot(dir, f.right), dm::dot(dir, f.forward));
    row.rotation = dm::quat_axis_angle(f.up, f.handedness == AGES_HANDED_LEFT ? h : -h);
}

// Stop where it is; follow starts again from here.
void settle(const World& w, AgentRow& row)
{
    row.path = {};
    row.path.next_lane = AGES_CROWD_NO_LANE;
    row.velocity = {};
    row.desired_velocity = {};
    row.steering_force = {};
    row.ghost_position = row.position;
    row.ghost_velocity = {};
    row.target.action = AGES_CROWD_ACTION_STAND;
    ++row.target.action_id;
    row.target.action_time = float(w.time);
    row.target.center = row.position;
    row.target.forward = dm::quat_rotate(row.rotation, w.frame.forward);
    row.target.distance_to_goal = 0.0f;
    row.target.desired_speed = row.speed;
}

}  // namespace

bool sim_world_create(World& w)
{
    SimWorld* s = w.host.create<SimWorld>();
    if (!s) return false;
    s->items.init(w.host);
    s->head.init(w.host);
    s->order.init(w.host);
    s->wait_count.init(w.host);
    s->waiters.init(w.host);
    w.sim = s;
    const uint32_t items = w.rows.size() > 0 ? w.rows.size() : 1u;
    return s->items.reserve(items + w.obstacle_capacity) && s->order.reserve(items) && s->waiters.reserve(items)
        && s->wait_count.resize(w.graph->lanes.size());
}

void sim_world_destroy(World& w)
{
    w.host.destroy(w.sim);
    w.sim = nullptr;
}

void sim_agent_init(World& w, uint32_t slot, const ages_crowd_agent_desc& desc)
{
    AgentRow& row = w.rows[slot];
    const ages_crowd_agent_type& type = type_of(w, row);
    row.rng.seed(w.seed ^ (w.agents.id_of_index(slot) * 0x9E3779B97F4A7C15ull));
    row.speed = type.walk_speed;
    if ((type.flags & AGES_CROWD_TYPE_SPEED_VARIANCE) != 0)
        row.speed *= 1.0f + type.speed_variance * (row.rng.next_float() * 2.0f - 1.0f);
    row.position = desc.position;
    row.rotation = dm::quat_identity();
    row.lane = desc.lane;
    row.prev_lane = desc.lane;
    row.distance = desc.distance;
    row.goal = desc.goal;
    row.wait_slot = -1;
    row.representation = type.lod_representation[0];
    if (row.lane == AGES_CROWD_NO_LANE) {
        row.flags |= AGES_CROWD_AGENT_OFF_LANE;
    } else {
        ages_vec3 tangent = {};
        lane_sample(*w.graph, row.lane, row.distance, nullptr, &tangent, nullptr);
        face(w.frame, row, tangent);
    }
    settle(w, row);
}

void sim_agent_remove(World&, uint32_t) {}  // A clears the row; nothing else refers to it

void sim_agent_set_goal(World& w, uint32_t slot, const ages_crowd_goal& goal)
{
    AgentRow& row = w.rows[slot];
    row.goal = goal;
    row.flags &= ~uint32_t(AGES_CROWD_AGENT_ARRIVED);
    row.path.point_count = 0;
}

void sim_agent_teleport(World& w, uint32_t slot, const ages_vec3& position)
{
    AgentRow& row = w.rows[slot];
    row.position = position;
    ages_crowd_lane_location at;
    if (graph_nearest(*w.graph, position, kLaneSearchMeters * w.frame.units_per_meter,
                      &type_of(w, row).lane_filter, &at)) {
        row.lane = at.lane;
        row.distance = at.distance;
        row.flags &= ~uint32_t(AGES_CROWD_AGENT_OFF_LANE);
    } else {
        row.lane = AGES_CROWD_NO_LANE;
        row.distance = 0.0f;
        row.flags |= AGES_CROWD_AGENT_OFF_LANE;
    }
    row.prev_lane = row.lane;
    settle(w, row);
}

ages_result sim_step_begin(World& w)
{
    SimWorld& s = *w.sim;
    for (uint32_t i = 0; i < s.wait_count.size(); ++i) s.wait_count[i] = 0;
    for (uint32_t i = 0; i < w.slot_count; ++i) {
        const AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && row.wait_slot >= 0 && row.lane < s.wait_count.size())
            ++s.wait_count[row.lane];
    }
    return sim_grid_build(w) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

namespace {

int by_queue_order(const void* a, const void* b)
{
    const WaitKey& x = *static_cast<const WaitKey*>(a);
    const WaitKey& y = *static_cast<const WaitKey*>(b);
    if (x.lane != y.lane) return x.lane < y.lane ? -1 : 1;
    if (x.distance != y.distance) return x.distance > y.distance ? -1 : 1;  // front of the queue first
    return x.slot < y.slot ? -1 : (x.slot > y.slot ? 1 : 0);
}

// Waiting agents on a lane take queue slots 0, 1, 2 ... from the lane's end backwards.
void assign_queue_slots(World& w)
{
    SimWorld& s = *w.sim;
    s.waiters.clear();
    for (uint32_t i = 0; i < w.slot_count; ++i) {
        const AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && (row.flags & AGES_CROWD_AGENT_WAITING) != 0
            && row.lane != AGES_CROWD_NO_LANE)
            s.waiters.push({ row.lane, row.distance, i });
    }
    if (s.waiters.size() > 1) qsort(s.waiters.data(), s.waiters.size(), sizeof(WaitKey), by_queue_order);
    uint32_t lane = AGES_CROWD_NO_LANE, index = 0;
    for (uint32_t k = 0; k < s.waiters.size(); ++k) {
        const WaitKey& key = s.waiters[k];
        index = key.lane == lane ? index + 1u : 0u;
        lane = key.lane;
        w.rows[key.slot].wait_slot = int32_t(index);
    }
}

}  // namespace

void sim_step_end(World& w)
{
    for (uint32_t i = 0; i < w.slot_count; ++i) {
        AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0) continue;
        if ((row.pending & AGES_CROWD_PENDING_LANE_CHANGED) != 0
            && (type_of(w, row).flags & AGES_CROWD_TYPE_LANE_EVENTS) != 0)
            world_push_event(w, AGES_CROWD_EVENT_LANE_CHANGED, row.lane, i);
        if ((row.pending & AGES_CROWD_PENDING_ARRIVED) != 0)
            world_push_event(w, AGES_CROWD_EVENT_ARRIVED, row.lane, i);
        if ((row.pending & AGES_CROWD_PENDING_GOAL_FAILED) != 0)
            world_push_event(w, AGES_CROWD_EVENT_GOAL_FAILED, row.lane, i);
        // wait_slot >= 0 means "was waiting"; the queue slots are renumbered below.
        const bool waiting = (row.flags & AGES_CROWD_AGENT_WAITING) != 0;
        if (waiting && row.wait_slot < 0) {
            world_push_event(w, AGES_CROWD_EVENT_WAIT_BEGIN, row.path.next_lane, i);
            row.wait_slot = 0;
        } else if (!waiting && row.wait_slot >= 0) {
            world_push_event(w, AGES_CROWD_EVENT_WAIT_END, row.lane, i);
            row.wait_slot = -1;
        }
        row.pending = 0;
    }
    assign_queue_slots(w);
}

ages_result sim_lanes_set_open(World& w, const uint32_t* lanes, uint32_t count, uint32_t open)
{
    for (uint32_t i = 0; i < count; ++i) w.lane_closed[lanes[i]] = open ? 0 : 1;
    return AGES_OK;
}

ages_result sim_disturbance_add(World&, const ages_crowd_disturbance&) { return AGES_ERR_UNSUPPORTED; }

void sim_lane_occupancy(const World& w, uint32_t* out_counts)
{
    const uint32_t lanes = w.graph->lanes.size();
    for (uint32_t i = 0; i < lanes; ++i) out_counts[i] = 0;
    for (uint32_t s = 0; s < w.rows.size(); ++s) {
        const AgentRow& row = w.rows[s];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && row.lane < lanes) ++out_counts[row.lane];
    }
}

void sim_agent_debug(const World& w, uint32_t slot, ages_crowd_agent_debug* out)
{
    const AgentRow& row = w.rows[slot];
    out->next_lane = row.path.next_lane;
    out->exit_link_type = row.path.next_link;
    out->flags = row.path.flags;
    out->path_point_count = 2;
    out->path_points[0] = row.position;
    out->path_points[1] = row.target.center;
    out->steering_force = row.steering_force;
    out->avoidance_force = row.avoidance_force;
    out->desired_velocity = row.desired_velocity;
}

// The simulation keeps no lane or disturbance state of its own yet.
bool sim_save_lanes(const World&, BlobWriter& out) { return out.ok(); }
ages_result sim_load_lanes(World&, BlobReader& in) { return in.remaining() == 0 ? AGES_OK : AGES_ERR_CORRUPT_DATA; }
bool sim_save_disturbances(const World&, BlobWriter& out) { return out.ok(); }
ages_result sim_load_disturbances(World&, BlobReader&) { return AGES_OK; }

bool sim_row_valid(const World& w, const AgentRow& row)
{
    const uint32_t lanes = w.graph->lanes.size();
    const float scalars[] = { row.distance,          row.speed,
                              row.target.action_time, row.target.distance_to_goal,
                              row.target.desired_speed, row.tracked_target_speed,
                              row.target_cooldown,   row.tick_accumulator,
                              row.tick_dt,           row.viewer_distance_sq,
                              row.rotation.x,        row.rotation.y,
                              row.rotation.z,        row.rotation.w,
                              row.path.points[0].lane_distance, row.path.points[0].path_distance,
                              row.path.points[1].lane_distance, row.path.points[1].path_distance };
    for (float v : scalars)
        if (!__builtin_isfinite(v)) return false;
    return (row.lane == AGES_CROWD_NO_LANE || row.lane < lanes)
        && (row.path.next_lane == AGES_CROWD_NO_LANE || row.path.next_lane < lanes)
        && row.wait_slot >= -1 && row.path.point_count <= 3 && row.lod < AGES_CROWD_LOD_COUNT && row.prev_lod < AGES_CROWD_LOD_COUNT
        && row.representation <= AGES_CROWD_REP_INSTANCE && finite3(row.position) && finite3(row.velocity)
        && finite3(row.desired_velocity) && finite3(row.steering_force) && finite3(row.ghost_position)
        && finite3(row.ghost_velocity) && finite3(row.target.center) && finite3(row.target.forward)
        && finite3(row.path.points[2].position);
}

}  // namespace crowd
}  // namespace ages
