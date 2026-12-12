// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Wave table storage and the AUDIO render entry point. Tables are host assets,
// so they are not part of the state blob.
#include <string.h>

#include "epic/table/sampler.hpp"
#include "src/am_internal.hpp"

namespace ages {
namespace am {

struct Table {
    uint32_t id; /* published last, read with acquire by the audio thread */
    uint32_t count;
    float* samples;
};

struct Tables {
    Table items[AGES_AM_MAX_TABLES];
};

namespace {

Table* table_find(Tables& tables, uint32_t id)
{
    for (Table& t : tables.items)
        if (__atomic_load_n(&t.id, __ATOMIC_ACQUIRE) == id) return &t;
    return nullptr;
}

}  // namespace

ages_result tables_init(ages_plugin_ctx* ctx)
{
    ctx->tables = ctx->host.create<Tables>();
    return ctx->tables ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void tables_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx->tables) return;
    for (Table& t : ctx->tables->items) ctx->host.free(t.samples);
    ctx->host.destroy(ctx->tables);
    ctx->tables = nullptr;
}

namespace api {

ages_result AGES_CALL table_register(ages_plugin_ctx* ctx, uint32_t table_id, const float* samples, uint32_t count)
{
    if (!ctx || !table_id || !samples || !count || count > AGES_AM_MAX_TABLE_SAMPLES) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!__builtin_isfinite(samples[i])) return AGES_ERR_INVALID_ARG;
    Table* slot = table_find(*ctx->tables, table_id);
    const bool replacing = slot != nullptr;
    if (!slot) slot = table_find(*ctx->tables, 0u);
    if (!slot) return AGES_ERR_BUFFER_TOO_SMALL;
    float* copy = ctx->host.alloc<float>(count);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, samples, size_t(count) * sizeof(float));
    float* old = slot->samples;
    slot->samples = copy;
    slot->count = count;
    if (!replacing) __atomic_store_n(&slot->id, table_id, __ATOMIC_RELEASE);
    ctx->host.free(old);
    return AGES_OK;
}

ages_result AGES_CALL table_unregister(ages_plugin_ctx* ctx, uint32_t table_id)
{
    if (!ctx || !table_id) return AGES_ERR_INVALID_ARG;
    Table* slot = table_find(*ctx->tables, table_id);
    if (!slot) return AGES_ERR_NOT_FOUND;
    __atomic_store_n(&slot->id, 0u, __ATOMIC_RELEASE);
    ctx->host.free(slot->samples);
    slot->samples = nullptr;
    slot->count = 0;
    return AGES_OK;
}

ages_result AGES_CALL table_render(ages_plugin_ctx* ctx, const ages_am_table_render* render)
{
    if (!ctx || !render || render->size < sizeof *render || render->version != 1) return AGES_ERR_INVALID_ARG;
    const ages_am_table_render& r = *render;
    if (!r.table_id || !r.state || (r.frames && !r.out) || !(r.sample_rate > 0.0f) ||
        !__builtin_isfinite(r.sample_rate) || !__builtin_isfinite(r.frequency) || !__builtin_isfinite(r.amplitude) ||
        !__builtin_isfinite(r.offset) || !__builtin_isfinite(r.phase) || r.interpolation < AGES_AM_INTERP_NONE ||
        r.interpolation > AGES_AM_INTERP_CUBIC)
        return AGES_ERR_INVALID_ARG;
    const Table* t = table_find(*ctx->tables, r.table_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    table_sample(t->samples, t->count, r);
    return AGES_OK;
}

}  // namespace api
}  // namespace am
}  // namespace ages
