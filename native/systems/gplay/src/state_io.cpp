// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The state blob: one GWLD chunk (worlds and their queued commands), then one
// chunk per module and world. Assets and the dictionary are the host's.
#include "src/iface_interact.hpp"
#include "src/iface_target.hpp"
#include "src/module.hpp"

namespace ages {
namespace gplay {
namespace {

constexpr uint32_t kChunkVersion = 1;
constexpr uint32_t kMaxQueued = 1u << 20;

World* world_at(ages_plugin_ctx& ctx, uint32_t i) { return ctx.worlds[ctx.world_pool.index_at(i)]; }

ages_result load_worlds(ages_plugin_ctx& ctx, BlobReader& b)
{
    ages_result r = ctx.world_pool.load(b);
    if (r != AGES_OK) return r;
    if (ctx.world_pool.slot_count() > AGES_GPLAY_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
    if (!ctx.worlds.resize(ctx.world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx.world_pool.size(); ++i) {
        ages_gplay_world_desc desc;
        uint32_t count;
        if ((r = b.get(&desc)) != AGES_OK || (r = b.get(&count)) != AGES_OK) return r;
        if (desc.version != AGES_GPLAY_WORLD_DESC_VERSION || count > kMaxQueued) return AGES_ERR_CORRUPT_DATA;
        World* w = ctx.host.create<World>(ctx.host);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        ctx.worlds[ctx.world_pool.index_at(i)] = w;
        if ((r = init_world(ctx, *w, desc)) != AGES_OK || (r = b.read_array(&w->commands, count)) != AGES_OK) return r;
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx& ctx, BlobReader& b)
{
    bool worlds = false;
    ages_state_chunk chunk;
    while (b.next_chunk(&chunk)) {
        const bool module = chunk.tag == AGES_GPLAY_CHUNK_CONDS || chunk.tag == AGES_GPLAY_CHUNK_TARGETS
            || chunk.tag == AGES_GPLAY_CHUNK_SESSIONS;
        if (!module && chunk.tag != AGES_GPLAY_CHUNK_WORLDS) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
        ages_result r = AGES_OK;
        if (!module) {
            if (worlds) return AGES_ERR_CORRUPT_DATA;
            worlds = true;
            r = load_worlds(ctx, b);
        } else {
            ages_gplay_world handle;
            if ((r = b.get(&handle.id)) != AGES_OK) return r;
            World* w = find_world(ctx, handle);
            if (!w) return AGES_ERR_CORRUPT_DATA;
            if (chunk.tag == AGES_GPLAY_CHUNK_CONDS)
                r = w->conds.size() ? AGES_ERR_CORRUPT_DATA : load_conds(ctx, *w, b);
            else if (chunk.tag == AGES_GPLAY_CHUNK_TARGETS)
                r = target::load(ctx, *w, b);
            else
                r = interact::load(ctx, *w, b);
        }
        if (r != AGES_OK) return r;
    }
    return worlds ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter b(ctx->host, "gplay", AGES_GPLAY_STATE_SCHEMA);
    b.begin_chunk(AGES_GPLAY_CHUNK_WORLDS, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->world_pool.save(b);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World& w = *world_at(*ctx, i);
        b.put(w.desc);
        b.put(w.commands.size());
        if (w.commands.size()) b.write(w.commands.data(), uint64_t(w.commands.size()) * sizeof(ages_gplay_cmd));
    }
    b.end_chunk();
    bool ok = true;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World& w = *world_at(*ctx, i);
        const uint64_t id = ctx->world_pool.id_at(i);
        b.begin_chunk(AGES_GPLAY_CHUNK_CONDS, kChunkVersion, AGES_CHUNK_REQUIRED);
        b.put(id);
        ok = save_conds(w, b) && ok;
        b.end_chunk();
        if (w.target) {
            b.begin_chunk(AGES_GPLAY_CHUNK_TARGETS, kChunkVersion, AGES_CHUNK_REQUIRED);
            b.put(id);
            ok = target::save(w, b) && ok;
            b.end_chunk();
        }
        if (w.interact) {
            b.begin_chunk(AGES_GPLAY_CHUNK_SESSIONS, kChunkVersion, AGES_CHUNK_REQUIRED);
            b.put(id);
            ok = interact::save(w, b) && ok;
            b.end_chunk();
        }
    }
    const ages_result r = b.finish(out);
    return r == AGES_OK && !ok ? AGES_ERR_INTERNAL : r;
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->world_pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "gplay");
    if (r != AGES_OK) return r;
    if (b.schema() != AGES_GPLAY_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_worlds(*ctx);
    r = load_chunks(*ctx, b);
    if (r != AGES_OK) clear_worlds(*ctx);  // leave the context valid and empty
    return r;
}

}  // namespace gplay
}  // namespace ages
