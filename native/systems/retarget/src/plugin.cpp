// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Library entry point: context lifetime, state, queries and the function table.
#include <string.h>

#include "src/context.hpp"
#include "src/settings.hpp"

// AGES_TEST_STATE_SCHEMA builds a test-only image (native/tests/loader/anim_swap_refusal.cpp)
// that writes and reads only that schema while its descriptor still claims to read 1:
// a format change that forgot its migration.
#ifdef AGES_TEST_STATE_SCHEMA
#define RETARGET_STATE_SCHEMA AGES_TEST_STATE_SCHEMA
#else
#define RETARGET_STATE_SCHEMA AGES_RETARGET_STATE_SCHEMA
#endif

namespace ages {
namespace retarget {
namespace {

void empty_instances(ages_plugin_ctx& ctx)
{
    destroy_all_ik(ctx);
    destroy_all_rt(ctx);
}

ages_result AGES_CALL plugin_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out || !api->space) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const Host host(api);
    const anim::Space space(*api->space);
    if (!space.valid()) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->space = space;
    ctx->registry.init(host);
    ctx->ik_pool.init(host);
    ctx->ik.init(host, AGES_MEM_STATE);
    ctx->rt_pool.init(host);
    ctx->rt.init(host, AGES_MEM_STATE);
    if (!ctx->scratch.init(host) || !register_asset_kinds(*ctx)) {
        host.destroy(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL plugin_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    empty_instances(*ctx);
    ctx->registry.clear();
    host.destroy(ctx);
}

ages_result AGES_CALL plugin_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, kSystemName, RETARGET_STATE_SCHEMA);
    if (!save_ik_chunk(*ctx, w) || !save_rt_chunk(*ctx, w)) return AGES_ERR_OUT_OF_MEMORY;
    return w.finish(out);
}

ages_result load_chunks(ages_plugin_ctx& ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    const ages_result opened = r.open(blob, size, kSystemName);
    if (opened < 0) return opened;
    if (r.schema() != RETARGET_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool ik_seen = false, rt_seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_RETARGET_CHUNK_IK_INSTANCES && chunk.version == 1 && !ik_seen) {
            const ages_result loaded = load_ik_chunk(ctx, r);
            if (loaded < 0) return loaded;
            ik_seen = true;
        } else if (chunk.tag == AGES_RETARGET_CHUNK_RT_INSTANCES && chunk.version == 1 && !rt_seen) {
            const ages_result loaded = load_rt_chunk(ctx, r);
            if (loaded < 0) return loaded;
            rt_seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return ik_seen && rt_seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// The host re-registers every asset before this call.
ages_result AGES_CALL plugin_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    empty_instances(*ctx);
    const ages_result result = load_chunks(*ctx, blob, size);
    if (result < 0) empty_instances(*ctx);
    return result;
}

ages_result AGES_CALL plugin_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "ik_instances") == 0) *out = ctx->ik_pool.size();
    else if (strcmp(key, "retarget_instances") == 0) *out = ctx->rt_pool.size();
    else if (strcmp(key, "assets") == 0) *out = ctx->registry.count();
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_retarget_api kApi = {
    sizeof(ages_retarget_api),
    AGES_RETARGET_API_MINOR,
    api_asset_register,
    api_asset_unregister,
    api_asset_info,
    api_rig_cook,
    api_retargeter_cook,
    api_rig_find,
    api_rig_name,
    api_rig_counts,
    api_rig_auto_create,
    api_chain_auto_map,
    api_pose_auto_align,
    api_bake_clip,
    api_ik_create,
    api_ik_destroy,
    api_ik_set_solver,
    api_ik_solve_range,
    api_retarget_create,
    api_retarget_destroy,
    api_retarget_set_param,
    api_retarget_run_range,
    settings_default,
};

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    AGES_RETARGET_SYSTEM_NAME,
    "retarget 1.0",
    AGES_RETARGET_API_MAJOR,
    AGES_RETARGET_API_MINOR,
    RETARGET_STATE_SCHEMA,
    AGES_RETARGET_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    plugin_init,
    plugin_shutdown,
    plugin_state_save,
    plugin_state_load,
    plugin_query,
    &kApi,
};

}  // namespace
}  // namespace retarget
}  // namespace ages

AGES_PLUGIN_ENTRY(retarget)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::retarget::kDesc : nullptr;
}
