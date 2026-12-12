// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Agent bookkeeping and the serial halves of the frame. update_range lives with
// the navmesh code.
#include <string.h>

#include "nav_world.hpp"

namespace ages {
namespace nav {

namespace {

constexpr uint32_t kDefaultPathRequests = 64;
constexpr float kMaxFrameDt = 0.25f;

void request_path(Agent& a)
{
    a.bits |= kPathPending;
    a.follow.status = AGES_NAV_STATUS_WAITING;
}

}  // namespace

bool World::init(Host host, const ages_nav_world_desc& desc_in)
{
    desc = desc_in;
    desc.flags = 0;
    desc.settings.flags = 0;
    desc.settings._pad0 = 0;
    agents.init(host, desc.max_agents);
    agent_data.init(host);
    paths.init(host);
    links.init(host, desc.max_links);
    link_data.init(host);
    snapshot.init(host, AGES_MEM_TEMP);
    grid.init(host);
    for (uint32_t i = 0; i < AGES_NAV_MAX_FILTERS; ++i) default_filter(&filters[i]);
    for (uint32_t i = 0; i < AGES_NAV_MAX_AVOID_PROFILES; ++i) ages_nav_epic_avoid_params_default(&avoid[i]);
    // Capacity hints only: arrays also grow on demand.
    return agent_data.reserve(64) && link_data.reserve(16);
}

void push_event(Agent& a, ages_nav_agent id, int32_t type, ages_nav_link link, ages_vec3 pos_a,
                ages_vec3 pos_b, uint64_t user_data)
{
    if (a.event_count >= AGES_NAV_MAX_EVENTS_PER_AGENT) {
        ++a.events_lost;
        return;
    }
    ages_nav_event& e = a.events[a.event_count++];
    e.type = type;
    e.flags = 0;
    e.agent = id;
    e.link = link;
    e.pos_a = pos_a;
    e.pos_b = pos_b;
    e.user_data = user_data;
}

void release_link(World& w, Agent& a)
{
    if (a.bits & kLinkHeld) {
        Link* l = w.link(a.link);
        if (l && l->users) --l->users;
    }
    a.bits &= ~(kLinkHeld | kLinkWait);
    a.link.id = AGES_NULL_ID;
}

ages_result agent_add(World& w, const ages_nav_agent_params* params, const ages_vec3* position,
                      ages_nav_agent* out)
{
    if (!position || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (w.frame_open) return AGES_ERR_STATE;
    const ages_result r = check_agent_params(params);
    if (r != AGES_OK) return r;
    if (!finite(*position)) return AGES_ERR_INVALID_ARG;
    if (w.agents.size() >= w.desc.max_agents) return AGES_ERR_STATE;
    const uint64_t id = w.agents.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    // Checked separately: an earlier failure may have grown only one of the two.
    const uint32_t path_end = (index + 1) * AGES_NAV_MAX_PATH_POINTS;
    if ((index >= w.agent_data.size() && !w.agent_data.resize(index + 1)) ||
        (path_end > w.paths.size() && !w.paths.resize(path_end))) {
        w.agents.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Agent& a = w.agent_data[index];
    memset(&a, 0, sizeof(a));
    a.params = *params;
    a.params.size = sizeof(a.params);
    a.position = *position;
    out->id = id;
    return AGES_OK;
}

ages_result agent_remove(World& w, ages_nav_agent agent)
{
    if (w.frame_open) return AGES_ERR_STATE;
    Agent* a = w.agent(agent);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    release_link(w, *a);
    crowd_remove(w, *a);
    w.agents.free(agent.id);
    return AGES_OK;
}

ages_result agent_set_params(World& w, ages_nav_agent agent, const ages_nav_agent_params* params)
{
    if (w.frame_open) return AGES_ERR_STATE;
    Agent* a = w.agent(agent);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_agent_params(params);
    if (r != AGES_OK) return r;
    const bool filter_changed = params->filter_slot != a->params.filter_slot;
    a->params = *params;
    a->params.size = sizeof(a->params);
    // A held link keeps its traversal; the path is found again after it.
    if (filter_changed && (a->bits & kHasMove) && !(a->bits & kLinkHeld)) {
        release_link(w, *a);
        request_path(*a);
    }
    return AGES_OK;
}

ages_result agents_move(World& w, ages_cview moves)
{
    if (w.frame_open) return AGES_ERR_STATE;
    if (!view_ok<ages_nav_move>(moves.data, moves.count, moves.stride)) return AGES_ERR_INVALID_ARG;
    // All or nothing.
    for (uint64_t i = 0; i < moves.count; ++i) {
        const ages_nav_move m = view_get<ages_nav_move>(moves, i);
        if (!w.agent(m.agent)) return AGES_ERR_INVALID_HANDLE;
        if (!finite(m.goal) || !(m.acceptance_radius_m >= 0.0f && m.acceptance_radius_m <= 100.0f))
            return AGES_ERR_INVALID_ARG;
    }
    for (uint64_t i = 0; i < moves.count; ++i) {
        const ages_nav_move m = view_get<ages_nav_move>(moves, i);
        Agent& a = *w.agent(m.agent);
        release_link(w, a);
        a.goal = m.goal;
        a.move_flags = m.flags;
        a.move_acceptance_m = m.acceptance_radius_m;
        a.bits |= kHasMove;
        a.follow.result = AGES_NAV_RESULT_NONE;
        request_path(a);
    }
    return AGES_OK;
}

ages_result agents_stop(World& w, ages_cview agents)
{
    if (w.frame_open) return AGES_ERR_STATE;
    if (!view_ok<ages_nav_agent>(agents.data, agents.count, agents.stride)) return AGES_ERR_INVALID_ARG;
    for (uint64_t i = 0; i < agents.count; ++i)
        if (!w.agent(view_get<ages_nav_agent>(agents, i))) return AGES_ERR_INVALID_HANDLE;
    for (uint64_t i = 0; i < agents.count; ++i) {
        const ages_nav_agent id = view_get<ages_nav_agent>(agents, i);
        Agent& a = *w.agent(id);
        if (!(a.bits & kHasMove)) continue;
        release_link(w, a);
        a.bits &= ~(kHasMove | kPathPending | kPlanNow);
        follow_abort(&a.follow, AGES_NAV_RESULT_ABORTED);
        const ages_nav_link none = {AGES_NULL_ID};
        push_event(a, id, AGES_NAV_EVENT_ABORTED, none, a.position, a.goal, a.params.user_data);
    }
    return AGES_OK;
}

ages_result agents_finish_link(World& w, ages_nav_agent agent, uint32_t success)
{
    if (w.frame_open) return AGES_ERR_STATE;
    Agent* a = w.agent(agent);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (!(a->bits & kLinkHeld) || a->follow.status != AGES_NAV_STATUS_PAUSED) return AGES_ERR_STATE;
    release_link(w, *a);
    follow_finish_link(&a->follow, success);
    if (!success) {
        a->bits &= ~kHasMove;
        const ages_nav_link none = {AGES_NULL_ID};
        push_event(*a, agent, AGES_NAV_EVENT_ABORTED, none, a->position, a->goal, a->params.user_data);
    }
    return AGES_OK;
}

ages_result update_begin(World& w, const SpaceMap& space, const ages_nav_frame* frame, ages_cview states,
                         uint32_t* out_job_count)
{
    if (!frame || !out_job_count) return AGES_ERR_INVALID_ARG;
    *out_job_count = 0;
    if (frame->size < sizeof(*frame)) return AGES_ERR_INVALID_ARG;
    if (frame->version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!(frame->dt >= 0.0f) || !finite(frame->dt)) return AGES_ERR_INVALID_ARG;
    if (w.frame_open) return AGES_ERR_STATE;
    if (!view_ok<ages_nav_agent_state>(states.data, states.count, states.stride)) return AGES_ERR_INVALID_ARG;
    for (uint64_t i = 0; i < states.count; ++i) {
        const ages_nav_agent_state s = view_get<ages_nav_agent_state>(states, i);
        if (!w.agent(s.agent)) return AGES_ERR_INVALID_HANDLE;
        if (!finite(s.position) || !finite(s.velocity)) return AGES_ERR_INVALID_ARG;
    }
    const uint32_t count = w.agents.size();
    if (!w.snapshot.resize(count)) return AGES_ERR_OUT_OF_MEMORY;

    for (uint64_t i = 0; i < states.count; ++i) {
        const ages_nav_agent_state s = view_get<ages_nav_agent_state>(states, i);
        Agent& a = *w.agent(s.agent);
        a.position = s.position;
        a.velocity = s.velocity;
        if (s.flags & AGES_NAV_STATE_TELEPORTED) {
            a.follow.sample_count = 0;
            a.follow.sample_next = 0;
            a.follow.time_since_move_start = 0.0f;
            release_link(w, a);
            if (a.bits & kHasMove) request_path(a);
        }
    }

    // Neighbour cells are as wide as the longest detection distance in use.
    float detection_m = 1.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const Agent& a = w.agent_data[w.agents.index_at(i)];
        w.snapshot[i] = a.position;
        const float d = w.avoid[a.params.avoid_profile].detection_distance_m;
        if (d > detection_m) detection_m = d;
    }
    if (!w.grid.build(space, w.snapshot.data(), count, detection_m * space.units_per_meter))
        return AGES_ERR_OUT_OF_MEMORY;

    // The path budget goes round the agents so that none waits forever.
    uint32_t budget = frame->max_path_requests ? frame->max_path_requests : kDefaultPathRequests;
    if (count) {
        const uint32_t first = w.plan_cursor % count;
        for (uint32_t n = 0; n < count && budget; ++n) {
            const uint32_t i = (first + n) % count;
            Agent& a = w.agent_data[w.agents.index_at(i)];
            if (!(a.bits & kPathPending)) continue;
            a.bits |= kPlanNow;
            --budget;
            w.plan_cursor = (i + 1) % count;
        }
    }
    w.dt = frame->dt > kMaxFrameDt ? kMaxFrameDt : frame->dt;
    crowd_step(w, space, w.dt);
    w.frame_open = true;
    *out_job_count = count;
    return AGES_OK;
}

ages_result update_end(World& w, ages_view outputs, ages_view events, ages_nav_frame_result* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    if (!w.frame_open) return AGES_ERR_STATE;
    const uint32_t count = w.agents.size();
    if (!view_ok<ages_nav_agent_output>(outputs.data, outputs.count, outputs.stride) ||
        !view_ok<ages_nav_event>(events.data, events.count, events.stride))
        return AGES_ERR_INVALID_ARG;
    if (outputs.count < count) return AGES_ERR_BUFFER_TOO_SMALL;  // the frame stays open

    ages_nav_frame_result result = {};
    result.size = sizeof(result);
    result.version = AGES_NAV_STRUCT_VERSION;
    // Serial, in agent id order: link capacity is granted here.
    for (uint32_t i = 0; i < count; ++i) {
        const ages_nav_agent id = {w.agents.id_at(i)};
        Agent& a = w.agent_data[w.agents.index_at(i)];
        if (a.bits & kLinkWait) {
            Link* l = w.link(a.link);
            if (l && l->enabled && (l->desc.capacity == 0 || l->users < l->desc.capacity)) {
                ++l->users;
                a.bits = (a.bits & ~kLinkWait) | kLinkHeld;
                push_event(a, id, AGES_NAV_EVENT_LINK_REACHED, a.link, a.link_start, a.link_end,
                           l->desc.user_data);
            }
        }
        ages_nav_agent_output o = {};
        o.agent = id;
        o.desired_velocity = a.desired_velocity;
        o.facing = a.facing;
        o.status = a.follow.status;
        o.result = a.follow.result;
        o.distance_to_goal = a.distance_to_goal;
        o.path_revision = a.path_revision;
        o.poly = a.poly;
        o.user_data = a.params.user_data;
        view_put(outputs, i, o);
        for (uint32_t e = 0; e < a.event_count; ++e) {
            if (result.events_written < events.count)
                view_put(events, result.events_written++, a.events[e]);
            else
                ++result.events_dropped;
        }
        result.events_dropped += a.events_lost;
        a.event_count = 0;
        a.events_lost = 0;
        a.bits &= ~kPlanNow;
        if (a.bits & kPathPending) ++result.paths_pending;
    }
    result.outputs_written = count;
    *out = result;
    w.frame_open = false;
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
