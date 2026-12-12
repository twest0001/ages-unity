// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: chunk CINS = the instance handle pool, then one record per live
// instance (model id, state, set values). Models are re-registered by the host;
// builds are not saved. The blob is untrusted.
#include "custom_internal.hpp"

namespace ages {
namespace custom {
namespace {

constexpr uint32_t kChunkInstances = AGES_FOURCC('C', 'I', 'N', 'S');
constexpr uint32_t kChunkVersion = 1;

ages_result load_instances(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result result = ctx->instances.load(r);
    if (result != AGES_OK) return result;
    if (!ctx->instance_data.resize(ctx->instances.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t k = 0; k < ctx->instances.size(); ++k) {
        Instance& in = ctx->instance_data[ctx->instances.index_at(k)];
        uint32_t count = 0;
        if (r.get(&in.model) != AGES_OK || r.get(&in.state) != AGES_OK || r.get(&count) != AGES_OK)
            return AGES_ERR_CORRUPT_DATA;
        if (count > AGES_CUSTOM_MAX_PARAMS || count * uint64_t(sizeof(StoredValue)) > r.remaining())
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < count; ++i) {
            StoredValue v;
            if (r.get(&v) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            if (v.value.type < AGES_CUSTOM_PARAM_BOOL || v.value.type > AGES_CUSTOM_PARAM_PROJECTOR)
                return AGES_ERR_CORRUPT_DATA;
            if (!store_value(ctx, in, v.name_id, v.value)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

}  // namespace

static_assert(sizeof(StoredValue) == 40, "StoredValue is written as is");

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "custom", AGES_CUSTOM_STATE_SCHEMA);
    w.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->instances.save(w);
    for (uint32_t k = 0; k < ctx->instances.size(); ++k) {
        const Instance& in = ctx->instance_data[ctx->instances.index_at(k)];
        w.put(in.model);
        w.put(in.state);
        w.put(in.count);
        for (uint32_t i = 0; i < in.count; ++i) w.put(in.values[i]);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    BlobReader r;
    ages_result result = r.open(blob, size, "custom");
    if (result != AGES_OK) return result;
    if (r.schema() != AGES_CUSTOM_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_state(ctx, true);
    ages_state_chunk chunk;
    while (result == AGES_OK && r.next_chunk(&chunk)) {
        if (chunk.tag == kChunkInstances && chunk.version == kChunkVersion) result = load_instances(ctx, r);
        else if (chunk.flags & AGES_CHUNK_REQUIRED) result = AGES_ERR_VERSION;
    }
    if (result != AGES_OK) clear_state(ctx, true);
    return result;
}

}  // namespace custom
}  // namespace ages
