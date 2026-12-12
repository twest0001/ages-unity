// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One loaded library: registered assets (shared by all worlds) and the worlds.
#ifndef AGES_DESTRUCT_CONTEXT_HPP
#define AGES_DESTRUCT_CONTEXT_HPP

#include "asset.hpp"
#include "world.hpp"

namespace ages::destruct {

struct AssetEntry {
    uint64_t id;
    AssetData* data;
};

} // namespace ages::destruct

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(const ages_host_api* api)
        : host(api), world_ids(ages::Host(api), AGES_DESTRUCT_MAX_WORLDS), assets(ages::Host(api))
    {
    }
    const ages_host_api* host;
    void* builders = nullptr; // owned by the builder code (builder_api.hpp)
    ages::HandlePool world_ids;
    ages::destruct::World* worlds[AGES_DESTRUCT_MAX_WORLDS] = {};
    ages::Array<ages::destruct::AssetEntry> assets;
};

namespace ages::destruct {

inline AssetData* find_asset(const ages_plugin_ctx& ctx, uint64_t id)
{
    for (const AssetEntry& e : ctx.assets)
        if (e.id == id) return e.data;
    return nullptr;
}

// state.cpp. load_state needs a context without worlds and leaves it so on failure.
ages_result save_state(const ages_plugin_ctx& ctx, const ages_writer* out);
ages_result load_state(ages_plugin_ctx& ctx, const void* blob, uint64_t blob_size);

} // namespace ages::destruct

#endif
