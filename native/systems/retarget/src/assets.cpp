// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Asset registration, rig cooking and rig queries.
#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "src/context.hpp"
#include "src/settings.hpp"

namespace ages {
namespace retarget {

namespace {

ages_result validate_rig(void*, const anim::Registry& registry, const void* blob, uint64_t size)
{
    return rig_parse(registry, blob, size, nullptr);
}

void detach_rig(void* user, void* attachment)
{
    ages_plugin_ctx* ctx = static_cast<ages_plugin_ctx*>(user);
    RigRuntime* rig = static_cast<RigRuntime*>(attachment);
    ctx->registry.release(rig->asset.skeleton_id);
    ctx->host.destroy(rig);
}

ages_result attach_rig(ages_plugin_ctx& ctx, ages_asset_id id)
{
    const anim::Asset* asset = ctx.registry.find(id);
    RigRuntime* rig = ctx.host.create<RigRuntime>();
    if (!rig) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result result = rig_parse(ctx.registry, asset->blob, asset->size, &rig->asset);
    if (result < 0 || !ctx.registry.attach(id, rig, detach_rig, &ctx)) {
        ctx.host.destroy(rig);
        return result < 0 ? result : AGES_ERR_INTERNAL;
    }
    ctx.registry.add_ref(rig->asset.skeleton_id);
    return AGES_OK;
}

ages_result validate_retargeter(void* user, const anim::Registry&, const void* blob, uint64_t size)
{
    return retargeter_parse(rig_source(*static_cast<ages_plugin_ctx*>(user)), blob, size, nullptr);
}

// Adds or drops the references a parsed retargeter holds.
void hold_rigs(ages_plugin_ctx& ctx, const RetargeterAsset& asset, bool hold)
{
    const auto apply = [&](ages_asset_id id) {
        if (!id) return;
        if (hold) ctx.registry.add_ref(id);
        else ctx.registry.release(id);
    };
    apply(asset.rig_id[AGES_RT_SOURCE]);
    apply(asset.rig_id[AGES_RT_TARGET]);
    for (uint32_t i = 0; i < asset.def.op_count; ++i) apply(asset.ik_rig_id[i]);
}

void detach_retargeter(void* user, void* attachment)
{
    ages_plugin_ctx* ctx = static_cast<ages_plugin_ctx*>(user);
    RetargeterRuntime* retargeter = static_cast<RetargeterRuntime*>(attachment);
    hold_rigs(*ctx, retargeter->asset, false);
    ctx->host.destroy(retargeter);
}

ages_result attach_retargeter(ages_plugin_ctx& ctx, ages_asset_id id)
{
    const anim::Asset* asset = ctx.registry.find(id);
    RetargeterRuntime* retargeter = ctx.host.create<RetargeterRuntime>();
    if (!retargeter) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result result = retargeter_parse(rig_source(ctx), asset->blob, asset->size, &retargeter->asset);
    if (result < 0 || !ctx.registry.attach(id, retargeter, detach_retargeter, &ctx)) {
        ctx.host.destroy(retargeter);
        return result < 0 ? result : AGES_ERR_INTERNAL;
    }
    hold_rigs(ctx, retargeter->asset, true);
    return AGES_OK;
}

}  // namespace

bool register_asset_kinds(ages_plugin_ctx& ctx)
{
    return ctx.registry.add_kind(AGES_ASSET_RIG, AGES_RETARGET_RIG_BLOB_VERSION, validate_rig, &ctx) &&
           ctx.registry.add_kind(AGES_ASSET_RETARGETER, AGES_RETARGET_RETARGETER_BLOB_VERSION, validate_retargeter,
                                 &ctx);
}

const RetargeterRuntime* find_retargeter(const ages_plugin_ctx& ctx, ages_asset_id id)
{
    const anim::Asset* asset = ctx.registry.find(id);
    if (!asset || asset->magic != AGES_ASSET_RETARGETER) return nullptr;
    return static_cast<const RetargeterRuntime*>(asset->attachment);
}

const RigRuntime* find_rig(const ages_plugin_ctx& ctx, ages_asset_id id)
{
    const anim::Asset* asset = ctx.registry.find(id);
    if (!asset || asset->magic != AGES_ASSET_RIG) return nullptr;
    return static_cast<const RigRuntime*>(asset->attachment);
}

extern "C" {

ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob,
                                         uint64_t blob_size, uint32_t flags)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result result = ctx->registry.add(id, blob, blob_size, flags);
    if (result < 0) return result;
    const uint32_t magic = ctx->registry.find(id)->magic;
    if (magic == AGES_ASSET_RIG) result = attach_rig(*ctx, id);
    else if (magic == AGES_ASSET_RETARGETER) result = attach_retargeter(*ctx, id);
    if (result < 0) ctx->registry.remove(id);
    return result;
}

ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->registry.remove(id);
}

ages_result AGES_CALL api_asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->registry.info(id, out);
}

ages_result AGES_CALL api_rig_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_rig_desc* desc,
                                   const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_RIG_DESC_VERSION) return AGES_ERR_VERSION;
    anim::SkeletonView view;
    if (!ctx->registry.skeleton(skeleton, &view)) return AGES_ERR_NOT_FOUND;
    if (desc->solver_count > AGES_RETARGET_MAX_SOLVERS || (desc->solver_count && !desc->solvers))
        return AGES_ERR_INVALID_ARG;
    // Null solver settings cook with the kind's defaults.
    ages_rig_desc resolved = *desc;
    ages_rig_solver_desc solvers[AGES_RETARGET_MAX_SOLVERS];
    DefaultSettings defaults[AGES_RETARGET_MAX_SOLVERS];
    for (uint32_t i = 0; i < desc->solver_count; ++i) {
        solvers[i] = desc->solvers[i];
        solvers[i].settings = settings_or_default(ctx->space, false, solvers[i].kind, solvers[i].settings, &defaults[i]);
    }
    resolved.solvers = desc->solver_count ? solvers : nullptr;
    return rig_cook_blob(ctx->host, view, resolved, out);
}

ages_result AGES_CALL api_rig_find(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind, uint32_t name_id,
                                   int32_t* out_index)
{
    if (!ctx || !out_index || kind < 0 || kind > 1) return AGES_ERR_INVALID_ARG;
    const RigRuntime* r = find_rig(*ctx, rig);
    if (!r) return AGES_ERR_NOT_FOUND;
    const int32_t index = kind == 0 ? r->asset.find_goal(name_id) : r->asset.find_chain(name_id);
    if (index < 0) return AGES_ERR_NOT_FOUND;
    *out_index = index;
    return AGES_OK;
}

ages_result AGES_CALL api_rig_name(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind, uint32_t index,
                                   char* buf, uint32_t capacity)
{
    if (!ctx || !buf || kind < 0 || kind > 1) return AGES_ERR_INVALID_ARG;
    const RigRuntime* r = find_rig(*ctx, rig);
    if (!r || index >= (kind == 0 ? r->asset.def.goal_count : r->asset.def.chain_count)) return AGES_ERR_NOT_FOUND;
    const char* name = kind == 0 ? r->asset.goal_names[index] : r->asset.chain_names[index];
    const size_t length = strlen(name) + 1;
    if (length > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(buf, name, length);
    return AGES_OK;
}

ages_result AGES_CALL api_rig_counts(ages_plugin_ctx* ctx, ages_asset_id rig, uint32_t* goals, uint32_t* chains,
                                     uint32_t* solvers)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const RigRuntime* r = find_rig(*ctx, rig);
    if (!r) return AGES_ERR_NOT_FOUND;
    if (goals) *goals = r->asset.def.goal_count;
    if (chains) *chains = r->asset.def.chain_count;
    if (solvers) *solvers = r->asset.def.solver_count;
    return AGES_OK;
}

}  // extern "C"

}  // namespace retarget
}  // namespace ages
