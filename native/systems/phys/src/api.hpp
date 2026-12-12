// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin context and the function table (ages_phys_api).
#ifndef AGES_PHYS_SRC_API_HPP
#define AGES_PHYS_SRC_API_HPP

#include "world.hpp"

struct ages_plugin_ctx {
    ages::phys::Context context;
};

namespace ages {
namespace phys {

extern const ages_phys_api kPhysApi;

// api_bodies.cpp
ages_result AGES_CALL api_bodies_create(ages_plugin_ctx*, ages_phys_world, const ages_phys_body_desc*, uint32_t,
                                        ages_phys_body*);
ages_result AGES_CALL api_bodies_destroy(ages_plugin_ctx*, ages_phys_world, const ages_phys_body*, uint32_t);
ages_result AGES_CALL api_body_set_shapes(ages_plugin_ctx*, ages_phys_world, ages_phys_body,
                                          const ages_phys_shape_desc*, uint32_t);
ages_result AGES_CALL api_body_set_shape_filter(ages_plugin_ctx*, ages_phys_world, ages_phys_body, uint32_t, uint32_t,
                                                const ages_phys_filter*);
ages_result AGES_CALL api_bodies_apply(ages_plugin_ctx*, ages_phys_world, const ages_phys_body_cmd*, uint32_t);
ages_result AGES_CALL api_collision_ignore(ages_plugin_ctx*, ages_phys_world, const ages_phys_body*, uint32_t, uint32_t);
ages_result AGES_CALL api_bodies_get_state(ages_plugin_ctx*, ages_phys_world, const ages_phys_body*, uint32_t,
                                           ages_phys_body_state*);
ages_result AGES_CALL api_world_get_moved(ages_plugin_ctx*, ages_phys_world, ages_phys_body*, ages_transform*, uint32_t,
                                          uint32_t*);
ages_result AGES_CALL api_body_info(ages_plugin_ctx*, ages_phys_world, ages_phys_body, ages_phys_body_info*);

// The world for a table call, or null (bad context or stale handle).
inline World* api_world(ages_plugin_ctx* ctx, ages_phys_world w) { return ctx ? ctx->context.world_of(w) : nullptr; }

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_API_HPP
