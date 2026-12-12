// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: one required VMIN chunk. Assets are not saved; the host registers
// them again under the same ids before state_load. When a program's content hash
// changed, node state and work memory are dropped (setup runs again) and graph
// variables are carried over by name and type.
#include <string.h>

#include "ages/core/blob.hpp"
#include "context.hpp"

namespace ages {
namespace rigvm {
namespace {

constexpr uint32_t kInstancesVersion = 1;

#ifdef AGES_TEST_STATE_SCHEMA
constexpr uint32_t kSchema = AGES_TEST_STATE_SCHEMA;
#else
constexpr uint32_t kSchema = AGES_RIGVM_STATE_SCHEMA;
#endif

struct Record {
    ages_asset_id program;
    ages_asset_id hierarchy;
    uint64_t user_data;
    uint64_t program_hash;
    uint64_t hierarchy_hash;
    uint32_t seed;
    uint32_t max_instructions;
    uint32_t debug_flags;
    uint32_t evaluation;
    uint32_t needs_setup;
    uint32_t warnings;
    uint32_t rng[4];
    uint32_t variable_count;
    uint32_t work_bytes;
    uint32_t state_bytes;
    uint32_t element_count;
};

struct SavedVariable {
    uint32_t name_id;
    int32_t type;
    uint32_t value[12];
};

void save_instance(ages_plugin_ctx* ctx, BlobWriter& w, const Instance& inst)
{
    const ages::anim::Asset* program = ctx->registry.find(inst.program);
    const ages::anim::Asset* hierarchy = ctx->registry.find(inst.hierarchy_id);
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(program->blob);
    const uint32_t elements = inst.data.view.header->element_count;

    Record r = {};
    r.program = inst.program;
    r.hierarchy = inst.hierarchy_id;
    r.user_data = inst.user_data;
    r.program_hash = program->content_hash;
    r.hierarchy_hash = hierarchy->content_hash;
    r.seed = inst.seed;
    r.max_instructions = inst.max_instructions;
    r.debug_flags = inst.debug_flags;
    r.evaluation = inst.evaluation;
    r.needs_setup = inst.needs_setup;
    r.warnings = inst.warnings;
    memcpy(r.rng, inst.rng.s, sizeof r.rng);
    r.variable_count = h->variable_count;
    r.work_bytes = h->work_bytes;
    r.state_bytes = h->state_bytes;
    r.element_count = elements;
    w.put(r);

    const auto* v = reinterpret_cast<const ages_rigvm_variable_record*>(program->blob + h->variables_offset);
    for (uint32_t i = 0; i < h->variable_count; ++i) {
        SavedVariable s = {};
        s.name_id = v[i].name_id;
        s.type = v[i].type;
        memcpy(s.value, inst.external + v[i].offset, type_bytes(v[i].type));
        w.put(s);
    }
    if (h->work_bytes) w.write(inst.work, h->work_bytes);
    if (h->state_bytes) w.write(inst.state, h->state_bytes);
    w.write(inst.data.local, uint64_t(elements) * sizeof(ages_transform));
    w.write(inst.data.value, uint64_t(elements) * sizeof(ages_transform));
}

ages_result load_instance(ages_plugin_ctx* ctx, BlobReader& r, uint32_t index, uint64_t id)
{
    Record rec;
    ages_result res = r.get(&rec);
    if (res != AGES_OK) return res;
    if (rec.variable_count > AGES_RIGVM_MAX_VARIABLES || rec.element_count > AGES_RIGVM_MAX_ELEMENTS) {
        return AGES_ERR_CORRUPT_DATA;
    }
    Instance* inst = make_instance(ctx, index, id, rec.program, rec.hierarchy, &res);
    if (!inst) return res;
    const ages::anim::Asset* program = ctx->registry.find(rec.program);
    const ages::anim::Asset* hierarchy = ctx->registry.find(rec.hierarchy);
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(program->blob);
    inst->user_data = rec.user_data;
    inst->seed = rec.seed;
    inst->max_instructions = rec.max_instructions;
    inst->debug_flags = rec.debug_flags & AGES_RIGVM_DEBUG_TRACE;
    const bool same_program = rec.program_hash == program->content_hash && rec.work_bytes == h->work_bytes &&
                              rec.state_bytes == h->state_bytes;
    memcpy(inst->rng.s, rec.rng, sizeof rec.rng);
    if (!inst->rng.valid()) return AGES_ERR_CORRUPT_DATA;

    const auto* v = reinterpret_cast<const ages_rigvm_variable_record*>(program->blob + h->variables_offset);
    for (uint32_t i = 0; i < rec.variable_count; ++i) {
        SavedVariable s;
        if ((res = r.get(&s)) != AGES_OK) return res;
        for (uint32_t k = 0; k < h->variable_count; ++k) {
            if (v[k].name_id == s.name_id && v[k].type == s.type) {
                memcpy(inst->external + v[k].offset, s.value, type_bytes(s.type));
                break;
            }
        }
    }
    if (same_program) {
        if (h->work_bytes && (res = r.read(inst->work, h->work_bytes)) != AGES_OK) return res;
        if (h->state_bytes && (res = r.read(inst->state, h->state_bytes)) != AGES_OK) return res;
        inst->evaluation = rec.evaluation;
        inst->needs_setup = rec.needs_setup;
        inst->warnings = rec.warnings;
    } else {
        // Skip the old memory, a block at a time.
        uint64_t skip = uint64_t(rec.work_bytes) + rec.state_bytes;
        uint8_t sink[256];
        while (skip) {
            const uint64_t n = skip < sizeof sink ? skip : sizeof sink;
            if ((res = r.read(sink, n)) != AGES_OK) return res;
            skip -= n;
        }
    }
    // A changed hierarchy keeps its initial pose.
    const bool same_hierarchy = rec.hierarchy_hash == hierarchy->content_hash &&
                                rec.element_count == inst->data.view.header->element_count;
    if (same_hierarchy) {
        const uint64_t bytes = uint64_t(rec.element_count) * sizeof(ages_transform);
        if ((res = r.read(inst->data.local, bytes)) != AGES_OK) return res;
        if ((res = r.read(inst->data.value, bytes)) != AGES_OK) return res;
        for (uint32_t i = 0; i < rec.element_count; ++i) inst->data.flags[i] = AGES_RIGVM_LOCAL_VALID;
        hierarchy_resolve(inst->data);
    } else {
        uint64_t skip = 2ull * rec.element_count * sizeof(ages_transform);
        uint8_t sink[256];
        while (skip) {
            const uint64_t n = skip < sizeof sink ? skip : sizeof sink;
            if ((res = r.read(sink, n)) != AGES_OK) return res;
            skip -= n;
        }
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, AGES_RIGVM_SYSTEM_NAME);
    if (res != AGES_OK) return res;
    ages_state_chunk chunk;
    bool seen = false;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != AGES_RIGVM_CHUNK_INSTANCES) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version != kInstancesVersion || seen) return AGES_ERR_VERSION;
        seen = true;
        if ((res = ctx->pool.load(r)) != AGES_OK) return res;
        if (!ctx->instances.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
            res = load_instance(ctx, r, ctx->pool.index_at(i), ctx->pool.id_at(i));
            if (res != AGES_OK) return res;
        }
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_RIGVM_SYSTEM_NAME, kSchema);
    w.begin_chunk(AGES_RIGVM_CHUNK_INSTANCES, kInstancesVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(w);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) save_instance(ctx, w, *ctx->instances[ctx->pool.index_at(i)]);
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    destroy_instances(ctx);
    const ages_result res = load_chunks(ctx, blob, size);
    // Pool slots without an instance have a null entry; destroy skips them.
    if (res != AGES_OK) destroy_instances(ctx);
    return res;
}

}  // namespace rigvm
}  // namespace ages
