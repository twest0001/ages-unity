/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_anim.h - ages_anim: the thin animation core.
 *
 * Lead-owned contract (docs/systems/animation/DESIGN.md section 5.1). Append-only
 * within API major 1. Our own code (not derived from Unreal Engine source).
 *
 * What it does: cooks skeletons, clips (ACL-compressed) and bone masks into
 * blobs; samples clips; converts and blends poses; and runs "players", small
 * per-character layered clip players with crossfades, sync groups, root motion
 * and events. It has no graph and no state machine: game code (or the host's
 * own animation system) decides what plays. ages_retarget and ages_motion build
 * on the same blobs.
 *
 * Function markings (docs/ARCHITECTURE.md section 4):
 *   MAIN  - one thread at a time per context (the host's main/game thread).
 *   READ  - any thread, concurrently with other READ and RANGE calls, never
 *           concurrently with MAIN calls that change the same objects.
 *   RANGE - job-safe batch over [begin, end); may run on many workers at once
 *           with disjoint ranges; never calls back into the host except
 *           mem_alloc(AGES_MEM_TEMP)/mem_free and the optional profile hooks.
 *   ANY   - pure function of its arguments and immutable assets; any thread.
 * All pointers are borrowed for the duration of the call unless stated.
 */
#ifndef AGES_ANIM_H
#define AGES_ANIM_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_ANIM_SYSTEM_NAME  "anim"
#define AGES_ANIM_API_MAJOR    1u
#define AGES_ANIM_API_MINOR    1u /* 1: ages_clip_desc.curve_name_ids */
#define AGES_ANIM_STATE_SCHEMA 1u

/* Clip blob payload versions written by this API version. */
#define AGES_ANIM_SKELETON_BLOB_VERSION 1u
#define AGES_ANIM_CLIP_BLOB_VERSION     1u
#define AGES_ANIM_MASK_BLOB_VERSION     1u

/* State chunks (ages_plugin.h state blob). */
#define AGES_ANIM_CHUNK_PLAYERS AGES_FOURCC('A','P','L','R') /* REQUIRED */

AGES_DEFINE_HANDLE(ages_anim_player);

/* ---- players ------------------------------------------------------------------ */
#define AGES_ANIM_MAX_LAYERS      8u
#define AGES_ANIM_MAX_LAYER_SLOTS 4u  /* clips fading/blending at once per layer */

#define AGES_ANIM_LAYER_OVERRIDE 0    /* lerp/slerp over the layers below by weight (x mask) */
#define AGES_ANIM_LAYER_ADDITIVE 1    /* add an additive clip's delta, scaled by weight (x mask) */

typedef struct ages_anim_player_desc {
    uint32_t size; uint32_t version;      /* AGES_ANIM_PLAYER_DESC_VERSION */
    ages_asset_id skeleton;               /* a registered AGES_ASSET_SKELETON */
    uint32_t layer_count;                 /* 1..AGES_ANIM_MAX_LAYERS */
    uint32_t flags;                       /* reserved, 0 */
    uint64_t user_data;                   /* echoed in this player's events */
    const uint32_t* curve_name_ids;       /* [curve_count] output curve layout (copied);
                                           * clip curves are matched by name id */
    uint32_t curve_count;                 /* 0..AGES_ANIM_MAX_CURVES */
    uint32_t _pad0;
} ages_anim_player_desc;
#define AGES_ANIM_PLAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_anim_player_desc, 48);

typedef struct ages_anim_layer_desc {
    uint32_t size; uint32_t version;      /* AGES_ANIM_LAYER_DESC_VERSION */
    int32_t  mode;                        /* AGES_ANIM_LAYER_* */
    float    weight;                      /* 0..1 */
    ages_asset_id mask;                   /* AGES_ASSET_MASK, 0 = whole body */
} ages_anim_layer_desc;
#define AGES_ANIM_LAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_anim_layer_desc, 24);

/* Play a clip on a layer. With AGES_ANIM_PLAY_ADD_SLOT the clip joins the
 * layer's blend (e.g. a 1D/2D blend: the host updates slot weights each frame
 * with AGES_ANIM_PARAM_SLOT_WEIGHT); otherwise it crossfades out everything on
 * the layer over blend_time. When all slots are used, the lowest-weight
 * fading-out slot is dropped. */
#define AGES_ANIM_PLAY_LOOP          1u  /* override the clip's own looping flag: loop */
#define AGES_ANIM_PLAY_ONCE          2u  /* override: play once and hold the last frame */
#define AGES_ANIM_PLAY_ADD_SLOT      4u
#define AGES_ANIM_PLAY_NORMALIZED    8u  /* start_time is 0..1 of the clip duration */
#define AGES_ANIM_PLAY_NO_ROOT_MOTION 16u

#define AGES_ANIM_BLEND_LINEAR  0  /* linear crossfade */
#define AGES_ANIM_BLEND_SMOOTH  1  /* smoothstep crossfade */
#define AGES_ANIM_BLEND_CUT     2  /* instant; use with ages_motion inertialization */

typedef struct ages_anim_play_cmd {
    ages_anim_player player;
    ages_asset_id clip;
    uint32_t layer;
    uint32_t flags;                       /* AGES_ANIM_PLAY_* */
    float    start_time;                  /* seconds (or normalized) */
    float    rate;                        /* playback rate, may be negative */
    float    weight;                      /* slot weight, 0..1 */
    float    blend_time;                  /* seconds */
    int32_t  blend_kind;                  /* AGES_ANIM_BLEND_* */
    uint32_t sync_group;                  /* ages_name_id of the group, 0 = none. Clips in a
                                           * group follow its leader (highest weight) by
                                           * sync markers, or by normalized time if either
                                           * clip has none. */
} ages_anim_play_cmd;
AGES_ASSERT_SIZE(ages_anim_play_cmd, 48);

#define AGES_ANIM_PARAM_RATE         1  /* value = rate of every slot on the layer */
#define AGES_ANIM_PARAM_TIME         2  /* value = seconds; jumps (no events in between) */
#define AGES_ANIM_PARAM_SLOT_WEIGHT  3  /* slot index in `slot`, value = weight, blended over blend_time */
#define AGES_ANIM_PARAM_LAYER_WEIGHT 4  /* value = layer weight, blended over blend_time */
#define AGES_ANIM_PARAM_STOP         5  /* fade the layer out over blend_time */

typedef struct ages_anim_param_cmd {
    ages_anim_player player;
    int32_t  param;                       /* AGES_ANIM_PARAM_* */
    uint32_t layer;
    uint32_t slot;
    float    value;
    float    blend_time;
    uint32_t _pad0;
} ages_anim_param_cmd;
AGES_ASSERT_SIZE(ages_anim_param_cmd, 32);

/* Debug / binding readback of one layer slot. */
typedef struct ages_anim_slot_state {
    ages_asset_id clip;                   /* 0 = empty slot */
    float time; float rate;
    float weight; float target_weight;
    uint32_t flags; uint32_t sync_group;
} ages_anim_slot_state;
AGES_ASSERT_SIZE(ages_anim_slot_state, 32);

/* ---- per-frame batch evaluation (events: ages_anim_event, ages_anim_types.h) -- */
#define AGES_ANIM_FRAME_OUT_MODEL 1u      /* write MODEL-space poses (default LOCAL) */
#define AGES_ANIM_FRAME_NO_EVENTS 2u
#define AGES_ANIM_FRAME_NO_ADVANCE 4u     /* evaluate without advancing time (dt ignored) */

/* One frame of work for evaluate_range. Item i = players[i]. Every output array
 * is caller-owned and written only at item i's offsets, so disjoint ranges never
 * touch the same bytes. Root motion is the delta over this frame, expressed in
 * the root bone's space at the start of the frame. If more than
 * max_events_per_player events fire, the rest are dropped and
 * event_counts[i] = max + 1 tells the caller it overflowed. */
typedef struct ages_anim_frame {
    uint32_t size; uint32_t version;      /* AGES_ANIM_FRAME_VERSION */
    float    dt;                          /* seconds */
    uint32_t flags;                       /* AGES_ANIM_FRAME_* */
    const ages_anim_player* players;      /* [player_count] */
    uint64_t player_count;
    ages_transform* poses;                /* output poses, concatenated */
    const uint32_t* pose_offsets;         /* [player_count] first element of each pose */
    ages_transform* root_motion;          /* [player_count] or null */
    float*          curves;               /* output curves or null */
    const uint32_t* curve_offsets;        /* [player_count] or null */
    ages_anim_event* events;              /* [player_count * max_events_per_player] or null */
    uint32_t*       event_counts;         /* [player_count] or null */
    uint32_t max_events_per_player;
    uint32_t _pad0;
} ages_anim_frame;
#define AGES_ANIM_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_anim_frame, 96);

/* ---- stateless sampling ------------------------------------------------------- */
#define AGES_ANIM_SAMPLE_WRAP        1u   /* wrap time into [0, duration) (else clamp) */
#define AGES_ANIM_SAMPLE_OUT_MODEL   2u   /* write MODEL space */
#define AGES_ANIM_SAMPLE_NO_ROOT_MOTION 4u /* remove the root-motion track from the root bone */

typedef struct ages_anim_sample_job {
    ages_asset_id clip;
    float    time;                        /* seconds */
    uint32_t flags;                       /* AGES_ANIM_SAMPLE_* */
    ages_transform* out_pose;             /* [clip track_count] */
    float*   out_curves;                  /* [clip curve_count] or null (clip curve order) */
} ages_anim_sample_job;
AGES_ASSERT_SIZE(ages_anim_sample_job, 32);

/* ---- the function table (ages_plugin_desc.api) -------------------------------- */
typedef struct ages_anim_api {
    uint32_t size; uint32_t version;      /* version = AGES_ANIM_API_MINOR */

    /* -- assets -- */
    /* MAIN. Validates the blob fully, then makes it available under `id`
     * (host-chosen, nonzero, unique per library). AGES_ERR_STATE if `id` is in
     * use; AGES_ERR_CORRUPT_DATA / AGES_ERR_VERSION on a bad blob. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN. AGES_ERR_STATE while a player still uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* READ. */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out);

    /* -- cooking (ANY; offline/editor; the blob is streamed to `out`) -- */
    ages_result (AGES_CALL *skeleton_cook)(ages_plugin_ctx* ctx, const ages_skeleton_desc* desc,
                                           const ages_writer* out);
    /* The skeleton must be registered. Uses host parallel_for if available. */
    ages_result (AGES_CALL *clip_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                       const ages_clip_desc* desc, const ages_writer* out);
    /* weights: [bone_count] 0..1 per bone. */
    ages_result (AGES_CALL *mask_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                       const float* weights, uint32_t bone_count,
                                       const ages_writer* out);

    /* -- queries (READ) -- */
    ages_result (AGES_CALL *skeleton_info)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                           ages_skeleton_info* out);
    /* Copies parents [bone_count] and/or ref_local [bone_count]; either may be null. */
    ages_result (AGES_CALL *skeleton_get)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                          int32_t* parents, ages_transform* ref_local,
                                          uint32_t capacity);
    /* out_index = bone index or AGES_ANIM_NO_BONE (returns AGES_ERR_NOT_FOUND). */
    ages_result (AGES_CALL *skeleton_find_bone)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                                uint32_t name_id, int32_t* out_index);
    /* UTF-8, NUL-terminated; AGES_ERR_BUFFER_TOO_SMALL if capacity is short. */
    ages_result (AGES_CALL *skeleton_bone_name)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                                uint32_t bone, char* buf, uint32_t capacity);
    ages_result (AGES_CALL *clip_info)(ages_plugin_ctx* ctx, ages_asset_id clip, ages_clip_info* out);
    /* Copies up to capacity events; *out_count = total (BUFFER_TOO_SMALL if more). */
    ages_result (AGES_CALL *clip_events)(ages_plugin_ctx* ctx, ages_asset_id clip,
                                         ages_clip_event* out, uint32_t capacity, uint32_t* out_count);
    /* Root-motion delta from t0 to t1 (wrapping over loops if t1 < t0 for a
     * looping clip), in the root's space at t0. */
    ages_result (AGES_CALL *clip_root_motion)(ages_plugin_ctx* ctx, ages_asset_id clip,
                                              float t0, float t1, ages_transform* out);

    /* -- stateless pose maths (RANGE / ANY) -- */
    void (AGES_CALL *sample_range)(ages_plugin_ctx* ctx, const ages_anim_sample_job* jobs,
                                   uint32_t begin, uint32_t end, uint32_t worker_index);
    ages_result (AGES_CALL *local_to_model)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                            const ages_transform* local, ages_transform* model);
    ages_result (AGES_CALL *model_to_local)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                            const ages_transform* model, ages_transform* local);
    /* out = blend(a, b, weight x mask[bone]) in LOCAL space; out may alias a or b. */
    ages_result (AGES_CALL *blend_poses)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                         const ages_transform* a, const ages_transform* b,
                                         float weight, ages_asset_id mask, ages_transform* out);
    /* out = base + additive x weight x mask[bone]; out may alias base. */
    ages_result (AGES_CALL *apply_additive)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                            const ages_transform* base, const ages_transform* additive,
                                            float weight, ages_asset_id mask, ages_transform* out);

    /* -- players -- */
    ages_result (AGES_CALL *player_create)(ages_plugin_ctx* ctx, const ages_anim_player_desc* desc,
                                           ages_anim_player* out);                   /* MAIN */
    ages_result (AGES_CALL *player_destroy)(ages_plugin_ctx* ctx, ages_anim_player player); /* MAIN */
    ages_result (AGES_CALL *player_set_layer)(ages_plugin_ctx* ctx, ages_anim_player player,
                                              uint32_t layer, const ages_anim_layer_desc* desc); /* MAIN */
    /* MAIN. Applies play commands, then param commands, in array order. Bad
     * commands are skipped and logged; *out_failed (optional) counts them. */
    ages_result (AGES_CALL *apply_commands)(ages_plugin_ctx* ctx,
                                            const ages_anim_play_cmd* plays, uint32_t play_count,
                                            const ages_anim_param_cmd* params, uint32_t param_count,
                                            uint32_t* out_failed);
    /* READ. Copies up to `capacity` slots of one layer. */
    ages_result (AGES_CALL *player_get_slots)(ages_plugin_ctx* ctx, ages_anim_player player,
                                              uint32_t layer, ages_anim_slot_state* out,
                                              uint32_t capacity, uint32_t* out_count);
    /* RANGE over frame->players. Players in one range must be distinct. */
    void (AGES_CALL *evaluate_range)(ages_plugin_ctx* ctx, const ages_anim_frame* frame,
                                     uint32_t begin, uint32_t end, uint32_t worker_index);
} ages_anim_api;
AGES_ASSERT_SIZE(ages_anim_api, 8 + 8 * 24);

AGES_END_C

#endif /* AGES_ANIM_H */
