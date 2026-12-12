// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Condition states: handles, persistent values, the table functions and their
// part of the state blob. Evaluation is in epic/src/cond.cpp.
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/module.hpp"

namespace ages {
namespace gplay {
namespace {

constexpr uint32_t kMaxStates = 1u << 20;

CondState* find_state(World& world, ages_gplay_cond_state state)
{
    return world.cond_pool.valid(state.id) ? &world.conds[HandlePool::index(state.id)] : nullptr;
}

void invalidate_all(CondState& s)
{
    if (s.item_cache) memset(s.item_cache, int(AGES_GPLAY_COND_INVALID), s.asset->cond_query.condition_count);
    s.query_cache = uint8_t(AGES_GPLAY_COND_INVALID);
}

void release_state(Host host, CondState& s)
{
    host.free(s.item_cache);
    host.free(s.values);
    if (s.asset) --s.asset->users;
    s = CondState{};
}

// Takes a reference on the asset and allocates the state's arrays, all invalid
// and unwritten. On failure the state is released.
bool setup_state(Host host, CondState& s, Asset& asset, uint64_t user)
{
    s = CondState{};
    s.asset = &asset;
    ++asset.users;
    s.user = user;
    const cond::Query& q = asset.cond_query;
    if (q.condition_count) s.item_cache = host.alloc<uint8_t>(q.condition_count, AGES_MEM_STATE);
    if (q.persistent_count) s.values = host.alloc<StoredValue>(q.persistent_count, AGES_MEM_STATE);
    if ((q.condition_count && !s.item_cache) || (q.persistent_count && !s.values)) {
        release_state(host, s);
        return false;
    }
    if (s.values) memset(s.values, 0, size_t(q.persistent_count) * sizeof(StoredValue));
    invalidate_all(s);
    return true;
}

ages_result write_value(CondState& s, const ages_gplay_cond_write& write)
{
    const cond::Query& q = s.asset->cond_query;
    if (write.slot >= q.slot_count || !q.slot_persistent[write.slot]) return AGES_ERR_INVALID_ARG;
    const ages_gplay_value& in = write.value;
    const uint32_t type = q.slot_type[write.slot];
    StoredValue v = {};
    if (in.type != AGES_GPLAY_VALUE_NONE) {  // NONE clears the slot
        v.written = 1;
        v.type = type;
        if (type == AGES_GPLAY_VALUE_TAGS) {
            const uint32_t* ids = nullptr;
            if (in.type == AGES_GPLAY_VALUE_TAGS) {
                if (in.count > AGES_GPLAY_MAX_INLINE_TAGS) return AGES_ERR_INVALID_ARG;
                ids = in.words;
            } else if (in.type == AGES_GPLAY_VALUE_TAGS_REF) {
                if (in.count > AGES_GPLAY_MAX_VALUE_TAGS || (in.count && !in.tags)) return AGES_ERR_INVALID_ARG;
                ids = in.tags;
            } else {
                return AGES_ERR_INVALID_ARG;
            }
            v.count = in.count;
            if (in.count) memcpy(v.data, ids, size_t(in.count) * 4u);
        } else {
            if (in.type != type) return AGES_ERR_INVALID_ARG;
            memcpy(v.data, in.words, sizeof(in.words));
        }
    }
    s.values[q.slot_index[write.slot]] = v;

    bool touched = false;
    for (uint32_t i = 0; i < q.condition_count; ++i) {
        if (q.condition_slots[i] & (1u << write.slot)) {
            s.item_cache[i] = uint8_t(AGES_GPLAY_COND_INVALID);
            touched = true;
        }
    }
    if (touched) s.query_cache = uint8_t(AGES_GPLAY_COND_INVALID);
    return AGES_OK;
}

// The world and state of a MAIN call, or the error.
ages_result lookup(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_cond_state state, CondState** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out = find_state(*w, state);
    return *out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

}  // namespace

void clear_conds(ages_plugin_ctx& ctx, World& world)
{
    // By slot, not by live id: a failed load may leave slots only partly set.
    for (uint32_t i = 0; i < world.conds.size(); ++i)
        release_state(ctx.host, world.conds[i]);
    world.conds.clear();
    world.cond_pool.clear();
}

void reset_cond_caches(ages_plugin_ctx& ctx)
{
    for (uint32_t w = 0; w < ctx.worlds.size(); ++w) {
        World* world = ctx.worlds[w];
        if (!world) continue;
        for (uint32_t i = 0; i < world->conds.size(); ++i)
            if (world->conds[i].asset) invalidate_all(world->conds[i]);
    }
}

ages_result AGES_CALL cond_state_create(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t asset_id,
                                        uint64_t user, ages_gplay_cond_state* out_state)
{
    if (!ctx || !out_state) return AGES_ERR_INVALID_ARG;
    out_state->id = 0;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Asset* asset = find_asset(*ctx, asset_id, AGES_GPLAY_COND_MAGIC);
    if (!asset) return AGES_ERR_NOT_FOUND;
    if (w->cond_pool.size() >= kMaxStates) return AGES_ERR_STATE;
    const uint64_t id = w->cond_pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if ((index >= w->conds.size() && !w->conds.resize(index + 1u))
        || !setup_state(ctx->host, w->conds[index], *asset, user)) {
        w->cond_pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    out_state->id = id;
    return AGES_OK;
}

ages_result AGES_CALL cond_state_destroy(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_cond_state state)
{
    CondState* s = nullptr;
    const ages_result r = lookup(ctx, world, state, &s);
    if (r != AGES_OK) return r;
    release_state(ctx->host, *s);
    find_world(*ctx, world)->cond_pool.free(state.id);
    return AGES_OK;
}

ages_result AGES_CALL cond_activate(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_cond_state state)
{
    CondState* s = nullptr;
    const ages_result r = lookup(ctx, world, state, &s);
    if (r != AGES_OK) return r;
    if (s->active) return AGES_OK;
    const cond::Query& q = s->asset->cond_query;
    for (uint32_t i = 0; i < q.slot_count; ++i)
        if ((q.read_mask & (1u << i)) && q.slot_persistent[i] && !s->values[q.slot_index[i]].written)
            return AGES_ERR_STATE;
    invalidate_all(*s);
    s->active = 1;
    return AGES_OK;
}

ages_result AGES_CALL cond_deactivate(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_cond_state state)
{
    CondState* s = nullptr;
    const ages_result r = lookup(ctx, world, state, &s);
    if (r != AGES_OK) return r;
    s->active = 0;
    invalidate_all(*s);
    return AGES_OK;
}

ages_result AGES_CALL cond_write(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_cond_write* writes,
                                 uint32_t count)
{
    if (!ctx || (count && !writes)) return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        CondState* s = find_state(*w, writes[i].state);
        const ages_result r = s ? write_value(*s, writes[i]) : AGES_ERR_INVALID_HANDLE;
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL cond_eval_range(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_cview* states,
                                      const ages_cview* values, uint32_t value_stride, uint32_t begin, uint32_t end,
                                      const ages_view* results)
{
    if (!ctx || !states || !results || begin > end) return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (begin == end) return AGES_OK;
    if (!states->data || states->stride < sizeof(ages_gplay_cond_state) || states->count < end || !results->data
        || results->stride < sizeof(int32_t) || results->count < end)
        return AGES_ERR_INVALID_ARG;
    if (value_stride
        && (!values || !values->data || values->stride < sizeof(ages_gplay_value)
            || values->count < uint64_t(end) * value_stride))
        return AGES_ERR_INVALID_ARG;

    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_gplay_cond_state handle;
        memcpy(&handle, static_cast<const uint8_t*>(states->data) + uint64_t(i) * states->stride, sizeof(handle));
        int32_t result = 0;
        CondState* s = find_state(*w, handle);
        if (!s) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_HANDLE;
        } else {
            const cond::Query& q = s->asset->cond_query;
            // A cached result and an empty query need no activation.
            if (s->active || q.condition_count == 0 || s->query_cache != uint8_t(AGES_GPLAY_COND_INVALID)) {
                cond::SlotValue slots[AGES_GPLAY_MAX_CONTEXT_SLOTS];
                ages_gplay_value dynamic[AGES_GPLAY_MAX_CONTEXT_SLOTS];
                for (uint32_t k = 0; k < q.slot_count; ++k) {
                    cond::SlotValue& slot = slots[k];
                    slot = cond::SlotValue{AGES_GPLAY_VALUE_NONE, 0, nullptr};
                    const uint32_t at = q.slot_index[k];
                    if (q.slot_persistent[k]) {
                        const StoredValue& v = s->values[at];
                        if (v.written) slot = cond::SlotValue{v.type, v.count, v.data};
                    } else if (at < value_stride) {
                        ages_gplay_value& d = dynamic[k];
                        memcpy(&d,
                               static_cast<const uint8_t*>(values->data)
                                   + (uint64_t(i) * value_stride + at) * values->stride,
                               sizeof(d));
                        const uint32_t type = q.slot_type[k];
                        if (type == AGES_GPLAY_VALUE_TAGS) {
                            if (d.type == AGES_GPLAY_VALUE_TAGS && d.count <= AGES_GPLAY_MAX_INLINE_TAGS)
                                slot = cond::SlotValue{type, d.count, d.words};
                            else if (d.type == AGES_GPLAY_VALUE_TAGS_REF && d.count <= AGES_GPLAY_MAX_VALUE_TAGS
                                     && (d.tags || !d.count))
                                slot = cond::SlotValue{type, d.count, d.tags};
                        } else if (d.type == type) {
                            slot = cond::SlotValue{type, 0, d.words};
                        }
                    }
                }
                result = cond::evaluate(s->asset->data(), q, ctx->dictionary, slots, s->item_cache, &s->query_cache);
            }
        }
        memcpy(static_cast<uint8_t*>(results->data) + uint64_t(i) * results->stride, &result, sizeof(result));
    }
    return first;
}

ages_result AGES_CALL cond_describe(ages_plugin_ctx* ctx, uint64_t asset_id, char* out_utf8, uint32_t capacity,
                                    uint32_t* out_len)
{
    if (!ctx || !out_len || (capacity && !out_utf8)) return AGES_ERR_INVALID_ARG;
    const Asset* asset = find_asset(*ctx, asset_id, AGES_GPLAY_COND_MAGIC);
    if (!asset) return AGES_ERR_NOT_FOUND;
    Text text = {out_utf8, capacity, 0};
    cond::describe(asset->data(), asset->cond_query, ctx->dictionary, text);
    return text.finish(out_len);
}

ages_result AGES_CALL cond_validate(ages_plugin_ctx* ctx, ages_cview blob, char* out_utf8, uint32_t capacity,
                                    uint32_t* out_len)
{
    if (!ctx || !blob.data || blob.stride != 1 || !out_len || (capacity && !out_utf8)) return AGES_ERR_INVALID_ARG;
    if (blob.count > (1u << 26)) return AGES_ERR_CORRUPT_DATA;
    Array<uint64_t> words(ctx->host, AGES_MEM_TEMP);
    if (!words.resize(uint32_t(blob.count / 8u) + 1u)) return AGES_ERR_OUT_OF_MEMORY;
    if (blob.count) memcpy(words.data(), blob.data, size_t(blob.count));
    cond::Query query;
    Text text = {out_utf8, capacity, 0};
    // The problems are the answer: an invalid blob is not a failed call.
    cond::parse(reinterpret_cast<const uint8_t*>(words.data()), blob.count, &query, &text);
    return text.finish(out_len);
}

bool save_conds(const World& world, BlobWriter& w)
{
    if (!world.cond_pool.save(w)) return false;
    for (uint32_t i = 0; i < world.cond_pool.size(); ++i) {
        const CondState& s = world.conds[world.cond_pool.index_at(i)];
        const cond::Query& q = s.asset->cond_query;
        w.put(s.asset->id);
        w.put(s.user);
        w.put(s.asset->hash);
        w.put(s.active);
        w.put(uint32_t(s.query_cache));
        w.put(q.condition_count);
        w.put(q.persistent_count);
        if (q.condition_count) w.write(s.item_cache, q.condition_count);
        if (q.persistent_count) w.write(s.values, uint64_t(q.persistent_count) * sizeof(StoredValue));
    }
    return w.ok();
}

ages_result load_conds(ages_plugin_ctx& ctx, World& world, BlobReader& r)
{
    ages_result e = world.cond_pool.load(r);
    if (e != AGES_OK) return e;
    if (world.cond_pool.slot_count() > kMaxStates) return AGES_ERR_CORRUPT_DATA;
    if (!world.conds.resize(world.cond_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t changed = 0;
    for (uint32_t i = 0; i < world.cond_pool.size(); ++i) {
        uint64_t asset_id, user;
        uint32_t hash, active, query_cache, condition_count, persistent_count;
        if ((e = r.get(&asset_id)) != AGES_OK || (e = r.get(&user)) != AGES_OK || (e = r.get(&hash)) != AGES_OK
            || (e = r.get(&active)) != AGES_OK || (e = r.get(&query_cache)) != AGES_OK
            || (e = r.get(&condition_count)) != AGES_OK || (e = r.get(&persistent_count)) != AGES_OK)
            return e;
        if (active > 1 || query_cache > AGES_GPLAY_COND_INVALID || condition_count > AGES_GPLAY_MAX_CONDITIONS
            || persistent_count > AGES_GPLAY_MAX_CONTEXT_SLOTS)
            return AGES_ERR_CORRUPT_DATA;
        Asset* asset = find_asset(ctx, asset_id, AGES_GPLAY_COND_MAGIC);
        if (!asset) {
            ctx.host.logf(AGES_LOG_ERROR, "gplay", "state needs asset %llu, which is not registered",
                          static_cast<unsigned long long>(asset_id));
            return AGES_ERR_STATE;
        }
        CondState& s = world.conds[world.cond_pool.index_at(i)];
        if (!setup_state(ctx.host, s, *asset, user)) return AGES_ERR_OUT_OF_MEMORY;
        const bool same = asset->hash == hash;
        if (same && (condition_count != asset->cond_query.condition_count || persistent_count != asset->cond_query.persistent_count))
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < condition_count; ++k) {
            uint8_t cached;
            if ((e = r.get(&cached)) != AGES_OK) return e;
            if (cached > AGES_GPLAY_COND_INVALID) return AGES_ERR_CORRUPT_DATA;
            if (same) s.item_cache[k] = cached;
        }
        for (uint32_t k = 0; k < persistent_count; ++k) {
            StoredValue v;
            if ((e = r.get(&v)) != AGES_OK) return e;
            if (v.written > 1 || v.type > AGES_GPLAY_VALUE_TAGS || v.count > AGES_GPLAY_MAX_VALUE_TAGS)
                return AGES_ERR_CORRUPT_DATA;
            if (same) s.values[k] = v;
        }
        if (same) {
            s.active = active;
            s.query_cache = uint8_t(query_cache);
        } else {
            ++changed;  // starts again: unwritten and inactive
        }
    }
    if (changed) ctx.host.logf(AGES_LOG_WARN, "gplay", "%u condition states reset: their asset changed", changed);
    return AGES_OK;
}

}  // namespace gplay
}  // namespace ages
