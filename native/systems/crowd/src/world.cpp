// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Worlds, agents and the frame pipeline: validation and storage. The behaviour
// is in the sim_* functions (crowd_internal.h).

#include <string.h>

#include "crowd_core.h"

namespace ages {
namespace crowd {

namespace {

constexpr uint32_t kDefaultObstacles = 256;
constexpr uint32_t kDefaultEvents = 4096;
constexpr uint32_t kMaxEvents = 1u << 20;
constexpr float kLaneSearchMeters = 20.0f;

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool valid_goal(const Graph& g, const ages_crowd_goal& goal)
{
    if (goal.kind > AGES_CROWD_GOAL_LANE_POINT) return false;
    if (!__builtin_isfinite(goal.desired_speed) || goal.desired_speed < 0.0f) return false;
    if (goal.kind != AGES_CROWD_GOAL_LANE_POINT) return true;
    return goal.lane < g.lanes.size() && __builtin_isfinite(goal.distance);
}

// The world, if it exists and no frame is open.
ages_result idle_world(ages_plugin_ctx* ctx, ages_crowd_world handle, World** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out = find_world(ctx, handle);
    if (!*out) return AGES_ERR_INVALID_HANDLE;
    return (*out)->phase == AGES_CROWD_PHASE_IDLE ? AGES_OK : AGES_CROWD_ERR_PHASE;
}

ages_result range_world(ages_plugin_ctx* ctx, ages_crowd_world handle, uint32_t phase, uint32_t begin, uint32_t end,
                        World** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out = find_world(ctx, handle);
    if (!*out) return AGES_ERR_INVALID_HANDLE;
    if ((*out)->phase != phase) return AGES_CROWD_ERR_PHASE;
    return begin <= end && end <= (*out)->slot_count ? AGES_OK : AGES_ERR_INVALID_ARG;
}

bool live(const World& w, ages_crowd_agent agent) { return w.agents.valid(agent.id); }

}  // namespace

World* find_world(ages_plugin_ctx* ctx, ages_crowd_world handle)
{
    if (!ctx->world_pool.valid(handle.id)) return nullptr;
    const uint32_t slot = HandlePool::index(handle.id);
    return slot < ctx->worlds.size() ? ctx->worlds[slot] : nullptr;
}

Graph* find_graph(ages_plugin_ctx* ctx, uint64_t graph_id)
{
    for (uint32_t i = 0; i < ctx->graphs.size(); ++i)
        if (ctx->graphs[i]->id == graph_id) return ctx->graphs[i];
    return nullptr;
}

int32_t find_type(const ages_plugin_ctx* ctx, uint64_t type_id)
{
    for (uint32_t i = 0; i < ctx->types.size(); ++i)
        if (ctx->types[i].live && ctx->types[i].id == type_id) return int32_t(i);
    return -1;
}

World* make_world(ages_plugin_ctx* ctx, Graph* graph, uint64_t seed, uint32_t agent_capacity,
                  uint32_t obstacle_capacity, uint32_t event_capacity, float cell_size)
{
    World* w = ctx->host.create<World>();
    if (!w) return nullptr;
    const ages_space& space = ctx->host.space();
    w->host = ctx->host;
    w->graph = graph;
    w->frame.up = space.up;
    w->frame.forward = space.forward;
    w->frame.right = space.right;
    w->frame.units_per_meter = 1.0f / space.meters_per_unit;
    w->frame.handedness = space.handedness;
    w->seed = seed;
    w->types = &ctx->types;
    w->obstacle_capacity = obstacle_capacity;
    w->event_capacity = event_capacity;
    w->cell_size = cell_size;
    w->agents.init(ctx->host, agent_capacity, false);
    w->rows.init(ctx->host);
    w->obstacles.init(ctx->host);
    w->viewers.init(ctx->host);
    w->events.init(ctx->host);
    w->lane_closed.init(ctx->host);
    sim_default_lod_params(space, &w->lod);
    ++graph->users;
    if (!w->rows.resize(agent_capacity) || !w->lane_closed.resize(graph->lanes.size())
        || !w->obstacles.reserve(obstacle_capacity) || !w->events.reserve(event_capacity)
        || !w->viewers.reserve(AGES_CROWD_MAX_VIEWERS) || !sim_world_create(*w)) {
        free_world(ctx, w);
        return nullptr;
    }
    return w;
}

void free_world(ages_plugin_ctx* ctx, World* w)
{
    if (!w) return;
    for (uint32_t s = 0; s < w->rows.size(); ++s) {
        const AgentRow& row = w->rows[s];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) != 0 && row.type_index < ctx->types.size()
            && ctx->types[row.type_index].users > 0)
            --ctx->types[row.type_index].users;
    }
    if (w->sim) sim_world_destroy(*w);
    if (w->graph->users > 0) --w->graph->users;
    ctx->host.destroy(w);
}

void clear_worlds(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) free_world(ctx, ctx->worlds[i]);
    ctx->worlds.clear();
    ctx->world_pool.clear();
}

namespace api {

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_crowd_world_desc* desc, ages_crowd_world* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || desc->agent_capacity == 0 || desc->agent_capacity > AGES_CROWD_MAX_AGENTS
        || desc->obstacle_capacity > AGES_CROWD_MAX_OBSTACLES || desc->event_capacity > kMaxEvents
        || !__builtin_isfinite(desc->cell_size) || desc->cell_size < 0.0f)
        return AGES_ERR_INVALID_ARG;
    Graph* graph = find_graph(ctx, desc->graph_id);
    if (!graph) return AGES_ERR_NOT_FOUND;
    World* w = make_world(ctx, graph, desc->seed, desc->agent_capacity,
                          desc->obstacle_capacity ? desc->obstacle_capacity : kDefaultObstacles,
                          desc->event_capacity ? desc->event_capacity : kDefaultEvents, desc->cell_size);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->world_pool.alloc();
    if (id == AGES_NULL_ID
        || (HandlePool::index(id) >= ctx->worlds.size() && !ctx->worlds.resize(HandlePool::index(id) + 1))) {
        if (id != AGES_NULL_ID) ctx->world_pool.free(id);
        free_world(ctx, w);
        return id == AGES_NULL_ID ? AGES_ERR_STATE : AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->worlds[HandlePool::index(id)] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_crowd_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    free_world(ctx, w);
    ctx->worlds[HandlePool::index(world.id)] = nullptr;
    ctx->world_pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL world_set_lod_params(ages_plugin_ctx* ctx, ages_crowd_world world,
                                           const ages_crowd_lod_params* params)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (!params || params->size < sizeof(*params) || !sim_lod_params_valid(*params)) return AGES_ERR_INVALID_ARG;
    w->lod = *params;
    w->lod.size = sizeof(w->lod);
    w->lod.version = AGES_CROWD_LOD_PARAMS_VERSION;
    return AGES_OK;
}

ages_result AGES_CALL agents_create(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_agent_desc* descs,
                                    uint32_t count, ages_crowd_agent* out)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count == 0) return AGES_OK;
    if (!descs || !out) return AGES_ERR_INVALID_ARG;
    if (count > w->rows.size() - w->agents.size()) return AGES_ERR_STATE;
    const Graph& g = *w->graph;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_crowd_agent_desc& d = descs[i];
        if (find_type(ctx, d.type_id) < 0) return AGES_ERR_NOT_FOUND;
        if (!finite3(d.position) || !__builtin_isfinite(d.distance) || !valid_goal(g, d.goal)
            || (d.lane != AGES_CROWD_NO_LANE && d.lane >= g.lanes.size()))
            return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t id = w->agents.alloc();
        if (id == AGES_NULL_ID) {  // out of memory: undo
            for (uint32_t k = 0; k < i; ++k) agents_destroy(ctx, world, &out[k], 1);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        const uint32_t slot = HandlePool::index(id);
        const int32_t type = find_type(ctx, descs[i].type_id);
        AgentRow& row = w->rows[slot];
        memset(static_cast<void*>(&row), 0, sizeof(row));
        row.user = descs[i].user;
        row.type_id = descs[i].type_id;
        row.type_index = uint32_t(type);
        row.flags = AGES_CROWD_AGENT_ALIVE;
        ++ctx->types[uint32_t(type)].users;

        ages_crowd_agent_desc d = descs[i];
        if (d.lane == AGES_CROWD_NO_LANE) {
            ages_crowd_lane_location at;
            if (graph_nearest(g, d.position, kLaneSearchMeters * w->frame.units_per_meter,
                              &ctx->types[uint32_t(type)].desc.lane_filter, &at)) {
                d.lane = at.lane;
                d.distance = at.distance;
            }
        } else {
            const float length = lane_length(g, d.lane);
            d.distance = !(d.distance > 0.0f) ? 0.0f : (d.distance > length ? length : d.distance);
            lane_sample(g, d.lane, d.distance, &d.position, nullptr, nullptr);
        }
        sim_agent_init(*w, slot, d);
        out[i].id = id;
    }
    return AGES_OK;
}

ages_result AGES_CALL agents_destroy(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_agent* agents,
                                     uint32_t count)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count && !agents) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!live(*w, agents[i])) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const uint32_t slot = HandlePool::index(agents[i].id);
        sim_agent_remove(*w, slot);
        AgentRow& row = w->rows[slot];
        if (row.type_index < ctx->types.size() && ctx->types[row.type_index].users > 0)
            --ctx->types[row.type_index].users;
        memset(static_cast<void*>(&row), 0, sizeof(row));
        w->agents.free(agents[i].id);
    }
    return first;
}

ages_result AGES_CALL agents_set_goal(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_agent* agents,
                                      const ages_crowd_goal* goals, uint32_t count)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count && (!agents || !goals)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result e = AGES_OK;
        if (!live(*w, agents[i])) e = AGES_ERR_INVALID_HANDLE;
        else if (!valid_goal(*w->graph, goals[i])) e = AGES_ERR_INVALID_ARG;
        else sim_agent_set_goal(*w, HandlePool::index(agents[i].id), goals[i]);
        if (first == AGES_OK) first = e;
    }
    return first;
}

ages_result AGES_CALL agents_teleport(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_agent* agents,
                                      const ages_vec3* positions, uint32_t count)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count && (!agents || !positions)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result e = AGES_OK;
        if (!live(*w, agents[i])) e = AGES_ERR_INVALID_HANDLE;
        else if (!finite3(positions[i])) e = AGES_ERR_INVALID_ARG;
        else sim_agent_teleport(*w, HandlePool::index(agents[i].id), positions[i]);
        if (first == AGES_OK) first = e;
    }
    return first;
}

ages_result AGES_CALL agents_get(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_agent* agents,
                                 uint32_t count, ages_crowd_agent_state* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (count && (!agents || !out)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        ages_crowd_agent_state& s = out[i];
        s = {};
        s.agent = agents[i];
        if (!live(*w, agents[i])) continue;
        const uint32_t slot = HandlePool::index(agents[i].id);
        const AgentRow& row = w->rows[slot];
        s.user = row.user;
        s.slot = slot;
        s.flags = row.flags;
        s.lod = row.lod;
        s.representation = row.representation;
        s.visibility = row.visibility;
        s.lane = row.lane;
        s.distance = row.distance;
        s.speed = dmath::length(row.velocity);
        s.position = row.position;
        s.velocity = row.velocity;
        s.rotation = row.rotation;
    }
    return AGES_OK;
}

ages_result AGES_CALL obstacles_set(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_obstacle* obstacles,
                                    uint32_t count)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count && !obstacles) return AGES_ERR_INVALID_ARG;
    if (count > w->obstacle_capacity) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_crowd_obstacle& o = obstacles[i];
        if (!finite3(o.position) || !finite3(o.velocity) || !__builtin_isfinite(o.radius) || o.radius < 0.0f)
            return AGES_ERR_INVALID_ARG;
    }
    if (!w->obstacles.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        w->obstacles[i] = obstacles[i];
        w->obstacles[i]._pad0 = 0;
    }
    return AGES_OK;
}

ages_result AGES_CALL lanes_set_open(ages_plugin_ctx* ctx, ages_crowd_world world, const uint32_t* lanes,
                                     uint32_t count, uint32_t open)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (count && !lanes) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (lanes[i] >= w->graph->lanes.size()) return AGES_ERR_INVALID_ARG;
    return sim_lanes_set_open(*w, lanes, count, open);
}

ages_result AGES_CALL disturbance_add(ages_plugin_ctx* ctx, ages_crowd_world world, const ages_crowd_disturbance* d)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (!d || !finite3(d->position) || !__builtin_isfinite(d->radius) || !(d->radius > 0.0f)
        || !__builtin_isfinite(d->duration) || !(d->duration > 0.0f))
        return AGES_ERR_INVALID_ARG;
    return sim_disturbance_add(*w, *d);
}

ages_result AGES_CALL step_begin(ages_plugin_ctx* ctx, ages_crowd_world world, float dt,
                                 const ages_crowd_viewer* viewers, uint32_t viewer_count, uint32_t* out_slot_count)
{
    World* w = nullptr;
    ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (!out_slot_count || !__builtin_isfinite(dt) || dt < 0.0f || viewer_count > AGES_CROWD_MAX_VIEWERS
        || (viewer_count && !viewers))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < viewer_count; ++i) {
        const ages_crowd_viewer& v = viewers[i];
        if (!finite3(v.position) || !finite3(v.forward) || !finite3(v.up) || !__builtin_isfinite(v.half_fov_x)
            || !__builtin_isfinite(v.half_fov_y) || !__builtin_isfinite(v.far_distance))
            return AGES_ERR_INVALID_ARG;
    }
    if (!w->viewers.resize(viewer_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < viewer_count; ++i) w->viewers[i] = viewers[i];
    w->dt = dt;
    w->time += double(dt);
    w->slot_count = w->agents.slot_count();
    r = sim_step_begin(*w);
    if (r != AGES_OK) return r;
    w->phase = AGES_CROWD_PHASE_BEGUN;
    *out_slot_count = w->slot_count;
    return AGES_OK;
}

ages_result AGES_CALL lod_range(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_BEGUN, begin, end, &w);
    if (r == AGES_OK) sim_lod_range(*w, begin, end);
    return r;
}

ages_result AGES_CALL lod_commit(ages_plugin_ctx* ctx, ages_crowd_world world)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_BEGUN, 0, 0, &w);
    if (r != AGES_OK) return r;
    sim_lod_commit(*w);
    w->phase = AGES_CROWD_PHASE_COMMITTED;
    return AGES_OK;
}

ages_result AGES_CALL follow_range(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_COMMITTED, begin, end, &w);
    if (r == AGES_OK) sim_follow_range(*w, begin, end);
    return r;
}

ages_result AGES_CALL steer_range(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_COMMITTED, begin, end, &w);
    if (r == AGES_OK) sim_steer_range(*w, begin, end);
    return r;
}

ages_result AGES_CALL move_range(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_COMMITTED, begin, end, &w);
    if (r == AGES_OK) sim_move_range(*w, begin, end);
    return r;
}

ages_result AGES_CALL step_end(ages_plugin_ctx* ctx, ages_crowd_world world)
{
    World* w = nullptr;
    const ages_result r = range_world(ctx, world, AGES_CROWD_PHASE_COMMITTED, 0, 0, &w);
    if (r != AGES_OK) return r;
    sim_step_end(*w);
    w->phase = AGES_CROWD_PHASE_IDLE;
    return AGES_OK;
}

ages_result AGES_CALL step(ages_plugin_ctx* ctx, ages_crowd_world world, float dt, const ages_crowd_viewer* viewers,
                           uint32_t viewer_count)
{
    uint32_t n = 0;
    ages_result r = step_begin(ctx, world, dt, viewers, viewer_count, &n);
    if (r != AGES_OK) return r;
    if ((r = lod_range(ctx, world, 0, n)) != AGES_OK) return r;
    if ((r = lod_commit(ctx, world)) != AGES_OK) return r;
    if ((r = follow_range(ctx, world, 0, n)) != AGES_OK) return r;
    if ((r = steer_range(ctx, world, 0, n)) != AGES_OK) return r;
    if ((r = move_range(ctx, world, 0, n)) != AGES_OK) return r;
    return step_end(ctx, world);
}

ages_result AGES_CALL write_poses_range(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end,
                                        const ages_view* transforms, const ages_view* infos)
{
    if (!ctx || !transforms) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->phase == AGES_CROWD_PHASE_BEGUN) return AGES_CROWD_ERR_PHASE;
    if (begin > end || end > w->rows.size()) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    if (!transforms->data || transforms->count < end || transforms->stride < sizeof(ages_transform))
        return AGES_ERR_INVALID_ARG;
    if (infos && (!infos->data || infos->count < end || infos->stride < sizeof(ages_crowd_slot_info)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        const AgentRow& row = w->rows[i];
        const bool alive = (row.flags & AGES_CROWD_AGENT_ALIVE) != 0;
        ages_transform t = {};
        t.rot = alive ? row.rotation : dmath::quat_identity();
        t.pos = row.position;  // zero for empty slots
        t.scale = { 1.0f, 1.0f, 1.0f };
        memcpy(static_cast<uint8_t*>(transforms->data) + uint64_t(i) * transforms->stride, &t, sizeof(t));
        if (infos) {
            ages_crowd_slot_info info = {};
            if (alive) {
                info.flags = row.flags;
                info.lod = row.lod;
                info.representation = row.representation;
                info.generation = HandlePool::generation(w->agents.id_of_index(i));
            }
            memcpy(static_cast<uint8_t*>(infos->data) + uint64_t(i) * infos->stride, &info, sizeof(info));
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_crowd_world world, ages_crowd_event* out,
                                   uint32_t capacity, uint32_t* out_count)
{
    World* w = nullptr;
    const ages_result r = idle_world(ctx, world, &w);
    if (r != AGES_OK) return r;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const uint32_t size = w->events.size();
    const uint32_t n = size < capacity ? size : capacity;
    *out_count = n;
    if (n == 0) return AGES_OK;
    memcpy(out, w->events.data(), uint64_t(n) * sizeof(*out));
    memmove(w->events.data(), w->events.data() + n, uint64_t(size - n) * sizeof(*out));
    w->events.resize(size - n);  // shrinking never fails
    return AGES_OK;
}

ages_result AGES_CALL world_stats(ages_plugin_ctx* ctx, ages_crowd_world world, ages_crowd_world_stats* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out = {};
    out->size = sizeof(*out);
    out->version = AGES_CROWD_WORLD_STATS_VERSION;
    out->agents = w->agents.size();
    out->slot_high_water = w->agents.slot_count();
    out->events_dropped = w->events_dropped;
    out->time = w->time;
    for (uint32_t s = 0; s < w->rows.size(); ++s) {
        const AgentRow& row = w->rows[s];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0) continue;
        if (row.flags & AGES_CROWD_AGENT_WAITING) ++out->waiting;
        if (row.lod < 4) ++out->lod_count[row.lod];
        if (row.representation < 4) ++out->representation_count[row.representation];
    }
    return AGES_OK;
}

ages_result AGES_CALL lane_occupancy(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t* out_counts,
                                     uint32_t capacity)
{
    if (!ctx || !out_counts) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (capacity < w->graph->lanes.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    sim_lane_occupancy(*w, out_counts);
    return AGES_OK;
}

ages_result AGES_CALL agent_debug(ages_plugin_ctx* ctx, ages_crowd_world world, ages_crowd_agent agent,
                                  ages_crowd_agent_debug* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w || !live(*w, agent)) return AGES_ERR_INVALID_HANDLE;
    *out = {};
    out->size = sizeof(*out);
    out->version = AGES_CROWD_AGENT_DEBUG_VERSION;
    sim_agent_debug(*w, HandlePool::index(agent.id), out);
    return AGES_OK;
}

}  // namespace api
}  // namespace crowd
}  // namespace ages
