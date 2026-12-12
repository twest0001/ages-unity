// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Path following and the path corridor. Our own design and code, written from
// the behaviour described in docs/systems/nav/DESIGN.md. Only the reach and
// blocked rules it calls (epic/nav_follow_rules.cpp) come from engine source. Pure functions: no allocation, no host calls, safe in RANGE jobs.
#ifndef AGES_NAV_FOLLOW_HPP
#define AGES_NAV_FOLLOW_HPP

#include "ages/epic/ages_nav_epic.h"  // the wall edge type
#include "nav_internal.hpp"

namespace ages {
namespace nav {

constexpr uint32_t kMaxBlockSamples = 16;
constexpr uint32_t kMaxBlockReplans = 3;  // then the move ends BLOCKED

// Saved in the state blob (chunk NVAG): append fields only. No padding.
struct FollowState {
    int32_t status;  // AGES_NAV_STATUS_*
    int32_t result;  // AGES_NAV_RESULT_*
    uint32_t segment;  // heading from path[segment] to path[segment + 1]
    uint32_t point_count;
    float block_timer;
    float time_since_move_start;
    uint32_t sample_count;
    uint32_t sample_next;
    ages_vec3 samples[kMaxBlockSamples];
    uint32_t block_replans;  // consecutive stuck windows answered with a new path
};
static_assert(sizeof(FollowState) == 228, "state layout");

struct FollowInput {
    ages_vec3 position;
    // path_count == state->point_count. Only points of SMART links carry
    // AGES_NAV_POINT_LINK_ENTRY / EXIT: the follower pauses at every entry.
    const ages_nav_path_point* path;
    const ages_nav_agent_params* params;
    float radius;             // host units
    float acceptance_radius;  // host units, without the agent radius
    float look_ahead;         // host units
    float dt;
};

struct FollowOutput {
    ages_vec3 target;
    ages_vec3 target_forward;
    float distance_to_goal;
    int32_t event;  // AGES_NAV_EVENT_ARRIVED / BLOCKED / LINK_REACHED, or 0
    uint32_t replan;  // strayed from the path: ask for a new one
    ages_nav_link link;
    ages_vec3 link_start;
    ages_vec3 link_end;
};

// MOVING when point_count >= 2, else IDLE with result INVALID.
void follow_start(FollowState* state, uint32_t point_count);
void follow_update(const SpaceMap& space, FollowState* state, const FollowInput& in, FollowOutput* out);
// PAUSED -> MOVING past the link (success), or IDLE and ABORTED.
void follow_finish_link(FollowState* state, uint32_t success);
void follow_abort(FollowState* state, int32_t result);

// One slice per path point, at most `capacity`: how far each side of the path an
// agent's centre may go. `edges` are navmesh boundaries, which already allow for
// the radius. Returns the number written.
uint32_t corridor_build(const SpaceMap& space, const ages_nav_path_point* path, uint32_t point_count,
                        const ages_nav_epic_edge* edges, uint32_t edge_count, float max_half_width,
                        ages_nav_corridor_slice* out, uint32_t capacity);
// Moves `target` sideways by the agent's current offset from the path, as far as
// the corridor allows, so that agents keep lanes instead of converging.
// `path` and `slices` are the ones given to and written by corridor_build.
ages_vec3 corridor_target(const SpaceMap& space, const ages_nav_path_point* path,
                          const ages_nav_corridor_slice* slices, uint32_t count, const ages_vec3& position,
                          const ages_vec3& target);

// The point `look_ahead` along the path from the agent, as far as it can be seen
// through the corridor (the ported queries). `position` if there is no corridor.
ages_vec3 corridor_look_ahead(const SpaceMap& space, const ages_nav_path_point* path,
                              const ages_nav_corridor_slice* slices, uint32_t count, const ages_vec3& position,
                              float look_ahead);

}  // namespace nav
}  // namespace ages

#endif
