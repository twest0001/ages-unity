// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ages_anim plugin: descriptor, assets, cooking, queries and pose maths.
#include <string.h>

#include "ages/animcore/pose.hpp"
#include "context.hpp"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID "anim 1.0"
#endif

// AGES_TEST_STATE_SCHEMA builds a test-only image (native/tests/loader/anim_swap_refusal.cpp)
// that writes and reads only that schema while its descriptor still claims to read 1:
// a format change that forgot its migration.
#ifdef AGES_TEST_STATE_SCHEMA
#define ANIM_DESC_SCHEMA AGES_TEST_STATE_SCHEMA
#else
#define ANIM_DESC_SCHEMA AGES_ANIM_STATE_SCHEMA
#endif

namespace {

using namespace ages::anim;

/* ---- assets --------------------------------------------------------------- */

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                     uint32_t flags)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = ctx->registry.add(id, blob, size, flags);
    if (r < 0) return r;
    SkeletonView skel;
    if (ctx->registry.skeleton(id, &skel) && !reserve_scratch(ctx, skel.bone_count)) {
        ctx->registry.remove(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->registry.find(id)) return AGES_ERR_NOT_FOUND;
    if (asset_uses(ctx, id)) return AGES_ERR_STATE;
    return ctx->registry.remove(id);
}

ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ctx->registry.info(id, out);
    if (r >= 0) out->ref_count = asset_uses(ctx, id);
    return r;
}

/* ---- cooking -------------------------------------------------------------- */

ages_result AGES_CALL skeleton_cook(ages_plugin_ctx* ctx, const ages_skeleton_desc* desc, const ages_writer* out)
{
    return ctx && desc ? skeleton_encode(ctx->host, *desc, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL clip_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_clip_desc* desc,
                                const ages_writer* out)
{
    if (!ctx || !desc) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    return clip_encode(ctx->host, skel, *desc, out);
}

ages_result AGES_CALL mask_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const float* weights,
                                uint32_t bone_count, const ages_writer* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    return mask_encode(ctx->host, skel, weights, bone_count, out);
}

/* ---- queries -------------------------------------------------------------- */

ages_result AGES_CALL skeleton_info(ages_plugin_ctx* ctx, ages_asset_id skeleton, ages_skeleton_info* out)
{
    if (!ctx || !out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_SKELETON_INFO_VERSION) return AGES_ERR_VERSION;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    out->bone_count = skel.bone_count;
    out->root_count = skel.root_count;
    out->content_hash = skel.content_hash;
    return AGES_OK;
}

ages_result AGES_CALL skeleton_get(ages_plugin_ctx* ctx, ages_asset_id skeleton, int32_t* parents,
                                   ages_transform* ref_local, uint32_t capacity)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if ((parents || ref_local) && capacity < skel.bone_count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (parents) memcpy(parents, skel.parents, size_t(skel.bone_count) * sizeof *parents);
    if (ref_local) memcpy(ref_local, skel.ref_local, size_t(skel.bone_count) * sizeof *ref_local);
    return AGES_OK;
}

ages_result AGES_CALL skeleton_find_bone(ages_plugin_ctx* ctx, ages_asset_id skeleton, uint32_t name_id,
                                         int32_t* out_index)
{
    if (!ctx || !out_index) return AGES_ERR_INVALID_ARG;
    *out_index = AGES_ANIM_NO_BONE;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    *out_index = skel.find(name_id);
    return *out_index < 0 ? AGES_ERR_NOT_FOUND : AGES_OK;
}

ages_result AGES_CALL skeleton_bone_name(ages_plugin_ctx* ctx, ages_asset_id skeleton, uint32_t bone, char* buf,
                                         uint32_t capacity)
{
    if (!ctx || (capacity && !buf)) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if (bone >= skel.bone_count) return AGES_ERR_INVALID_ARG;
    const char* name = skel.name(bone);
    const size_t length = strlen(name);
    if (capacity <= length) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(buf, name, length + 1);
    return AGES_OK;
}

ages_result AGES_CALL clip_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_clip_info* out)
{
    if (!ctx || !out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_CLIP_INFO_VERSION) return AGES_ERR_VERSION;
    ClipView c;
    if (!ctx->registry.clip(id, &c)) return AGES_ERR_NOT_FOUND;
    out->skeleton_hash = c.skeleton_hash;
    out->duration = c.duration;
    out->sample_rate = c.sample_rate;
    out->frame_count = c.frame_count;
    out->track_count = c.track_count;
    out->curve_count = c.curve_count;
    out->event_count = c.event_count;
    out->flags = c.flags;
    out->root_motion_mode = c.root_motion_mode;
    out->root_motion_total = c.root_at(c.duration).to_ages();
    out->compressed_bytes = c.compressed_bytes;
    out->measured_max_error = c.measured_max_error;
    out->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL clip_events(ages_plugin_ctx* ctx, ages_asset_id id, ages_clip_event* out, uint32_t capacity,
                                  uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    ClipView c;
    if (!ctx->registry.clip(id, &c)) return AGES_ERR_NOT_FOUND;
    *out_count = c.event_count;
    const uint32_t n = capacity < c.event_count ? capacity : c.event_count;
    if (n) memcpy(out, c.events, size_t(n) * sizeof *out);
    return capacity < c.event_count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL clip_root_motion(ages_plugin_ctx* ctx, ages_asset_id id, float t0, float t1, ages_transform* out)
{
    if (!ctx || !out || !finitef(t0) || !finitef(t1)) return AGES_ERR_INVALID_ARG;
    ClipView c;
    if (!ctx->registry.clip(id, &c)) return AGES_ERR_NOT_FOUND;
    t0 = c.clamp_time(t0, false);
    t1 = c.clamp_time(t1, false);
    *out = c.root_motion(t0, t1, c.looping() && t1 < t0 ? 1 : 0).to_ages();
    return AGES_OK;
}

/* ---- stateless pose maths ------------------------------------------------- */

void sample_job(ages_plugin_ctx* ctx, const ages_anim_sample_job& job)
{
    ClipView c;
    if (!ctx->registry.clip(job.clip, &c) || !job.out_pose) return;
    SkeletonView skel;
    if (job.flags & AGES_ANIM_SAMPLE_OUT_MODEL) {
        const Asset* a = ctx->registry.find_by_hash(AGES_ASSET_SKELETON, c.skeleton_hash);
        if (!a || !ctx->registry.skeleton(a->id, &skel) || skel.bone_count != c.track_count) return;
    }
    const float t = c.clamp_time(job.time, (job.flags & AGES_ANIM_SAMPLE_WRAP) != 0);
    c.sample(t, false, job.out_pose, job.out_curves);
    const bool in_place = (job.flags & AGES_ANIM_SAMPLE_NO_ROOT_MOTION) != 0;
    if (c.root_track) {
        const uint32_t bone = uint32_t(c.root_motion_bone);
        const Transform delta = c.root_at(t);
        Transform root = Transform::from(job.out_pose[bone]);
        if (c.root_motion_mode == AGES_ROOT_MOTION_EXTRACT && !in_place) {
            job.out_pose[bone] = (delta * root).to_ages();
        } else if (c.root_motion_mode == AGES_ROOT_MOTION_KEEP && in_place) {
            root = delta.inverse() * root;
            root.t = ctx->space.up() * ctx->space.vertical(root.t);
            job.out_pose[bone] = root.to_ages();
        }
    }
    if (job.flags & AGES_ANIM_SAMPLE_OUT_MODEL)
        local_to_model(skel.parents, skel.bone_count, job.out_pose, job.out_pose);
}

void AGES_CALL sample_range(ages_plugin_ctx* ctx, const ages_anim_sample_job* jobs, uint32_t begin, uint32_t end,
                            uint32_t)
{
    if (!ctx || !jobs) return;
    for (uint32_t i = begin; i < end; ++i) sample_job(ctx, jobs[i]);
}

ages_result AGES_CALL to_model(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_transform* local,
                               ages_transform* model)
{
    if (!ctx || !local || !model) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    local_to_model(skel.parents, skel.bone_count, local, model);
    return AGES_OK;
}

ages_result AGES_CALL to_local(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_transform* model,
                               ages_transform* local)
{
    if (!ctx || !local || !model) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    model_to_local(skel.parents, skel.bone_count, model, local);
    return AGES_OK;
}

// The mask weights for a skeleton: null for no mask. False on a bad mask id.
bool mask_weights(const ages_plugin_ctx* ctx, ages_asset_id mask, const SkeletonView& skel, const float** out)
{
    *out = nullptr;
    if (!mask) return true;
    MaskView view;
    if (!ctx->registry.mask(mask, &view) || view.skeleton_hash != skel.content_hash) return false;
    *out = view.weights;
    return true;
}

ages_result AGES_CALL blend(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_transform* a,
                            const ages_transform* b, float weight, ages_asset_id mask, ages_transform* out)
{
    if (!ctx || !a || !b || !out || !finitef(weight)) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    const float* weights;
    if (!ctx->registry.skeleton(skeleton, &skel) || !mask_weights(ctx, mask, skel, &weights)) return AGES_ERR_NOT_FOUND;
    blend_poses(a, b, weight, weights, skel.bone_count, out);
    return AGES_OK;
}

ages_result AGES_CALL additive(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_transform* base,
                               const ages_transform* add, float weight, ages_asset_id mask, ages_transform* out)
{
    if (!ctx || !base || !add || !out || !finitef(weight)) return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    const float* weights;
    if (!ctx->registry.skeleton(skeleton, &skel) || !mask_weights(ctx, mask, skel, &weights)) return AGES_ERR_NOT_FOUND;
    apply_additive(base, add, weight, weights, skel.bone_count, out);
    return AGES_OK;
}

/* ---- plugin --------------------------------------------------------------- */

const ages_anim_api kApi = {
    sizeof(ages_anim_api), AGES_ANIM_API_MINOR,
    asset_register, asset_unregister, asset_info,
    skeleton_cook, clip_cook, mask_cook,
    skeleton_info, skeleton_get, skeleton_find_bone, skeleton_bone_name, clip_info, clip_events, clip_root_motion,
    sample_range, to_model, to_local, blend, additive,
    player_create, player_destroy, player_set_layer, apply_commands, player_get_slots, evaluate_range,
};

ages_result AGES_CALL anim_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out || !api->space) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const ages::Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->space = Space(*api->space);
    if (!ctx->space.valid()) host.logf(AGES_LOG_WARN, "anim", "invalid host space; assuming Z up, metres");
    ctx->registry.init(host);
    ctx->pool.init(host);
    ctx->players.init(host);
    if (!ctx->scratch.init(host)) {
        host.destroy(ctx);
        return AGES_ERR_UNSUPPORTED;
    }
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL anim_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const ages::Host host = ctx->host;
    destroy_players(ctx);
    host.destroy(ctx);
}

ages_result AGES_CALL anim_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "max_layers") == 0) *out = AGES_ANIM_MAX_LAYERS;
    else if (strcmp(key, "max_layer_slots") == 0) *out = AGES_ANIM_MAX_LAYER_SLOTS;
    else if (strcmp(key, "max_bones") == 0) *out = AGES_ANIM_MAX_BONES;
    else if (strcmp(key, "players") == 0) *out = ctx->pool.size();
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_ANIM_SYSTEM_NAME, AGES_BUILD_ID,
    AGES_ANIM_API_MAJOR, AGES_ANIM_API_MINOR,
    ANIM_DESC_SCHEMA, AGES_ANIM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    anim_init, anim_shutdown, state_save, state_load, anim_query,
    &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(anim) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
