// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Path following (own code). The reach, overshoot and blocked rules are the port in
// epic/nav_follow_rules.cpp; the rest is ours.
#include <string.h>

#include "nav_follow.hpp"

namespace ages {
namespace nav {

namespace {

constexpr float kOffPathRadii = 4.0f;
constexpr float kOffPathMinM = 2.0f;

ages_vec3 flat(const SpaceMap& s, ages_vec3 v)
{
    return dmath::sub(v, dmath::scale(s.up, dmath::dot(v, s.up)));
}

float flat_distance(const SpaceMap& s, ages_vec3 a, ages_vec3 b) { return dmath::length(flat(s, dmath::sub(b, a))); }

// Parameter in [0, 1] of the point of segment ab nearest to p, on the ground plane.
float project(const SpaceMap& s, ages_vec3 p, ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 ab = flat(s, dmath::sub(b, a));
    const float len_sq = dmath::length_sq(ab);
    if (!(len_sq > 1.0e-12f)) return 1.0f;
    const float t = dmath::dot(flat(s, dmath::sub(p, a)), ab) / len_sq;
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

bool link_entry(const ages_nav_path_point& p)
{
    return (p.flags & AGES_NAV_POINT_LINK_ENTRY) != 0 && p.link.id != AGES_NULL_ID;
}

void reset_block(FollowState* s)
{
    s->block_timer = 0.0f;
    s->sample_count = 0;
    s->sample_next = 0;
}

// True once the last `count` samples all lie within `min_move` of their centre.
bool blocked(FollowState* s, ages_vec3 position, uint32_t count, float min_move)
{
    if (s->sample_next >= count) s->sample_next = 0;
    s->samples[s->sample_next] = position;
    s->sample_next = (s->sample_next + 1) % count;
    if (s->sample_count < count) ++s->sample_count;
    if (s->sample_count < count) return false;
    return ages_nav_epic_is_blocked(s->samples, count, min_move) != 0;
}

void pause_at_link(FollowState* s, const FollowInput& in, FollowOutput* out)
{
    s->status = AGES_NAV_STATUS_PAUSED;
    out->event = AGES_NAV_EVENT_LINK_REACHED;
    out->link = in.path[s->segment].link;
    out->link_start = in.path[s->segment].position;
    out->link_end = in.path[s->segment + 1].position;
    out->target = out->link_start;
    reset_block(s);
}

}  // namespace

void follow_start(FollowState* state, uint32_t point_count)
{
    memset(static_cast<void*>(state), 0, sizeof(*state));
    state->point_count = point_count;
    if (point_count >= 2 && point_count <= AGES_NAV_MAX_PATH_POINTS) {
        state->status = AGES_NAV_STATUS_MOVING;
    } else {
        state->point_count = 0;
        state->result = AGES_NAV_RESULT_INVALID;
    }
}

void follow_update(const SpaceMap& space, FollowState* state, const FollowInput& in, FollowOutput* out)
{
    memset(static_cast<void*>(out), 0, sizeof(*out));
    out->target = in.position;
    if (state->status != AGES_NAV_STATUS_MOVING || state->point_count < 2 ||
        state->segment + 1 >= state->point_count)
        return;
    const ages_nav_path_point* path = in.path;
    const uint32_t last = state->point_count - 1;
    state->time_since_move_start += in.dt;

    // The path may begin on a link.
    if (state->segment == 0 && link_entry(path[0]) &&
        flat_distance(space, in.position, path[0].position) <= in.radius) {
        pause_at_link(state, in, out);
        return;
    }
    // Heights within this of a point count as at it (the agent's height is not a parameter).
    const float metre = space.units_per_meter;
    const float half_height = in.radius * 4.0f > metre ? in.radius * 4.0f : metre;
    // Pass every corner already reached or overshot.
    while (state->segment + 1 < last) {
        const ages_vec3 a = path[state->segment].position;
        const ages_vec3 b = path[state->segment + 1].position;
        const ages_vec3 direction = dmath::normalize(dmath::sub(b, a), space.forward);
        if (!ages_nav_epic_target_reached(&space.up, &b, &direction, &in.position, 0.0f, in.radius, half_height))
            break;
        ++state->segment;
        if (link_entry(path[state->segment])) {
            pause_at_link(state, in, out);
            return;
        }
    }

    const ages_vec3 a = path[state->segment].position;
    const ages_vec3 b = path[state->segment + 1].position;
    float remaining = flat_distance(space, in.position, b);
    for (uint32_t i = state->segment + 1; i < last; ++i)
        remaining += flat_distance(space, path[i].position, path[i + 1].position);
    out->distance_to_goal = remaining;

    if (state->segment + 1 == last) {
        if (ages_nav_epic_has_reached(&space.up, &b, &in.position, in.acceptance_radius, in.radius,
                                      AGES_NAV_EPIC_GOAL_RADIUS_PCT, half_height)) {
            state->status = AGES_NAV_STATUS_IDLE;
            state->result = AGES_NAV_RESULT_SUCCESS;
            out->event = AGES_NAV_EVENT_ARRIVED;
            out->target = b;
            return;
        }
    }

    const float t = project(space, in.position, a, b);
    const ages_vec3 on_path = dmath::lerp(a, b, t);
    const float off_limit = in.radius * kOffPathRadii > kOffPathMinM * space.units_per_meter
                                ? in.radius * kOffPathRadii
                                : kOffPathMinM * space.units_per_meter;
    if (flat_distance(space, in.position, on_path) > off_limit) out->replan = 1;

    const ages_nav_agent_params& p = *in.params;
    if (p.block_check_interval_s > 0.0f) {
        state->block_timer += in.dt;
        if (state->block_timer >= p.block_check_interval_s) {
            state->block_timer = 0.0f;
            uint32_t count = p.block_sample_count > 2 ? uint32_t(p.block_sample_count) : 2u;
            if (count > kMaxBlockSamples) count = kMaxBlockSamples;
            if (blocked(state, in.position, count, p.block_min_move_m * space.units_per_meter)) {
                if (state->block_replans < kMaxBlockReplans) {
                    // Stuck: plan again from here before giving up.
                    ++state->block_replans;
                    reset_block(state);
                    out->replan = 1;
                } else {
                    state->status = AGES_NAV_STATUS_IDLE;
                    state->result = AGES_NAV_RESULT_BLOCKED;
                    out->event = AGES_NAV_EVENT_BLOCKED;
                    return;
                }
            } else if (state->sample_count >= count) {
                state->block_replans = 0;  // it is moving again
            }
        }
    }

    // Look ahead along the path, never past a link entry or the goal.
    ages_vec3 from = on_path;
    float left = in.look_ahead;
    uint32_t i = state->segment;
    for (;;) {
        const ages_vec3 to = path[i + 1].position;
        const float length = flat_distance(space, from, to);
        if (left < length || i + 1 == last || link_entry(path[i + 1])) {
            const float step = length > 1.0e-6f && left < length ? left / length : 1.0f;
            out->target = dmath::lerp(from, to, step);
            out->target_forward = dmath::normalize(flat(space, dmath::sub(to, path[i].position)));
            return;
        }
        left -= length;
        from = to;
        ++i;
    }
}

void follow_finish_link(FollowState* state, uint32_t success)
{
    if (state->status != AGES_NAV_STATUS_PAUSED) return;
    if (!success) {
        follow_abort(state, AGES_NAV_RESULT_ABORTED);
        return;
    }
    ++state->segment;  // past the link segment
    reset_block(state);
    if (state->segment + 1 >= state->point_count) {  // the link ended at the goal
        state->status = AGES_NAV_STATUS_IDLE;
        state->result = AGES_NAV_RESULT_SUCCESS;
    } else {
        state->status = AGES_NAV_STATUS_MOVING;
    }
}

void follow_abort(FollowState* state, int32_t result)
{
    state->status = AGES_NAV_STATUS_IDLE;
    state->result = result;
    state->point_count = 0;
    state->segment = 0;
    reset_block(state);
}

}  // namespace nav
}  // namespace ages
