// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The state blob (DESIGN section 9): configuration and instances. Graphs and
// images are host assets; the pool and any open plan are not saved.
#include "tg_internal.hpp"

namespace ages {
namespace tg {
namespace {

constexpr uint32_t kChunkConfig = AGES_FOURCC('T', 'G', 'C', 'F');
constexpr uint32_t kChunkInstances = AGES_FOURCC('T', 'G', 'I', 'N');

struct ConfigRecord {
    uint64_t budget;
    uint32_t tile_log2;
    uint32_t zero;
};
struct InstanceRecord {
    uint64_t graph_id;
    uint64_t user;
    uint64_t revision;
    uint32_t seed;
    int32_t log2_width;
    int32_t log2_height;
    uint32_t value_count;
};
static_assert(sizeof(ConfigRecord) == 16 && sizeof(InstanceRecord) == 40, "no padding in state records");

void drop_instances(ages_plugin_ctx* ctx)
{
    for (Instance* inst : ctx->instance_data) ctx->host.destroy(inst);
    ctx->instance_data.clear();
    ctx->instances.clear();
}

bool valid_override(int32_t v) { return v == 0 || (v >= AGES_TG_MIN_SIZE_LOG2 && v <= AGES_TG_MAX_SIZE_LOG2); }

ages_result load_instances(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result result = ctx->instances.load(r);
    if (result != AGES_OK) return result;
    if (ctx->instances.size() > AGES_TG_MAX_INSTANCES) return AGES_ERR_CORRUPT_DATA;
    // Zero-filled, so drop_instances is safe after a partial load.
    if (!ctx->instance_data.resize(ctx->instances.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        InstanceRecord rec;
        result = r.get(&rec);
        if (result != AGES_OK) return result;
        if (rec.value_count > AGES_TG_MAX_PARAMS || !valid_override(rec.log2_width) ||
            !valid_override(rec.log2_height))
            return AGES_ERR_CORRUPT_DATA;
        Instance* inst = ctx->host.create<Instance>(ctx->host);
        if (!inst) return AGES_ERR_OUT_OF_MEMORY;
        ctx->instance_data[ctx->instances.index_at(i)] = inst;
        inst->graph_id = rec.graph_id;
        inst->user = rec.user;
        inst->revision = rec.revision;
        inst->seed = rec.seed;
        inst->log2_width = rec.log2_width;
        inst->log2_height = rec.log2_height;
        result = r.read_array(&inst->values, rec.value_count);
        if (result != AGES_OK) return result;
        for (const ages_tg_param_value& v : inst->values) {
            bool ok = numeric_type(v.type) || v.type == AGES_TG_TYPE_IMAGE_REF;
            for (const float f : v.value) ok = ok && __builtin_isfinite(f);
            if (!ok) return AGES_ERR_CORRUPT_DATA;
        }
        // A graph registered already: take its parameter order now. Otherwise
        // graph_register does it later.
        const Graph* g = ctx->graph(inst->graph_id);
        if (g && !instance_rematch(ctx->host, inst, *g)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "texgraph", AGES_TG_STATE_SCHEMA);
    const ConfigRecord config = {ctx->budget, ctx->tile_log2, 0};
    w.begin_chunk(kChunkConfig, 1, AGES_CHUNK_REQUIRED);
    w.put(config);
    w.end_chunk();
    w.begin_chunk(kChunkInstances, 1, AGES_CHUNK_REQUIRED);
    ctx->instances.save(w);
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        const Instance& inst = *ctx->instance_data[ctx->instances.index_at(i)];
        const InstanceRecord rec = {inst.graph_id,   inst.user,        inst.revision,    inst.seed,
                                    inst.log2_width, inst.log2_height, inst.values.size()};
        w.put(rec);
        w.write(inst.values.data(), uint64_t(inst.values.size()) * sizeof(ages_tg_param_value));
    }
    w.end_chunk();
    return w.finish(out);  // errors are sticky
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->instances.size() || ctx->plan.open) return AGES_ERR_STATE;
    BlobReader r;
    ages_result result = r.open(blob, blob_size, "texgraph");
    if (result != AGES_OK) return result;
    if (r.schema() != AGES_TG_STATE_SCHEMA) return AGES_ERR_VERSION;

    ConfigRecord config = {AGES_TG_DEFAULT_BUDGET_BYTES, AGES_TG_DEFAULT_TILE_LOG2, 0};
    bool loaded_instances = false;
    ages_state_chunk chunk;
    while (result == AGES_OK && r.next_chunk(&chunk)) {
        if (chunk.tag == kChunkConfig && chunk.version == 1) {
            result = r.get(&config);
            if (result == AGES_OK && (!config.budget || config.tile_log2 < 6 || config.tile_log2 > 13))
                result = AGES_ERR_CORRUPT_DATA;
        } else if (chunk.tag == kChunkInstances && chunk.version == 1 && !loaded_instances) {
            loaded_instances = true;
            result = load_instances(ctx, r);
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            result = AGES_ERR_VERSION;
        }
    }
    if (result != AGES_OK) {
        drop_instances(ctx);
        return result;
    }
    ctx->budget = config.budget;
    ctx->tile_log2 = config.tile_log2;
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages
