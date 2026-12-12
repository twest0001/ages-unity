// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Retargeter cooking, retarget instances and their RRTI state chunk.
#include "src/context.hpp"
#include "src/settings.hpp"

namespace ages {
namespace retarget {

namespace {

bool rig_by_id(void* user, ages_asset_id id, RigRef* out)
{
    const ages_plugin_ctx* ctx = static_cast<const ages_plugin_ctx*>(user);
    const RigRuntime* rig = find_rig(*ctx, id);
    if (!rig) return false;
    *out = {id, &rig->asset};
    return true;
}

bool rig_by_hash(void* user, uint64_t content_hash, RigRef* out)
{
    const ages_plugin_ctx* ctx = static_cast<const ages_plugin_ctx*>(user);
    const anim::Asset* asset = ctx->registry.find_by_hash(AGES_ASSET_RIG, content_hash);
    return asset && rig_by_id(user, asset->id, out);
}

RtInstance* instance_of(const ages_plugin_ctx& ctx, uint64_t id)
{
    return ctx.rt_pool.valid(id) ? ctx.rt[HandlePool::index(id)] : nullptr;
}

void destroy_instance(ages_plugin_ctx& ctx, RtInstance* instance)
{
    if (!instance) return;
    ctx.registry.release(instance->retargeter_id);
    ctx.host.destroy(instance);
}

// MAIN. Builds an instance of a registered retargeter and takes a reference on it.
ages_result make_instance(ages_plugin_ctx& ctx, ages_asset_id retargeter_id, uint32_t lod, uint64_t user_data,
                          RtInstance** out)
{
    const RetargeterRuntime* retargeter = find_retargeter(ctx, retargeter_id);
    if (!retargeter) return AGES_ERR_NOT_FOUND;
    RtInstance* instance = ctx.host.create<RtInstance>();
    if (!instance) return AGES_ERR_OUT_OF_MEMORY;
    instance->retargeter_id = retargeter_id;
    instance->retargeter = retargeter;
    instance->lod = lod;
    instance->user_data = user_data;
    if (!instance->processor.init(ctx.host, ctx.space, retargeter->asset.def)) {
        ctx.host.destroy(instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx.registry.add_ref(retargeter_id);
    *out = instance;
    return AGES_OK;
}

bool frame_usable(const ages_retarget_frame& f)
{
    return f.size >= sizeof(ages_retarget_frame) && f.version == AGES_RETARGET_FRAME_VERSION && f.instances &&
           f.source_poses && f.source_offsets && f.target_poses && f.target_offsets;
}

void run_item(const ages_plugin_ctx& ctx, const ages_retarget_frame& f, uint32_t item)
{
    if (f.target_curve_counts) f.target_curve_counts[item] = 0;
    RtInstance* instance = instance_of(ctx, f.instances[item].id);
    if (!instance) return;
    rt::FrameIn in = {};
    in.dt = f.dt;
    in.lod = instance->lod;
    in.reset = (f.flags & AGES_RETARGET_FRAME_RESET) != 0;
    in.out_local = (f.flags & AGES_RETARGET_FRAME_OUT_LOCAL) != 0;
    in.source_pose = f.source_poses + f.source_offsets[item];
    in.target_pose = f.target_poses + f.target_offsets[item];
    if (f.source_curves && f.source_curve_offsets && f.source_curve_counts) {
        in.source_curves = f.source_curves + f.source_curve_offsets[item];
        in.source_curve_count = f.source_curve_counts[item];
    }
    if (f.target_base_poses && f.target_base_offsets) in.base_pose = f.target_base_poses + f.target_base_offsets[item];
    if (f.target_curves && f.target_curve_offsets && f.target_curve_counts) {
        in.target_curves = f.target_curves + f.target_curve_offsets[item];
        in.target_curve_capacity = f.max_target_curves;
    }
    const uint32_t curves = instance->processor.run(in);
    if (f.target_curve_counts) f.target_curve_counts[item] = curves;
}

}  // namespace

RigSource rig_source(const ages_plugin_ctx& ctx)
{
    return {const_cast<ages_plugin_ctx*>(&ctx), rig_by_id, rig_by_hash};
}

void destroy_all_rt(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.rt_pool.size(); ++i) destroy_instance(ctx, ctx.rt[ctx.rt_pool.index_at(i)]);
    ctx.rt_pool.clear();
    ctx.rt.clear();
}

bool save_rt_chunk(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    if (!w.begin_chunk(AGES_RETARGET_CHUNK_RT_INSTANCES, 1, AGES_CHUNK_REQUIRED) || !ctx.rt_pool.save(w))
        return false;
    for (uint32_t i = 0; i < ctx.rt_pool.size(); ++i) {
        const RtInstance& instance = *ctx.rt[ctx.rt_pool.index_at(i)];
        w.put(ctx.rt_pool.id_at(i));
        w.put(instance.retargeter_id);
        w.put(instance.user_data);
        w.put(instance.lod);
        if (!instance.processor.save_state(w)) return false;
    }
    return w.end_chunk();
}

ages_result load_rt_chunk(ages_plugin_ctx& ctx, BlobReader& r)
{
    const ages_result pool_result = ctx.rt_pool.load(r);
    if (pool_result < 0) return pool_result;
    if (!ctx.rt.resize(ctx.rt_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx.rt.size(); ++i) ctx.rt[i] = nullptr;
    for (uint32_t i = 0; i < ctx.rt_pool.size(); ++i) {
        uint64_t id = 0, retargeter_id = 0, user_data = 0;
        uint32_t lod = 0;
        if (r.get(&id) < 0 || r.get(&retargeter_id) < 0 || r.get(&user_data) < 0 || r.get(&lod) < 0 ||
            id != ctx.rt_pool.id_at(i))
            return AGES_ERR_CORRUPT_DATA;
        RtInstance* instance = nullptr;
        const ages_result made = make_instance(ctx, retargeter_id, lod, user_data, &instance);
        if (made < 0) return made;
        ctx.rt[ctx.rt_pool.index_at(i)] = instance;
        const ages_result loaded = instance->processor.load_state(r);
        if (loaded < 0) return loaded;
    }
    return AGES_OK;
}

extern "C" {

ages_result AGES_CALL api_retargeter_cook(ages_plugin_ctx* ctx, const ages_retargeter_desc* desc,
                                          const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_RETARGETER_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->op_count > AGES_RETARGET_MAX_OPS || (desc->op_count && !desc->ops)) return AGES_ERR_INVALID_ARG;
    // Null op settings cook with the kind's defaults.
    ages_retargeter_desc resolved = *desc;
    ages_retarget_op_desc ops[AGES_RETARGET_MAX_OPS];
    DefaultSettings defaults[AGES_RETARGET_MAX_OPS];
    for (uint32_t i = 0; i < desc->op_count; ++i) {
        ops[i] = desc->ops[i];
        ops[i].settings = settings_or_default(ctx->space, true, ops[i].kind, ops[i].settings, &defaults[i]);
    }
    resolved.ops = desc->op_count ? ops : nullptr;
    return retargeter_cook_blob(ctx->host, rig_source(*ctx), resolved, out);
}

ages_result AGES_CALL api_retarget_create(ages_plugin_ctx* ctx, const ages_retarget_instance_desc* desc,
                                          ages_retarget_instance* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!ctx || !desc || desc->size < sizeof(*desc) || desc->flags != 0) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_RETARGET_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    RtInstance* instance = nullptr;
    const ages_result result = make_instance(*ctx, desc->retargeter, desc->lod, desc->user_data, &instance);
    if (result < 0) return result;
    const uint64_t id = ctx->rt_pool.alloc();
    if (!id || (ctx->rt.size() < ctx->rt_pool.slot_count() && !ctx->rt.resize(ctx->rt_pool.slot_count()))) {
        if (id) ctx->rt_pool.free(id);
        destroy_instance(*ctx, instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->rt[HandlePool::index(id)] = instance;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_retarget_destroy(ages_plugin_ctx* ctx, ages_retarget_instance inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    RtInstance* instance = instance_of(*ctx, inst.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    ctx->rt[HandlePool::index(inst.id)] = nullptr;
    ctx->rt_pool.free(inst.id);
    destroy_instance(*ctx, instance);
    return AGES_OK;
}

ages_result AGES_CALL api_retarget_set_param(ages_plugin_ctx* ctx, ages_retarget_instance inst, uint32_t op_index,
                                             int32_t param, float value)
{
    if (!ctx || !anim::finitef(value)) return AGES_ERR_INVALID_ARG;
    RtInstance* instance = instance_of(*ctx, inst.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    switch (param) {
    case AGES_RETARGET_PARAM_OP_ENABLED: return instance->processor.set_op_enabled(op_index, value != 0.0f);
    case AGES_RETARGET_PARAM_OP_ALPHA: return instance->processor.set_op_alpha(op_index, value);
    case AGES_RETARGET_PARAM_LOD:
        if (value < 0.0f || value > 1.0e6f) return AGES_ERR_INVALID_ARG;
        instance->lod = uint32_t(value);
        return AGES_OK;
    case AGES_RETARGET_PARAM_SOURCE_SCALE: return instance->processor.set_source_scale(value);
    default: return AGES_ERR_INVALID_ARG;
    }
}

void AGES_CALL api_retarget_run_range(ages_plugin_ctx* ctx, const ages_retarget_frame* frame, uint32_t begin,
                                      uint32_t end, uint32_t /*worker_index*/)
{
    if (!ctx || !frame || !frame_usable(*frame)) return;
    for (uint32_t i = begin; i < end && i < frame->instance_count; ++i) run_item(*ctx, *frame, i);
}

}  // extern "C"

}  // namespace retarget
}  // namespace ages
