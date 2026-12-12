// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track C: the plugin context and what the plugin and state files share.
#ifndef AGES_VOLUME_CONTEXT_HPP
#define AGES_VOLUME_CONTEXT_HPP

#include "volume_internal.hpp"

struct ages_plugin_ctx {
    ages::volume::Context c;
};

namespace ages {
namespace volume {

World* world_new(Context& c);           // initialised, not yet registered; null if out of memory
void world_free(Context& c, World* w);
void worlds_clear(Context& c);
bool instance_sanitize(ages_volume_instance_desc& d);  // false: reject

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace volume
}  // namespace ages

#endif
