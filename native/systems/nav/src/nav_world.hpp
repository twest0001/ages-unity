// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One nav world: its agents, links and per-slot tables (handles are per world). The navmesh itself
// (tiles and queries) is added by nav_world.cpp / nav_build.cpp.
#ifndef AGES_NAV_WORLD_HPP
#define AGES_NAV_WORLD_HPP

#include "ages/epic/ages_nav_epic.h"
#include "nav_follow.hpp"
#include "nav_internal.hpp"

namespace ages {
namespace nav {

// Agent::bits
constexpr uint32_t kHasMove = 1u << 0;      // goal and move_flags are valid
constexpr uint32_t kPathPending = 1u << 1;  // waiting for a path
constexpr uint32_t kPlanNow = 1u << 2;      // this frame's update_range plans it
constexpr uint32_t kLinkWait = 1u << 3;     // at a smart link, not yet granted
constexpr uint32_t kLinkHeld = 1u << 4;     // counted in the link's users

struct Agent {
    ages_nav_agent_params params;
    FollowState follow;
    ages_vec3 position, velocity;
    ages_vec3 goal;
    uint32_t move_flags;
    float move_acceptance_m;
    uint32_t bits;
    uint32_t path_revision;
    // Set by update_range when the follower reaches a smart link.
    ages_nav_link link;
    ages_vec3 link_start, link_end;
    // Written by update_range, read by update_end.
    ages_vec3 desired_velocity, facing;
    float distance_to_goal;
    uint32_t crowd_slot;      // 1 + index in the world's dtCrowd, 0 = none
    uint32_t crowd_rev;       // path_revision whose goal the crowd was given
    ages_vec3 crowd_velocity; // the crowd's velocity for this frame
    uint64_t poly;
    uint32_t event_count;
    uint32_t events_lost;
    ages_nav_event events[AGES_NAV_MAX_EVENTS_PER_AGENT];
};

struct Link {
    ages_nav_link_desc desc;
    uint32_t enabled;
    uint32_t users;
};

struct Nav;
void navmesh_destroy(Nav* nav);
struct SpaceMap;
// MAIN. Steering for the frame: positions in, move requests, dtCrowd step, velocity out (Agent::crowd_velocity).
void crowd_step(struct World& w, const SpaceMap& space, float dt);
void crowd_remove(struct World& w, struct Agent& a);

struct World {
    ages_nav_world_desc desc;
    Nav* nav = nullptr;          // the navmesh; created by the first build
    World() = default;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    ~World() { navmesh_destroy(nav); }
    HandlePool agents;           // ordered: dense index i is the i-th lowest id
    Array<Agent> agent_data;     // by slot index
    Array<ages_nav_path_point> paths;  // AGES_NAV_MAX_PATH_POINTS per slot index
    HandlePool links;
    Array<Link> link_data;       // by slot index
    ages_nav_filter filters[AGES_NAV_MAX_FILTERS];
    ages_nav_avoid_params avoid[AGES_NAV_MAX_AVOID_PROFILES];
    // Frame data, rebuilt by update_begin and read-only in update_range.
    Array<ages_vec3> snapshot;   // positions by dense index
    NeighbourGrid grid;
    float dt = 0.0f;
    uint32_t plan_cursor = 0;    // dense index where the next path budget starts
    bool frame_open = false;

    // Returns false when out of memory. `desc_in` has its zero fields resolved.
    bool init(Host host, const ages_nav_world_desc& desc_in);

    Agent* agent(ages_nav_agent a)
    {
        return agents.valid(a.id) ? &agent_data[HandlePool::index(a.id)] : nullptr;
    }
    Link* link(ages_nav_link l)
    {
        return links.valid(l.id) ? &link_data[HandlePool::index(l.id)] : nullptr;
    }
    ages_nav_path_point* path_of(uint64_t id)
    {
        return paths.data() + uint64_t(HandlePool::index(id)) * AGES_NAV_MAX_PATH_POINTS;
    }
};

// ---- helpers (nav_agents.cpp) -------------------------------------------------
void push_event(Agent& a, ages_nav_agent id, int32_t type, ages_nav_link link, ages_vec3 pos_a,
                ages_vec3 pos_b, uint64_t user_data);
void release_link(World& w, Agent& a);

// Element i of a host view whose stride was checked with view_ok; may be unaligned.
template <class T>
bool view_ok(const void* data, uint64_t count, uint32_t stride)
{
    return count == 0 || (data && stride >= sizeof(T) && count <= 0x7FFFFFFFu);
}
template <class T>
T view_get(const ages_cview& v, uint64_t i)
{
    T out;
    memcpy(&out, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof(T));
    return out;
}
template <class T>
void view_put(const ages_view& v, uint64_t i, const T& value)
{
    memcpy(static_cast<uint8_t*>(v.data) + i * v.stride, &value, sizeof(T));
}

// ---- agents and frame (nav_agents.cpp) -----------------------------------------
// The plugin resolves ctx and world, then calls these.
ages_result agent_add(World& w, const ages_nav_agent_params* params, const ages_vec3* position,
                      ages_nav_agent* out);
ages_result agent_remove(World& w, ages_nav_agent agent);
ages_result agent_set_params(World& w, ages_nav_agent agent, const ages_nav_agent_params* params);
ages_result agents_move(World& w, ages_cview moves);
ages_result agents_stop(World& w, ages_cview agents);
ages_result agents_finish_link(World& w, ages_nav_agent agent, uint32_t success);
ages_result update_begin(World& w, const SpaceMap& space, const ages_nav_frame* frame, ages_cview states,
                         uint32_t* out_job_count);
ages_result update_end(World& w, ages_view outputs, ages_view events, ages_nav_frame_result* out);

// Paths, following, corridor, steering and avoidance of agents [begin, end)
// by dense index (nav_update.cpp). RANGE.
ages_result update_range(World& w, const SpaceMap& space, uint32_t begin, uint32_t end, uint32_t worker);

// ---- navmesh queries (nav_query.cpp, NOT WRITTEN: needs Detour) ------------------
// RANGE; `worker` picks the query object. Returns the number of points written,
// less than 2 when there is no path.
uint32_t plan_path(const World& w, const SpaceMap& space, uint32_t worker, const ages_vec3& start, const ages_vec3& goal,
                   uint32_t filter_slot, uint32_t allow_partial, ages_nav_path_point* out, uint32_t capacity);
// Navmesh boundaries within `radius`, nearest first.
uint32_t wall_edges(const World& w, const SpaceMap& space, uint32_t worker, const ages_vec3& position, uint32_t filter_slot, float radius,
                    ages_nav_epic_edge* out, uint32_t capacity);

// ---- links (nav_links.cpp) ------------------------------------------------------
// The caller also updates the navmesh connection after these.
ages_result link_add(World& w, const ages_nav_link_desc* desc, ages_nav_link* out);
ages_result link_remove(World& w, ages_nav_link link);
ages_result link_set_enabled(World& w, ages_nav_link link, uint32_t enabled);

// ---- state chunks (nav_state.cpp) ------------------------------------------------
// Write into, or read from, the current chunk. Load the world chunk first, into
// a freshly initialised World; on failure destroy it.
bool save_world_chunk(const World& w, BlobWriter& out);
ages_result load_world_chunk(World& w, BlobReader& r);
bool save_agents_chunk(World& w, BlobWriter& out);
ages_result load_agents_chunk(World& w, BlobReader& r);

}  // namespace nav
}  // namespace ages

#endif
