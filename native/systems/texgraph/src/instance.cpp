// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances: a graph id plus parameter values, a seed and a size override.
#include "tg_internal.hpp"

ages::tg::Instance* ages_plugin_ctx::instance(ages_tg_instance h) const
{
    return instances.valid(h.id) ? instance_data[::ages::HandlePool::index(h.id)] : nullptr;
}

namespace ages {
namespace tg {
namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

bool valid_size_override(int32_t v)
{
    return v == 0 || (v >= AGES_TG_MIN_SIZE_LOG2 && v <= AGES_TG_MAX_SIZE_LOG2);
}

ages_tg_param_value default_value(const Graph& g, const ages_tg_param_def& p)
{
    ages_tg_param_value v;
    memset(static_cast<void*>(&v), 0, sizeof(v));
    v.name_id = p.name_id;
    v.type = p.type;
    memcpy(v.value, p.def_value, sizeof(v.value));
    if (p.type == AGES_TG_TYPE_IMAGE_REF && p.def_literal != AGES_TG_NONE)
        memcpy(&v.ref_id, g.data + g.literals[p.def_literal].data_offset, 8);
    return v;
}

}  // namespace

bool instance_rematch(const Host& host, Instance* inst, const Graph& g)
{
    const uint32_t count = g.header->param_count;
    Array<ages_tg_param_value> next(host);
    if (!next.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        next[i] = default_value(g, g.params[i]);
        for (const ages_tg_param_value& old : inst->values) {
            if (old.name_id == next[i].name_id && old.type == next[i].type) {
                next[i] = old;
                break;
            }
        }
    }
    inst->values.swap(next);
    return true;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_tg_instance_desc* desc, ages_tg_instance* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_TG_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!valid_size_override(desc->log2_width) || !valid_size_override(desc->log2_height)) return AGES_ERR_INVALID_ARG;
    const Graph* g = ctx->graph(desc->graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    if (ctx->instances.size() >= AGES_TG_MAX_INSTANCES) return AGES_ERR_STATE;

    Instance* inst = ctx->host.create<Instance>(ctx->host);
    if (!inst || !instance_rematch(ctx->host, inst, *g)) {
        ctx->host.destroy(inst);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    inst->graph_id = desc->graph_id;
    inst->user = desc->user;
    inst->seed = desc->seed;
    inst->log2_width = desc->log2_width;
    inst->log2_height = desc->log2_height;
    const uint64_t id = ctx->instances.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->instance_data.size() && !ctx->instance_data.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->instances.free(id);
        ctx->host.destroy(inst);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->instance_data[index] = inst;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_tg_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (ctx->plan.open && ctx->plan.instance == instance.id) return AGES_ERR_STATE;
    ctx->instance_data[HandlePool::index(instance.id)] = nullptr;
    ctx->instances.free(instance.id);
    ctx->host.destroy(inst);
    return AGES_OK;
}

ages_result AGES_CALL instance_set_params(ages_plugin_ctx* ctx, ages_tg_instance instance,
                                          const ages_tg_param_value* values, uint32_t count)
{
    if (!ctx || (count && !values)) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Graph* g = ctx->graph(inst->graph_id);
    if (!g || inst->values.size() != g->header->param_count) return AGES_ERR_STATE;
    ages_result first_error = AGES_OK;
    bool changed = false;
    for (uint32_t i = 0; i < count; ++i) {
        ages_tg_param_value v = values[i];
        uint32_t at = 0;
        while (at < inst->values.size() && inst->values[at].name_id != v.name_id) ++at;
        ages_result r = AGES_OK;
        if (at == inst->values.size()) {
            r = AGES_ERR_NOT_FOUND;
        } else if (v.type != inst->values[at].type) {
            r = AGES_TG_ERR_TYPE_MISMATCH;
        } else {
            const ages_tg_param_def& p = g->params[at];
            for (float& f : v.value) {
                if (!__builtin_isfinite(f)) r = AGES_ERR_INVALID_ARG;
                else if (p.min_value < p.max_value) f = clampf(f, p.min_value, p.max_value);
            }
            if (v.type != AGES_TG_TYPE_IMAGE_REF) v.ref_id = 0;
            if (r == AGES_OK && memcmp(&inst->values[at], &v, sizeof(v)) != 0) {
                inst->values[at] = v;
                changed = true;
            }
        }
        if (r != AGES_OK && first_error == AGES_OK) first_error = r;
    }
    if (changed) ++inst->revision;
    return first_error;
}

ages_result AGES_CALL instance_set_size(ages_plugin_ctx* ctx, ages_tg_instance instance, int32_t log2_width,
                                        int32_t log2_height)
{
    if (!ctx || !valid_size_override(log2_width) || !valid_size_override(log2_height)) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (inst->log2_width != log2_width || inst->log2_height != log2_height) ++inst->revision;
    inst->log2_width = log2_width;
    inst->log2_height = log2_height;
    return AGES_OK;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_tg_instance instance, ages_tg_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Graph* g = ctx->graph(inst->graph_id);
    out->size = sizeof(*out);
    out->version = AGES_TG_INSTANCE_INFO_VERSION;
    out->graph_id = inst->graph_id;
    out->user = inst->user;
    out->seed = inst->seed;
    out->param_count = inst->values.size();
    out->log2_width = inst->log2_width ? inst->log2_width : (g ? g->header->default_log2_width : 0);
    out->log2_height = inst->log2_height ? inst->log2_height : (g ? g->header->default_log2_height : 0);
    out->revision = inst->revision;
    return AGES_OK;
}

ages_result AGES_CALL instance_params(ages_plugin_ctx* ctx, ages_tg_instance instance, uint32_t first, uint32_t count,
                                      ages_tg_param_value* out, uint32_t* out_total)
{
    if (!ctx || !out_total) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    *out_total = inst->values.size();
    return copy_range(inst->values.data(), inst->values.size(), first, count, out);
}

}  // namespace tg
}  // namespace ages
