// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances, overrides, rebuilds, the dirty queue and the READ calls.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

// Writes a versioned output struct the way the caller sized it.
ages_result put_out(void* out, const void* src, uint32_t bytes, uint32_t version)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    uint32_t head[2];
    memcpy(head, out, sizeof(head));
    if (head[0] < sizeof(head)) return AGES_ERR_INVALID_ARG;
    if (head[1] < 1 || head[1] > version) return AGES_ERR_VERSION;
    const uint32_t n = head[0] < bytes ? head[0] & ~3u : bytes;
    memcpy(static_cast<char*>(out) + sizeof(head), static_cast<const char*>(src) + sizeof(head), n - sizeof(head));
    return AGES_OK;
}

ages_result read_options(const ages_mat_compile_options* options, Overrides* ov)
{
    ov->max_closures = AGES_MAT_MAX_CLOSURES;
    ov->feature_mask = AGES_MAT_LAYER_ALL;
    if (!options) return AGES_OK;
    if (options->size < sizeof(*options)) return AGES_ERR_INVALID_ARG;
    if (options->version != AGES_MAT_COMPILE_OPTIONS_VERSION) return AGES_ERR_VERSION;
    if (options->max_closures > AGES_MAT_MAX_CLOSURES || (options->feature_mask & ~AGES_MAT_LAYER_ALL))
        return AGES_ERR_INVALID_ARG;
    if (options->max_closures) ov->max_closures = options->max_closures;
    ov->feature_mask = options->feature_mask;
    return AGES_OK;
}

// A new instance holding `ov` (whose params it takes over), compiled. On any
// failure nothing is left behind and ov.params is freed.
ages_result add_instance(ages_plugin_ctx* ctx, Overrides& ov, ages_mat_instance* out)
{
    const uint64_t id = ctx->instances.alloc();
    if (id == AGES_NULL_ID) {
        if (ov.params) ctx->host.free(ov.params);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->instance_data.size() && !ctx->instance_data.resize(index + 1)) {
        if (ov.params) ctx->host.free(ov.params);
        ctx->instances.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Instance& in = ctx->instance_data[index];
    memset(static_cast<void*>(&in), 0, sizeof(in));
    in.ov = ov;
    const ages_result r = rebuild(*ctx, in);
    if (r != AGES_OK) {
        ctx->release(in);
        ctx->instances.free(id);
        return r;
    }
    out->id = id;
    return AGES_OK;
}

bool same_key(const ages_mat_param& a, const ages_mat_param& b)
{
    return a.entry_path == b.entry_path && a.target == b.target && a.index == b.index;
}

bool reserve_params(ages_plugin_ctx& ctx, Overrides& ov, uint32_t count)
{
    if (count <= ov.param_cap) return true;
    uint32_t cap = ov.param_cap < 8 ? 8 : ov.param_cap;
    while (cap < count) cap *= 2;
    ages_mat_param* bigger = ctx.host.alloc<ages_mat_param>(cap, AGES_MEM_STATE);
    if (!bigger) return false;
    if (ov.param_count) memcpy(bigger, ov.params, ov.param_count * sizeof(*bigger));
    if (ov.params) ctx.host.free(ov.params);
    ov.params = bigger;
    ov.param_cap = cap;
    return true;
}

// Adds or replaces the overrides, all or none.
ages_result upsert(ages_plugin_ctx& ctx, Overrides& ov, const ages_mat_param* params, uint32_t count)
{
    uint32_t added = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!param_ok(params[i])) return AGES_ERR_INVALID_ARG;
        bool known = false;
        for (uint32_t k = 0; k < ov.param_count && !known; ++k) known = same_key(ov.params[k], params[i]);
        for (uint32_t k = 0; k < i && !known; ++k) known = same_key(params[k], params[i]);
        if (!known) ++added;
    }
    if (ov.param_count + added > AGES_MAT_MAX_OVERRIDES) return AGES_ERR_STATE;
    if (!reserve_params(ctx, ov, ov.param_count + added)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        ages_mat_param p = params[i];
        p._pad0 = 0;
        uint32_t k = 0;
        while (k < ov.param_count && !same_key(ov.params[k], p)) ++k;
        ov.params[k] = p;
        if (k == ov.param_count) ++ov.param_count;
    }
    return AGES_OK;
}

}  // namespace

bool param_ok(const ages_mat_param& p)
{
    if (p.target < AGES_MAT_TARGET_ATTR || p.target > AGES_MAT_TARGET_ALPHA_CUTOFF || !finite4(p.value)) return false;
    if (p.target == AGES_MAT_TARGET_ATTR) return p.index < AGES_MAT_ATTR_COUNT;
    if (p.target == AGES_MAT_TARGET_ALPHA_CUTOFF && p.entry_path != 0) return false;
    return p.index == 0;
}

ages_result rebuild(ages_plugin_ctx& ctx, Instance& in)
{
    Compiled c;
    ages_result r = compile(ctx, in.ov, &c);
    if (r == AGES_OK) r = add_topology(ctx, c.hash, c.ir);
    if (r == AGES_OK && !in.block) {
        in.block = ctx.host.alloc<ages_mat_f4>(AGES_MAT_MAX_PARAM_F4, AGES_MEM_STATE);
        if (!in.block) r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_OK) {  // keep the last good block
        in.error = r;
        in.dirty |= AGES_MAT_DIRTY_FAILED;
        return r;
    }

    ages_mat_f4 block[AGES_MAT_MAX_PARAM_F4];
    ages_mat_texture_slot slots[AGES_MAT_MAX_TEXTURES];
    memset(block, 0, sizeof(block));
    memset(slots, 0, sizeof(slots));
    write_block(ctx, in.ov, c, block, slots);

    ages_mat_compiled info;
    fill_info(c, &info);
    if (!in.info.param_f4_count || in.info.topology_hash != info.topology_hash) {
        in.dirty |= AGES_MAT_DIRTY_TOPOLOGY | AGES_MAT_DIRTY_PARAMS | AGES_MAT_DIRTY_TEXTURES;
    } else {
        if (memcmp(in.block, block, info.param_f4_count * sizeof(block[0]))) in.dirty |= AGES_MAT_DIRTY_PARAMS;
        if (memcmp(in.slots, slots, sizeof(slots))) in.dirty |= AGES_MAT_DIRTY_TEXTURES;
    }
    memcpy(in.block, block, sizeof(block));
    memcpy(in.slots, slots, sizeof(slots));
    in.info = info;
    in.error = AGES_OK;
    in.dirty &= ~AGES_MAT_DIRTY_FAILED;
    return AGES_OK;
}

void rebuild_all(ages_plugin_ctx& ctx)
{
    // Failures are reported per instance through the dirty queue.
    for (uint32_t i = 0; i < ctx.instances.size(); ++i)
        rebuild(ctx, ctx.instance_data[ctx.instances.index_at(i)]);
}

ages_result AGES_CALL material_compile(ages_plugin_ctx* ctx, uint32_t material_id,
                                       const ages_mat_compile_options* options, ages_mat_compiled* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    Overrides ov;
    memset(&ov, 0, sizeof(ov));
    ov.material_id = material_id;
    ages_result r = read_options(options, &ov);
    if (r != AGES_OK) return r;
    Compiled c;
    r = compile(*ctx, ov, &c);
    if (r != AGES_OK) return r;
    r = add_topology(*ctx, c.hash, c.ir);
    if (r != AGES_OK) return r;
    ages_mat_compiled info;
    fill_info(c, &info);
    return put_out(out, &info, sizeof(info), AGES_MAT_COMPILED_VERSION);
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, uint32_t material_id,
                                      const ages_mat_compile_options* options, ages_mat_instance* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (ctx->instances.size() >= AGES_MAT_MAX_INSTANCES) return AGES_ERR_STATE;
    Overrides ov;
    memset(&ov, 0, sizeof(ov));
    ov.material_id = material_id;
    const ages_result r = read_options(options, &ov);
    if (r != AGES_OK) return r;
    return add_instance(ctx, ov, out);
}

ages_result AGES_CALL instance_clone(ages_plugin_ctx* ctx, ages_mat_instance source, ages_mat_instance* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const Instance* src = ctx->instance(source);
    if (!src) return AGES_ERR_INVALID_HANDLE;
    if (ctx->instances.size() >= AGES_MAT_MAX_INSTANCES) return AGES_ERR_STATE;
    Overrides ov = src->ov;  // a copy: adding may move the instance array
    ov.params = nullptr;
    ov.param_cap = 0;
    ov.param_count = 0;
    if (src->ov.param_count) {
        if (!reserve_params(*ctx, ov, src->ov.param_count)) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(ov.params, src->ov.params, src->ov.param_count * sizeof(*ov.params));
        ov.param_count = src->ov.param_count;
    }
    return add_instance(ctx, ov, out);
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_mat_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    ctx->release(*in);
    ctx->instances.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_mat_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    in->ov.param_count = 0;
    in->ov.texture_count = 0;
    in->ov.switch_count = 0;
    return rebuild(*ctx, *in);
}

ages_result AGES_CALL instance_set_params(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                          const ages_mat_param* params, uint32_t count)
{
    if (!ctx || (count && !params) || count > AGES_MAT_MAX_OVERRIDES) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = upsert(*ctx, in->ov, params, count);
    return r == AGES_OK ? rebuild(*ctx, *in) : r;
}

ages_result AGES_CALL set_params_batch(ages_plugin_ctx* ctx, const ages_mat_instance* instances,
                                       const ages_mat_param* params, uint32_t count, uint32_t* out_skipped)
{
    if (!ctx || (count && (!instances || !params))) return AGES_ERR_INVALID_ARG;
    uint32_t skipped = 0;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = ctx->instance(instances[i]);
        if (in && upsert(*ctx, in->ov, &params[i], 1) == AGES_OK) in->pending = 1;
        else ++skipped;
    }
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = ctx->instance(instances[i]);
        if (!in || !in->pending) continue;
        in->pending = 0;
        rebuild(*ctx, *in);  // a failure shows in the dirty queue
    }
    if (out_skipped) *out_skipped = skipped;
    return AGES_OK;
}

ages_result AGES_CALL instance_set_textures(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                            const ages_mat_texture_override* items, uint32_t count)
{
    if (!ctx || (count && !items)) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    // Work on a copy so that a failure changes nothing.
    ages_mat_texture_override next[AGES_MAT_MAX_TEXTURES];
    memcpy(next, in->ov.textures, sizeof(next));
    uint32_t n = in->ov.texture_count;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_mat_texture_override& t = items[i];
        if (!t.default_id) return AGES_ERR_INVALID_ARG;
        uint32_t k = 0;
        while (k < n && next[k].default_id != t.default_id) ++k;
        if (!t.texture_id) {  // remove
            if (k < n) next[k] = next[--n];
            continue;
        }
        if (k == n) {
            if (n >= AGES_MAT_MAX_TEXTURES) return AGES_ERR_STATE;
            ++n;
        }
        next[k] = t;
    }
    memcpy(in->ov.textures, next, sizeof(next));
    in->ov.texture_count = n;
    return rebuild(*ctx, *in);
}

ages_result AGES_CALL instance_set_layer(ages_plugin_ctx* ctx, ages_mat_instance instance, uint32_t entry_path,
                                         uint32_t enabled)
{
    if (!ctx || !entry_path) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    Overrides& ov = in->ov;
    uint32_t k = 0;
    while (k < ov.switch_count && ov.switches[k].path != entry_path) ++k;
    if (k == ov.switch_count) {
        if (k >= AGES_MAT_MAX_SWITCHES) return AGES_ERR_STATE;
        ++ov.switch_count;
    }
    ov.switches[k].path = entry_path;
    ov.switches[k].enabled = enabled ? 1u : 0u;
    return rebuild(*ctx, *in);
}

ages_result AGES_CALL take_dirty(ages_plugin_ctx* ctx, ages_mat_dirty* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    uint32_t n = 0;
    for (uint32_t i = 0; i < ctx->instances.size() && n < capacity; ++i) {
        Instance& in = ctx->instance_data[ctx->instances.index_at(i)];
        if (!in.dirty) continue;
        out[n].instance.id = ctx->instances.id_at(i);
        out[n].flags = in.dirty;
        out[n].error = (in.dirty & AGES_MAT_DIRTY_FAILED) ? in.error : AGES_OK;
        in.dirty = 0;
        ++n;
    }
    *out_count = n;
    return AGES_OK;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_compiled* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (!in->info.param_f4_count) return AGES_ERR_STATE;
    return put_out(out, &in->info, sizeof(in->info), AGES_MAT_COMPILED_VERSION);
}

ages_result AGES_CALL instance_write_params(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_f4* out,
                                            uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (!in->info.param_f4_count) return AGES_ERR_STATE;
    *out_count = in->info.param_f4_count;
    if (capacity < *out_count) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(out, in->block, *out_count * sizeof(*out));
    return AGES_OK;
}

ages_result AGES_CALL instance_textures(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_texture_slot* out,
                                        uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (!in->info.param_f4_count) return AGES_ERR_STATE;
    *out_count = in->info.texture_count;
    if (capacity < *out_count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (*out_count) memcpy(out, in->slots, *out_count * sizeof(*out));
    return AGES_OK;
}

ages_result AGES_CALL topology_hlsl(ages_plugin_ctx* ctx, uint64_t topology_hash, char* out, uint64_t capacity,
                                    uint64_t* out_size)
{
    if (!ctx || !out_size || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Ir* ir = find_topology(*ctx, topology_hash);
    if (!ir) return AGES_ERR_NOT_FOUND;
    // A counting sink that copies while there is room: no allocation.
    struct Sink {
        char* out;
        uint64_t capacity, size;
    } sink = {out, capacity, 0};
    TextOut text = {&sink, [](void* user, const char* s, uint32_t n) {
                        Sink* k = static_cast<Sink*>(user);
                        if (k->size + n < k->capacity) memcpy(k->out + k->size, s, n);
                        k->size += n;
                        return true;
                    }};
    const ages_result r = ir_emit_hlsl(*ir, topology_hash, text);
    if (r != AGES_OK) return r;
    *out_size = sink.size + 1;
    if (!out) return AGES_OK;
    if (capacity < *out_size) return AGES_ERR_BUFFER_TOO_SMALL;
    out[sink.size] = '\0';
    return AGES_OK;
}

ages_result AGES_CALL stats(ages_plugin_ctx* ctx, ages_mat_stats* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_mat_stats s = {};
    s.layer_count = ctx->layers.size();
    s.blend_count = ctx->blends.size();
    s.material_count = ctx->materials.size();
    s.instance_count = ctx->instances.size();
    s.topology_count = ctx->topologies.size();
    return put_out(out, &s, sizeof(s), AGES_MAT_STATS_VERSION);
}

}  // namespace materials
}  // namespace ages
