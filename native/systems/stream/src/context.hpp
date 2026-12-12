// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context: registered layouts and live worlds.
#ifndef AGES_STREAM_CONTEXT_HPP
#define AGES_STREAM_CONTEXT_HPP

#include "src/world.hpp"

struct ages_plugin_ctx {
    ages::Host host;
    ages::stream::Space space;
    bool space_ok = false;  // the host space is three distinct basis axes
    ages::Array<ages::stream::Layout*> layouts;
    ages::HandlePool pool;
    ages::stream::World* worlds[ages::stream::kMaxWorlds] = {};  // by pool slot
};

namespace ages {
namespace stream {

Layout* find_layout(ages_plugin_ctx* ctx, uint64_t asset_id);
// A world on `layout` in the given pool slot (which must be empty); null when
// out of memory.
World* new_world(ages_plugin_ctx* ctx, uint32_t slot, uint64_t id, Layout* layout);
void delete_world(ages_plugin_ctx* ctx, uint32_t slot);
// Drop every world and reset the handle pool (layouts stay).
void clear_worlds(ages_plugin_ctx* ctx);

// state.cpp
ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);
ages_result debug_snapshot(const World& w, const ages_writer* out);

}  // namespace stream
}  // namespace ages

#endif
