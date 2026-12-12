// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What every module of the gplay library shares: the context, worlds, the asset
// store and the command queue.
#ifndef AGES_GPLAY_MODULE_HPP
#define AGES_GPLAY_MODULE_HPP

#include "ages/ages_gplay.h"
#include "ages/core/core.hpp"
#include "ages/tags_iface.hpp"
#include "src/iface_bind.hpp"
#include "src/iface_cond.hpp"

namespace ages {
namespace gplay {

struct Asset {
    uint64_t id;
    uint32_t magic;
    uint32_t hash;   // CRC-32 of the bytes, to detect a changed asset
    uint32_t size;
    uint32_t users;  // live states, requests and sessions
    uint64_t* words; // the blob, 8-byte aligned
    cond::Query cond_query;  // AGCQ only
    bind::Batch bind_batch;  // AGBB only
    const uint8_t* data() const { return reinterpret_cast<const uint8_t*>(words); }
};

struct CondState {
    Asset* asset;
    uint64_t user;
    uint32_t active;
    uint8_t query_cache;  // AGES_GPLAY_COND_*
    uint8_t* item_cache;  // asset->cond_query.condition_count entries; null when 0
    struct StoredValue* values;  // asset->cond_query.persistent_count entries; null when 0
};

struct StoredValue {
    uint32_t written;
    uint32_t type;   // AGES_GPLAY_VALUE_* (TAGS_REF is stored as TAGS)
    uint32_t count;
    uint32_t data[AGES_GPLAY_MAX_VALUE_TAGS];
};

// Per-world data of the targeting and interaction modules, defined by them.
struct TargetWorld;
struct InteractWorld;

struct World {
    ages_gplay_world_desc desc;
    Array<ages_gplay_cmd> commands;  // oldest first
    HandlePool cond_pool;
    Array<CondState> conds;          // by pool slot index
    TargetWorld* target;
    InteractWorld* interact;

    explicit World(Host host)
        : desc(), commands(host), cond_pool(host), conds(host), target(nullptr), interact(nullptr)
    {
    }
};

bool push_command(World& world, const ages_gplay_cmd& command);

}  // namespace gplay
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::HandlePool world_pool;
    ages::Array<ages::gplay::World*> worlds;  // by pool slot index
    ages::Array<ages::gplay::Asset*> assets;
    ages::Array<uint64_t> dictionary_words;
    ages::tags::Dictionary dictionary;

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), world_pool(h, AGES_GPLAY_MAX_WORLDS), worlds(h), assets(h), dictionary_words(h, AGES_MEM_ASSET),
          dictionary()
    {
    }
};

namespace ages {
namespace gplay {

// Null for a stale handle.
World* find_world(ages_plugin_ctx& ctx, ages_gplay_world world);
// Null unless an asset with this id and magic is registered. A module that keeps
// the pointer increments users and decrements it when done.
Asset* find_asset(ages_plugin_ctx& ctx, uint64_t id, uint32_t magic);

// Frees every world and empties the context (assets and dictionary stay).
void clear_worlds(ages_plugin_ctx& ctx);
// Adds a world with its module data; used by world_create and state_load.
ages_result init_world(ages_plugin_ctx& ctx, World& world, const ages_gplay_world_desc& desc);
void free_world(ages_plugin_ctx& ctx, World* world);

// Table functions of the context, condition and binding modules.
ages_result AGES_CALL dict_load(ages_plugin_ctx*, const void*, uint64_t);
ages_result AGES_CALL asset_register(ages_plugin_ctx*, uint64_t, ages_cview);
ages_result AGES_CALL asset_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL world_create(ages_plugin_ctx*, const ages_gplay_world_desc*, ages_gplay_world*);
ages_result AGES_CALL world_destroy(ages_plugin_ctx*, ages_gplay_world);
ages_result AGES_CALL commands_drain(ages_plugin_ctx*, ages_gplay_world, ages_gplay_cmd*, uint32_t, uint32_t*);
ages_result AGES_CALL cond_state_create(ages_plugin_ctx*, ages_gplay_world, uint64_t, uint64_t, ages_gplay_cond_state*);
ages_result AGES_CALL cond_state_destroy(ages_plugin_ctx*, ages_gplay_world, ages_gplay_cond_state);
ages_result AGES_CALL cond_activate(ages_plugin_ctx*, ages_gplay_world, ages_gplay_cond_state);
ages_result AGES_CALL cond_deactivate(ages_plugin_ctx*, ages_gplay_world, ages_gplay_cond_state);
ages_result AGES_CALL cond_write(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_cond_write*, uint32_t);
ages_result AGES_CALL cond_eval_range(ages_plugin_ctx*, ages_gplay_world, const ages_cview*, const ages_cview*,
                                      uint32_t, uint32_t, uint32_t, const ages_view*);
ages_result AGES_CALL cond_describe(ages_plugin_ctx*, uint64_t, char*, uint32_t, uint32_t*);
ages_result AGES_CALL cond_validate(ages_plugin_ctx*, ages_cview, char*, uint32_t, uint32_t*);
ages_result AGES_CALL bind_compat(ages_plugin_ctx*, uint32_t, uint32_t, uint32_t*, uint32_t*);
ages_result AGES_CALL bind_copy_range(ages_plugin_ctx*, uint64_t, const ages_cview*, uint32_t, uint32_t);

// Condition states of a world (cond_api.cpp).
void clear_conds(ages_plugin_ctx& ctx, World& world);
void reset_cond_caches(ages_plugin_ctx& ctx);
bool save_conds(const World& world, BlobWriter& w);
ages_result load_conds(ages_plugin_ctx& ctx, World& world, BlobReader& r);

// state_io.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL state_load(ages_plugin_ctx*, const void*, uint64_t);

}  // namespace gplay
}  // namespace ages

#endif
