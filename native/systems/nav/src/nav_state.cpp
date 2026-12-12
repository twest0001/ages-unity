// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State chunks of one world: NVWD (filters, avoidance profiles, links) and NVAG
// (agents, follow state, paths). The plugin opens and closes the chunks, writes
// the world desc ahead of them, and adds NVTL for tiles. The blob is untrusted:
// everything read here is checked before it is used. Fields are written one by
// one because Agent has padding.
#include <string.h>

#include "nav_world.hpp"

namespace ages {
namespace nav {

namespace {

constexpr uint32_t kSavedBits = kHasMove | kPathPending | kLinkWait | kLinkHeld;

template <class T>
bool read_to(BlobReader& r, T* out)
{
    return r.get(out) == AGES_OK;
}

bool valid_follow(const FollowState& f)
{
    if (f.status < AGES_NAV_STATUS_IDLE || f.status > AGES_NAV_STATUS_MOVING) return false;
    if (f.result < AGES_NAV_RESULT_NONE || f.result > AGES_NAV_RESULT_INVALID) return false;
    if (f.point_count > AGES_NAV_MAX_PATH_POINTS) return false;
    if (f.segment != 0 && f.segment >= f.point_count) return false;
    if (f.sample_count > kMaxBlockSamples || f.sample_next >= kMaxBlockSamples)
        return false;
    for (uint32_t i = 0; i < kMaxBlockSamples; ++i)
        if (!finite(f.samples[i])) return false;
    return finite(f.block_timer) && finite(f.time_since_move_start);
}

}  // namespace

bool save_world_chunk(const World& w, BlobWriter& out)
{
    for (uint32_t i = 0; i < AGES_NAV_MAX_FILTERS; ++i) out.put(w.filters[i]);
    for (uint32_t i = 0; i < AGES_NAV_MAX_AVOID_PROFILES; ++i) out.put(w.avoid[i]);
    out.put(w.plan_cursor);
    if (!w.links.save(out)) return false;
    for (uint32_t i = 0; i < w.links.size(); ++i) {
        const Link& l = w.link_data[w.links.index_at(i)];
        out.put(l.desc);
        out.put(l.enabled);
    }
    return out.ok();
}

// `w` is freshly initialised. On failure the caller destroys it.
ages_result load_world_chunk(World& w, BlobReader& r)
{
    for (uint32_t i = 0; i < AGES_NAV_MAX_FILTERS; ++i)
        if (!read_to(r, &w.filters[i]) || check_filter(&w.filters[i]) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < AGES_NAV_MAX_AVOID_PROFILES; ++i) {
        ages_nav_avoid_params& p = w.avoid[i];
        if (!read_to(r, &p) || p.size != sizeof(p) || p.version != AGES_NAV_STRUCT_VERSION)
            return AGES_ERR_CORRUPT_DATA;
        ages_nav_epic_avoid_params_validate(&p);
    }
    if (!read_to(r, &w.plan_cursor)) return AGES_ERR_CORRUPT_DATA;
    const ages_result res = w.links.load(r);
    if (res != AGES_OK) return res;
    if (!w.link_data.resize(w.links.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.links.size(); ++i) {
        Link& l = w.link_data[w.links.index_at(i)];
        if (!read_to(r, &l.desc) || !read_to(r, &l.enabled)) return AGES_ERR_CORRUPT_DATA;
        if (!finite(l.desc.start) || !finite(l.desc.end) || !(l.desc.radius_m > 0.0f) ||
            l.desc.area >= AGES_NAV_MAX_AREAS || l.enabled > 1)
            return AGES_ERR_CORRUPT_DATA;
        l.users = 0;  // recounted from the agents
    }
    return AGES_OK;
}

bool save_agents_chunk(World& w, BlobWriter& out)
{
    if (!w.agents.save(out)) return false;
    for (uint32_t i = 0; i < w.agents.size(); ++i) {
        const uint64_t id = w.agents.id_at(i);
        const Agent& a = w.agent_data[w.agents.index_at(i)];
        out.put(a.params);
        out.put(a.follow);
        out.put(a.position);
        out.put(a.velocity);
        out.put(a.goal);
        out.put(a.move_flags);
        out.put(a.move_acceptance_m);
        out.put(a.bits & kSavedBits);
        out.put(a.path_revision);
        out.put(a.link);
        out.put(a.link_start);
        out.put(a.link_end);
        out.put(a.distance_to_goal);
        out.put(a.desired_velocity);
        out.put(a.facing);
        out.put(a.events_lost);
        out.put(a.event_count);
        out.write(a.events, a.event_count * sizeof(a.events[0]));
        out.write(w.path_of(id), uint64_t(a.follow.point_count) * sizeof(ages_nav_path_point));
    }
    return out.ok();
}

// After load_world_chunk of the same world.
ages_result load_agents_chunk(World& w, BlobReader& r)
{
    const ages_result res = w.agents.load(r);
    if (res != AGES_OK) return res;
    const uint32_t slots = w.agents.slot_count();
    if (!w.agent_data.resize(slots) || !w.paths.resize(slots * AGES_NAV_MAX_PATH_POINTS))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.agents.size(); ++i) {
        const uint64_t id = w.agents.id_at(i);
        Agent& a = w.agent_data[w.agents.index_at(i)];
        memset(&a, 0, sizeof(a));
        if (!read_to(r, &a.params) || !read_to(r, &a.follow) || !read_to(r, &a.position) ||
            !read_to(r, &a.velocity) || !read_to(r, &a.goal) || !read_to(r, &a.move_flags) ||
            !read_to(r, &a.move_acceptance_m) || !read_to(r, &a.bits) || !read_to(r, &a.path_revision) ||
            !read_to(r, &a.link) || !read_to(r, &a.link_start) || !read_to(r, &a.link_end) ||
            !read_to(r, &a.distance_to_goal) || !read_to(r, &a.desired_velocity) || !read_to(r, &a.facing) || !read_to(r, &a.events_lost) || !read_to(r, &a.event_count))
            return AGES_ERR_CORRUPT_DATA;
        if (check_agent_params(&a.params) != AGES_OK || !valid_follow(a.follow) || !finite(a.position) ||
            !finite(a.velocity) || !finite(a.goal) || !finite(a.link_start) || !finite(a.link_end) ||
            !finite(a.distance_to_goal) || !finite(a.desired_velocity) || !finite(a.facing) || !finite(a.move_acceptance_m) || (a.bits & ~kSavedBits) != 0 ||
            a.event_count > AGES_NAV_MAX_EVENTS_PER_AGENT)
            return AGES_ERR_CORRUPT_DATA;
        if (r.read(a.events, a.event_count * sizeof(a.events[0])) != AGES_OK ||
            r.read(w.path_of(id), uint64_t(a.follow.point_count) * sizeof(ages_nav_path_point)) != AGES_OK)
            return AGES_ERR_CORRUPT_DATA;
        if (a.bits & kLinkHeld) {
            Link* l = w.link(a.link);
            if (!l) return AGES_ERR_CORRUPT_DATA;
            ++l->users;
        }
    }
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
