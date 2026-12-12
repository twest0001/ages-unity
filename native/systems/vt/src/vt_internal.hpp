// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Records of the "vt" plugin, shared by vt_plugin.cpp, vt_api.cpp, vt_frame.cpp
// and the state blob (vt_state.cpp). The algorithms are in ../epic/.
#ifndef AGES_VT_INTERNAL_HPP
#define AGES_VT_INTERNAL_HPP

#include <string.h>

#include "ages/ages_vt.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_vt_epic.h"

namespace ages {
namespace vt {

// Most pages one update can return, whatever page_capacity says.
constexpr uint32_t kMaxPagesPerUpdate = 1u << 16;

struct Pool {
    ages_vt_pool_desc desc;
    ages_vt_epic_pool* pages;          // null: slot of `pool_ids` not in use
    float mip_bias;                    // residency bias
    uint32_t last_oversubscribed;
    uint32_t texture_count;
};

struct Texture {
    ages_vt_texture_desc desc;
    uint64_t pool_id;
    uint32_t table_ready;              // the GPU page table has been written completely once
};

struct Context {
    explicit Context(Host h) : host(h), pool_ids(h, AGES_VT_MAX_POOLS), texture_ids(h, AGES_VT_MAX_TEXTURES), last_pages(h) {}

    Host host;
    ages_vt_quality quality = {};
    uint64_t frame = 0;                // of the last update
    uint32_t updated = 0;              // an update has happened
    uint32_t full_refresh = 0;         // report AGES_VT_OUT_FULL_REFRESH once
    uint32_t serial = 0;               // of the last update, in page ids
    uint32_t invalid_words = 0;        // rejected since the last update
    HandlePool pool_ids;
    Pool pools[AGES_VT_MAX_POOLS] = {};
    HandlePool texture_ids;            // HandlePool::index is the table id
    Texture textures[AGES_VT_MAX_TEXTURES] = {};
    ages_vt_epic_texture table[AGES_VT_MAX_TEXTURES] = {};
    ages_vt_epic_requests* requests = nullptr;
    Array<ages_vt_epic_produced> last_pages;  // of the last update, for pages_discard

    Pool* pool(uint64_t id)
    {
        return pool_ids.valid(id) ? &pools[HandlePool::index(id)] : nullptr;
    }
    // Table id of a live texture, or -1.
    int table_id(uint64_t id) const
    {
        return texture_ids.valid(id) ? int(HandlePool::index(id)) : -1;
    }
};

// Frees everything a context owns, but not the context itself.
void release_context(Host host, Context* c);

// Pool and texture records without their handles: the state blob uses them to
// rebuild a context. They leave the record empty on failure.
ages_result init_pool(Host host, const ages_vt_pool_desc& desc, Pool* out);
ages_result init_texture(Context* c, const ages_vt_texture_desc& desc, uint32_t table_id);

// Contract checks shared with state load (vt_api.cpp).
bool valid_pool_desc(const ages_vt_pool_desc& desc);
ages_result check_texture_desc(const ages_vt_texture_desc& desc, const ages_vt_pool_desc& pool);

extern const ages_vt_api kApi;                                          // vt_api.cpp

ages_result AGES_CALL update(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_frame_input* input,
                             ages_vt_frame_output* output);             // vt_frame.cpp
ages_result AGES_CALL pages_discard(ages_plugin_ctx* ctx, ages_vt vt, const uint64_t* page_ids, uint32_t count);

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);   // vt_state.cpp
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace vt
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(::ages::Host h) : host(h), context_ids(h, AGES_VT_MAX_CONTEXTS) {}

    ::ages::Host host;
    ::ages::HandlePool context_ids;
    ::ages::vt::Context* contexts[AGES_VT_MAX_CONTEXTS] = {};

    ::ages::vt::Context* context(ages_vt vt) const
    {
        return context_ids.valid(vt.id) ? contexts[::ages::HandlePool::index(vt.id)] : nullptr;
    }
};

#endif
