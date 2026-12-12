// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The parallel half of the frame: plan, follow, corridor, steer, avoid. A job
// writes only its own agents' slots. Of other agents it reads only what
// update_begin set (snapshot positions, velocities) and parameters, never their
// follow state, so results do not depend on job size or order. Not compiled.
#include "nav_world.hpp"

namespace ages {
namespace nav {

namespace {

constexpr float kMovingSpeedM = 0.05f;  // a neighbour slower than this counts as standing

ages_vec3 clamp_length(ages_vec3 v, float limit)
{
    const float len_sq = dmath::length_sq(v);
    return len_sq > limit * limit ? dmath::scale(v, limit / dmath::sqrt(len_sq)) : v;
}

void plan(World& w, const SpaceMap& space, Agent& a, ages_nav_agent id, ages_nav_path_point* path, uint32_t worker)
{
    a.bits &= ~kPathPending;
    const uint32_t count = plan_path(w, space, worker, a.position, a.goal, a.params.filter_slot,
                                     a.move_flags & AGES_NAV_MOVE_ALLOW_PARTIAL, path, AGES_NAV_MAX_PATH_POINTS);
    const ages_nav_link none = {AGES_NULL_ID};
    if (count < 2) {
        follow_abort(&a.follow, AGES_NAV_RESULT_INVALID);
        a.bits &= ~kHasMove;
        push_event(a, id, AGES_NAV_EVENT_PATH_FAILED, none, a.position, a.goal, a.params.user_data);
        return;
    }
    // The follower pauses at every flagged entry: only smart links keep flags.
    for (uint32_t i = 0; i < count; ++i) {
        if (!path[i].flags) continue;
        const Link* l = w.link(path[i].link);
        if (!l || !(l->desc.flags & AGES_NAV_LINK_SMART)) path[i].flags = 0;
    }
    follow_start(&a.follow, count);
    ++a.path_revision;
    push_event(a, id, AGES_NAV_EVENT_PATH_FOUND, none, a.position, path[count - 1].position, a.params.user_data);
}

void update_agent(World& w, const SpaceMap& space, uint32_t dense, uint32_t worker)
{
    const ages_nav_agent id = {w.agents.id_at(dense)};
    Agent& a = w.agent_data[w.agents.index_at(dense)];
    const float u = space.units_per_meter;
    const float radius = a.params.radius_m * u;
    const float max_speed = a.params.max_speed_m * u;
    const ages_nav_link none = {AGES_NULL_ID};
    ages_nav_path_point* path = w.path_of(id.id);

    if (a.bits & kPlanNow) plan(w, space, a, id, path, worker);

    a.distance_to_goal = 0.0f;
    if (a.follow.status == AGES_NAV_STATUS_MOVING) {
        FollowInput in = {};
        in.position = a.position;
        in.path = path;
        in.params = &a.params;
        in.radius = radius;
        in.acceptance_radius =
            (a.move_acceptance_m > 0.0f ? a.move_acceptance_m : a.params.acceptance_radius_m) * u;
        in.look_ahead = a.params.look_ahead_s * max_speed;
        in.dt = w.dt;
        FollowOutput out;
        follow_update(space, &a.follow, in, &out);
        a.distance_to_goal = out.distance_to_goal;
        if (out.event == AGES_NAV_EVENT_LINK_REACHED) {
            // update_end grants the link and raises the event.
            a.link = out.link;
            a.link_start = out.link_start;
            a.link_end = out.link_end;
            a.bits |= kLinkWait;
        } else if (out.event) {
            a.bits &= ~kHasMove;
            push_event(a, id, out.event, none, a.position, a.goal, a.params.user_data);
        } else if (out.replan) {
            a.bits |= kPathPending;
            a.follow.status = AGES_NAV_STATUS_WAITING;
        }
    }
    const bool moving = a.follow.status == AGES_NAV_STATUS_MOVING;

    // Steering is the crowd's (update_begin stepped it): its velocity while moving, standing otherwise.
    ages_vec3 velocity = moving ? clamp_length(a.crowd_velocity, max_speed) : ages_vec3{0.0f, 0.0f, 0.0f};
    a.desired_velocity = velocity;
    const float slow = kMovingSpeedM * u;
    if (dmath::length_sq(velocity) > slow * slow) a.facing = dmath::scale(velocity, 1.0f / dmath::sqrt(dmath::length_sq(velocity)));
}

}  // namespace

ages_result update_range(World& w, const SpaceMap& space, uint32_t begin, uint32_t end, uint32_t worker)
{
    if (!w.frame_open) return AGES_ERR_STATE;
    if (begin > end || end > w.agents.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) update_agent(w, space, i, worker);
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
