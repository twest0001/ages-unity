// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context: registered assets and live instances.
#ifndef AGES_FLESH_CONTEXT_HPP
#define AGES_FLESH_CONTEXT_HPP

#include "internal.hpp"

#include "ages/core/handle_pool.hpp"

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h), pool(h, AGES_FLESH_MAX_INSTANCES), instances(h), assets(h) {}
    ages::Host host;
    ages::HandlePool pool;
    ages::Array<ages::flesh::Instance*> instances; // by HandlePool::index, null when free
    ages::Array<ages::flesh::AssetEntry*> assets;
};

namespace ages {
namespace flesh {

extern const ages_flesh_api kApi;

AssetEntry* find_asset(const ages_plugin_ctx* ctx, uint64_t id);
Instance* find_instance(const ages_plugin_ctx* ctx, uint64_t id);
// An empty instance on host memory (every Array unsized), or null.
Instance* new_instance(Host host);
// Destroys every instance and empties the pool; assets stay.
void clear_instances(ages_plugin_ctx* ctx);
void free_asset(Host host, AssetEntry* entry);

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size);

} // namespace flesh
} // namespace ages

#endif
