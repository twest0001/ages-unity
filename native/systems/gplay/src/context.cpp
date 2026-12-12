// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The asset store, tag dictionary, worlds and command queue.
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/iface_interact.hpp"
#include "src/iface_target.hpp"
#include "src/module.hpp"

namespace ages {
namespace gplay {
namespace {

constexpr uint64_t kMaxBlob = 1u << 26;
constexpr uint32_t kMaxCapacityHint = 1u << 20;

void free_asset(Host host, Asset* a)
{
    if (!a) return;
    host.free(a->words);
    host.destroy(a);
}

ages_result check_asset(Asset& a)
{
    switch (a.magic) {
    case AGES_GPLAY_COND_MAGIC: return cond::parse(a.data(), a.size, &a.cond_query, nullptr);
    case AGES_GPLAY_BIND_MAGIC: return bind::parse(a.data(), a.size, &a.bind_batch);
    case AGES_GPLAY_TARGET_MAGIC: return target::check_asset(a.data(), a.size);
    case AGES_GPLAY_INTERACTION_MAGIC:
    case AGES_GPLAY_OBJECT_MAGIC: return interact::check_asset(a.data(), a.size);
    default: return AGES_ERR_CORRUPT_DATA;
    }
}

}  // namespace

bool push_command(World& world, const ages_gplay_cmd& command) { return world.commands.push(command); }

World* find_world(ages_plugin_ctx& ctx, ages_gplay_world world)
{
    return ctx.world_pool.valid(world.id) ? ctx.worlds[HandlePool::index(world.id)] : nullptr;
}

Asset* find_asset(ages_plugin_ctx& ctx, uint64_t id, uint32_t magic)
{
    for (uint32_t i = 0; i < ctx.assets.size(); ++i)
        if (ctx.assets[i]->id == id) return ctx.assets[i]->magic == magic ? ctx.assets[i] : nullptr;
    return nullptr;
}

ages_result init_world(ages_plugin_ctx& ctx, World& world, const ages_gplay_world_desc& desc)
{
    world.desc = desc;
    const uint32_t commands = desc.command_capacity < kMaxCapacityHint ? desc.command_capacity : kMaxCapacityHint;
    const uint32_t conds = desc.cond_capacity < kMaxCapacityHint ? desc.cond_capacity : kMaxCapacityHint;
    if (!world.commands.reserve(commands) || !world.conds.reserve(conds)) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result r = target::create(ctx, world);
    return r != AGES_OK ? r : interact::create(ctx, world);
}

void free_world(ages_plugin_ctx& ctx, World* world)
{
    if (!world) return;
    clear_conds(ctx, *world);
    target::destroy(ctx, *world);
    interact::destroy(ctx, *world);
    ctx.host.destroy(world);
}

void clear_worlds(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.worlds.size(); ++i)
        free_world(ctx, ctx.worlds[i]);
    ctx.worlds.clear();
    ctx.world_pool.clear();
}

ages_result AGES_CALL dict_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (blob_size == 0 || blob_size > kMaxBlob) return AGES_ERR_CORRUPT_DATA;
    Array<uint64_t> words(ctx->host, AGES_MEM_ASSET);
    if (!words.resize(uint32_t((blob_size + 7u) / 8u))) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(words.data(), blob, size_t(blob_size));
    tags::Dictionary loaded;
    const ages_result r = loaded.load(words.data(), blob_size);
    if (r != AGES_OK) return r;  // the previous dictionary stays
    ctx->dictionary_words.swap(words);
    ctx->dictionary = loaded;
    reset_cond_caches(*ctx);
    return AGES_OK;
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob)
{
    if (!ctx || !blob.data || blob.stride != 1) return AGES_ERR_INVALID_ARG;
    if (blob.count < 8 || blob.count > kMaxBlob) return AGES_ERR_CORRUPT_DATA;
    const uint32_t size = uint32_t(blob.count);
    const uint32_t hash = crc32(blob.data, size);

    uint32_t at = 0;
    while (at < ctx->assets.size() && ctx->assets[at]->id != asset_id) ++at;
    if (at < ctx->assets.size()) {
        const Asset& old = *ctx->assets[at];
        if (old.size == size && memcmp(old.words, blob.data, size) == 0) return AGES_OK;
        if (old.users) return AGES_ERR_STATE;
    }

    Asset* a = ctx->host.create<Asset>();
    if (!a) return AGES_ERR_OUT_OF_MEMORY;
    *a = Asset{};
    a->id = asset_id;
    a->size = size;
    a->hash = hash;
    a->words = ctx->host.alloc<uint64_t>((size + 7u) / 8u, AGES_MEM_ASSET);
    if (!a->words) {
        ctx->host.destroy(a);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    a->words[(size - 1u) / 8u] = 0;
    memcpy(a->words, blob.data, size);
    memcpy(&a->magic, blob.data, 4);
    const ages_result r = check_asset(*a);
    if (r != AGES_OK) {
        free_asset(ctx->host, a);
        return r;
    }
    if (at < ctx->assets.size()) {
        free_asset(ctx->host, ctx->assets[at]);
        ctx->assets[at] = a;
    } else if (!ctx->assets.push(a)) {
        free_asset(ctx->host, a);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i]->id != asset_id) continue;
        if (ctx->assets[i]->users) return AGES_ERR_STATE;
        free_asset(ctx->host, ctx->assets[i]);
        ctx->assets.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_gplay_world_desc* desc, ages_gplay_world* out_world)
{
    if (!ctx || !desc || !out_world || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_GPLAY_WORLD_DESC_VERSION) return AGES_ERR_VERSION;
    out_world->id = 0;
    if (ctx->world_pool.size() >= AGES_GPLAY_MAX_WORLDS) return AGES_ERR_STATE;
    World* world = ctx->host.create<World>(ctx->host);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->world_pool.alloc();
    if (id == AGES_NULL_ID) {
        ctx->host.destroy(world);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t index = HandlePool::index(id);
    ages_result r = index < ctx->worlds.size() || ctx->worlds.resize(index + 1u) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK) r = init_world(*ctx, *world, *desc);
    if (r != AGES_OK) {
        free_world(*ctx, world);
        ctx->world_pool.free(id);
        return r;
    }
    ctx->worlds[index] = world;
    out_world->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_gplay_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ctx->worlds[HandlePool::index(world.id)] = nullptr;
    free_world(*ctx, w);
    ctx->world_pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL commands_drain(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_cmd* out_cmds,
                                     uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out_cmds)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint32_t size = w->commands.size();
    const uint32_t n = capacity < size ? capacity : size;
    if (n) {
        memcpy(out_cmds, w->commands.data(), size_t(n) * sizeof(ages_gplay_cmd));
        memmove(w->commands.data(), w->commands.data() + n, size_t(size - n) * sizeof(ages_gplay_cmd));
        w->commands.resize(size - n);
    }
    *out_count = n;
    return AGES_OK;
}

}  // namespace gplay
}  // namespace ages
