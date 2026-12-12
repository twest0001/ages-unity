// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the files in src/: the plugin context, the functions of
// uiflow_query.cpp and the state entry points (track C).
#ifndef AGES_UIFLOW_INTERNAL_HPP
#define AGES_UIFLOW_INTERNAL_HPP

#include "ages/epic/ages_uiflow_epic.h"
#include "epic/flow_internal.hpp"

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host host) : c(host) {}
    ages::uiflow::Context c;
};

namespace ages {
namespace uiflow {

// uiflow_state.cpp
ages_result state_save(Context& ctx, const ages_writer* out);
ages_result state_load(Context& ctx, const void* blob, uint64_t blob_size);

// uiflow_catalog.cpp: is a catalog registered under this id?
bool catalog_exists(Context& ctx, uint64_t catalog_id);

// uiflow_query.cpp: table entries
ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_uiflow_player player, ages_uiflow_event* out_events,
                                   uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining);
ages_result AGES_CALL player_info(ages_plugin_ctx* ctx, ages_uiflow_player player, ages_uiflow_player_info* out);
ages_result AGES_CALL layer_info(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_layer_info* out);
ages_result AGES_CALL screen_info(ages_plugin_ctx* ctx, ages_uiflow_screen screen, ages_uiflow_screen_info* out);
ages_result AGES_CALL layer_screens(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen* out,
                                    uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL screen_children(ages_plugin_ctx* ctx, ages_uiflow_screen screen, ages_uiflow_screen* out,
                                      uint32_t capacity, uint32_t* out_count);

}  // namespace uiflow
}  // namespace ages

#endif
