// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Track A internal: the plugin context and the table functions.
#ifndef AGES_CROWD_CORE_H
#define AGES_CROWD_CORE_H

#include "graph/graph.h"

struct ages_plugin_ctx {
    ages::Host host;
    ages::Array<ages::crowd::Graph*> graphs;
    ages::Array<ages::crowd::AgentType> types;  // entries never move (AgentRow::type_index)
    ages::HandlePool world_pool;
    ages::Array<ages::crowd::World*> worlds;  // by world slot

    explicit ages_plugin_ctx(ages::Host h) : host(h)
    {
        graphs.init(h);
        types.init(h);
        worlds.init(h);
        world_pool.init(h, AGES_CROWD_MAX_WORLDS);
    }
};

namespace ages {
namespace crowd {

World* find_world(ages_plugin_ctx* ctx, ages_crowd_world handle);
Graph* find_graph(ages_plugin_ctx* ctx, uint64_t graph_id);
int32_t find_type(const ages_plugin_ctx* ctx, uint64_t type_id);  // -1 = none

// A world with empty tables, not yet in ctx->worlds. Null when out of memory.
World* make_world(ages_plugin_ctx* ctx, Graph* graph, uint64_t seed, uint32_t agent_capacity,
                  uint32_t obstacle_capacity, uint32_t event_capacity, float cell_size);
void free_world(ages_plugin_ctx* ctx, World* w);  // releases type and graph use counts
void clear_worlds(ages_plugin_ctx* ctx);

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

namespace api {

ages_result AGES_CALL graph_build(ages_plugin_ctx*, const ages_crowd_graph_desc*, const ages_writer*);
ages_result AGES_CALL graph_register(ages_plugin_ctx*, uint64_t, const void*, uint64_t);
ages_result AGES_CALL graph_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL graph_info(ages_plugin_ctx*, uint64_t, ages_crowd_graph_info*);
ages_result AGES_CALL find_nearest_lanes(ages_plugin_ctx*, uint64_t, const ages_vec3*, uint32_t, float,
                                         const ages_crowd_tag_filter*, ages_crowd_lane_location*);
ages_result AGES_CALL lane_locations(ages_plugin_ctx*, uint64_t, const ages_crowd_lane_ref*, uint32_t,
                                     ages_crowd_lane_location*);
ages_result AGES_CALL lane_info(ages_plugin_ctx*, uint64_t, uint32_t, ages_crowd_lane_info*);
ages_result AGES_CALL lane_links(ages_plugin_ctx*, uint64_t, uint32_t, ages_crowd_link*, uint32_t, uint32_t*);
ages_result AGES_CALL lane_points(ages_plugin_ctx*, uint64_t, uint32_t, ages_vec3*, uint32_t, uint32_t*);
ages_result AGES_CALL find_path(ages_plugin_ctx*, uint64_t, const ages_crowd_lane_ref*, const ages_crowd_lane_ref*,
                                const ages_crowd_tag_filter*, uint32_t*, uint32_t, uint32_t*);

ages_result AGES_CALL world_create(ages_plugin_ctx*, const ages_crowd_world_desc*, ages_crowd_world*);
ages_result AGES_CALL world_destroy(ages_plugin_ctx*, ages_crowd_world);
ages_result AGES_CALL world_set_lod_params(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_lod_params*);
ages_result AGES_CALL agents_create(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_agent_desc*, uint32_t,
                                    ages_crowd_agent*);
ages_result AGES_CALL agents_destroy(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_agent*, uint32_t);
ages_result AGES_CALL agents_set_goal(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_agent*,
                                      const ages_crowd_goal*, uint32_t);
ages_result AGES_CALL agents_teleport(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_agent*,
                                      const ages_vec3*, uint32_t);
ages_result AGES_CALL agents_get(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_agent*, uint32_t,
                                 ages_crowd_agent_state*);
ages_result AGES_CALL obstacles_set(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_obstacle*, uint32_t);
ages_result AGES_CALL lanes_set_open(ages_plugin_ctx*, ages_crowd_world, const uint32_t*, uint32_t, uint32_t);
ages_result AGES_CALL disturbance_add(ages_plugin_ctx*, ages_crowd_world, const ages_crowd_disturbance*);
ages_result AGES_CALL step(ages_plugin_ctx*, ages_crowd_world, float, const ages_crowd_viewer*, uint32_t);
ages_result AGES_CALL step_begin(ages_plugin_ctx*, ages_crowd_world, float, const ages_crowd_viewer*, uint32_t,
                                 uint32_t*);
ages_result AGES_CALL lod_range(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t);
ages_result AGES_CALL lod_commit(ages_plugin_ctx*, ages_crowd_world);
ages_result AGES_CALL follow_range(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t);
ages_result AGES_CALL steer_range(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t);
ages_result AGES_CALL move_range(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t);
ages_result AGES_CALL step_end(ages_plugin_ctx*, ages_crowd_world);
ages_result AGES_CALL write_poses_range(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t, const ages_view*,
                                        const ages_view*);
ages_result AGES_CALL events_drain(ages_plugin_ctx*, ages_crowd_world, ages_crowd_event*, uint32_t, uint32_t*);
ages_result AGES_CALL world_stats(ages_plugin_ctx*, ages_crowd_world, ages_crowd_world_stats*);
ages_result AGES_CALL lane_occupancy(ages_plugin_ctx*, ages_crowd_world, uint32_t*, uint32_t);
ages_result AGES_CALL agent_debug(ages_plugin_ctx*, ages_crowd_world, ages_crowd_agent, ages_crowd_agent_debug*);

}  // namespace api
}  // namespace crowd
}  // namespace ages

#endif
