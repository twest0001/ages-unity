// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_motion: plugin descriptor, function table, assets and the state blob.
#include <string.h>

#include "src/context.hpp"
#include "src/settings.hpp"
#include "src/inertializer.hpp"
#include "src/mm_assets.hpp"
#include "src/mm_character.hpp"
#include "src/pose_warper.hpp"
#include "src/trajectory.hpp"
#include "src/warper.hpp"

// AGES_TEST_STATE_SCHEMA builds a test-only image (native/tests/loader/anim_swap_refusal.cpp)
// that writes and reads only that schema while its descriptor still claims to read 1:
// a format change that forgot its migration.
#ifdef AGES_TEST_STATE_SCHEMA
#define MOTION_STATE_SCHEMA AGES_TEST_STATE_SCHEMA
#else
#define MOTION_STATE_SCHEMA AGES_MOTION_STATE_SCHEMA
#endif

namespace ages {
namespace motion {
namespace {

constexpr uint32_t kInertializerChunkVersion = 1;
constexpr uint32_t kMmCharacterChunkVersion = 1;
constexpr uint32_t kWarperChunkVersion = 1;
constexpr uint32_t kPoseWarperChunkVersion = 1;

/* ---- assets ---------------------------------------------------------------- */
ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                     uint32_t flags)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return mm::register_asset(*ctx, id, blob, size, flags);
}
ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return mm::unregister_asset(*ctx, id);
}
ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    return ctx->registry.info(id, out);
}

/* ---- motion matching assets ------------------------------------------------ */
// The descs are versioned structs of ages_motion_defs.h.
ages_result AGES_CALL schema_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const void* desc,
                                  const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return mm::cook_schema(*ctx, skeleton, *static_cast<const ages_mm_schema_desc*>(desc), out);
}
ages_result AGES_CALL database_cook(ages_plugin_ctx* ctx, const void* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return mm::cook_database(*ctx, *static_cast<const ages_mm_database_desc*>(desc), out);
}
ages_result AGES_CALL database_info(ages_plugin_ctx* ctx, ages_asset_id database, ages_mm_database_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    return mm::describe_database(*ctx, database, out);
}
/* ---- helpers ----------------------------------------------------------------- */
ages_result AGES_CALL predict(ages_plugin_ctx* ctx, const ages_trajectory_predict_desc* desc,
                              ages_trajectory_sample* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return trajectory_predict(desc, out);
}

const ages_motion_api kApi = {
    sizeof(ages_motion_api),
    AGES_MOTION_API_MINOR,
    asset_register,
    asset_unregister,
    asset_info,
    schema_cook,
    database_cook,
    database_info,
    predict,
    inertializer_create,
    inertializer_destroy,
    inertialize_request,
    inertialize_range,
    mm_create,
    mm_destroy,
    mm_set_databases,
    mm_debug_candidates,
    mm_update_range,
    warper_create,
    warper_destroy,
    warp_range,
    pose_warper_create,
    pose_warper_destroy,
    pose_warp_range,
    settings_default,
};

/* ---- plugin ----------------------------------------------------------------- */
void clear_instances(ages_plugin_ctx& ctx)
{
    ctx.inertializers.clear(ctx, ctx.host);
    ctx.characters.clear(ctx, ctx.host);
    ctx.warpers.clear(ctx, ctx.host);
    ctx.pose_warpers.clear(ctx, ctx.host);
}

ages_result AGES_CALL init(const ages_host_api* api, ages_plugin_ctx** out)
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
    ctx->inertializers.init(host);
    ctx->characters.init(host);
    ctx->warpers.init(host);
    ctx->pose_warpers.init(host);
    if (!mm::register_kinds(*ctx) || !ctx->scratch.init(host)) {
        host.destroy(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    clear_instances(*ctx);
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_MOTION_SYSTEM_NAME, MOTION_STATE_SCHEMA);
    w.begin_chunk(AGES_MOTION_CHUNK_INERTIALIZERS, kInertializerChunkVersion, AGES_CHUNK_REQUIRED);
    inertializers_save(*ctx, w);
    w.end_chunk();
    w.begin_chunk(AGES_MOTION_CHUNK_MM_CHARACTERS, kMmCharacterChunkVersion, AGES_CHUNK_REQUIRED);
    mm_characters_save(*ctx, w);
    w.end_chunk();
    w.begin_chunk(AGES_MOTION_CHUNK_WARPERS, kWarperChunkVersion, AGES_CHUNK_REQUIRED);
    warpers_save(*ctx, w);
    w.end_chunk();
    w.begin_chunk(AGES_MOTION_CHUNK_POSE_WARPERS, kPoseWarperChunkVersion, AGES_CHUNK_REQUIRED);
    pose_warpers_save(*ctx, w);
    w.end_chunk();
    return w.finish(out);
}

ages_result load_chunks(ages_plugin_ctx& ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result result = r.open(blob, size, AGES_MOTION_SYSTEM_NAME);
    if (result < 0) return result;
    if (r.schema() != MOTION_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool inertializers_seen = false;
    bool characters_seen = false;
    bool warpers_seen = false;
    bool pose_warpers_seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_MOTION_CHUNK_INERTIALIZERS && chunk.version == kInertializerChunkVersion &&
            !inertializers_seen) {
            result = inertializers_load(ctx, r);
            if (result < 0) return result;
            inertializers_seen = true;
        } else if (chunk.tag == AGES_MOTION_CHUNK_MM_CHARACTERS && chunk.version == kMmCharacterChunkVersion &&
                   !characters_seen) {
            result = mm_characters_load(ctx, r);
            if (result < 0) return result;
            characters_seen = true;
        } else if (chunk.tag == AGES_MOTION_CHUNK_WARPERS && chunk.version == kWarperChunkVersion &&
                   !warpers_seen) {
            result = warpers_load(ctx, r);
            if (result < 0) return result;
            warpers_seen = true;
        } else if (chunk.tag == AGES_MOTION_CHUNK_POSE_WARPERS && chunk.version == kPoseWarperChunkVersion &&
                   !pose_warpers_seen) {
            result = pose_warpers_load(ctx, r);
            if (result < 0) return result;
            pose_warpers_seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return inertializers_seen && characters_seen && warpers_seen && pose_warpers_seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    clear_instances(*ctx);
    const ages_result result = load_chunks(*ctx, blob, size);
    if (result < 0) clear_instances(*ctx);
    return result;
}

ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "max_bones") == 0) {
        *out = AGES_ANIM_MAX_BONES;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    AGES_MOTION_SYSTEM_NAME,
    "motion " __DATE__ " " __TIME__,
    AGES_MOTION_API_MAJOR,
    AGES_MOTION_API_MINOR,
    MOTION_STATE_SCHEMA,
    AGES_MOTION_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init,
    shutdown,
    state_save,
    state_load,
    query,
    &kApi,
};

}  // namespace
}  // namespace motion
}  // namespace ages

AGES_PLUGIN_ENTRY(motion)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::motion::kDesc : nullptr;
}
