/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_anim_types.h - data types shared by the animation libraries
 * (ages_anim, ages_retarget, ages_motion).
 *
 * Lead-owned contract (docs/systems/animation/DESIGN.md section 4). Append-only
 * after the first merge. Our own code (not derived from Unreal Engine source).
 * Engine-neutral, follows the layout rule at the top of ages_abi.h.
 *
 * Conventions used by every animation API:
 *   - Poses are arrays of ages_transform, one per bone, in skeleton order.
 *     LOCAL = relative to the parent bone; MODEL = relative to the skeleton
 *     root's space (the host's "component" or "character" space).
 *   - Bones are topologically ordered: parents[i] < i, -1 for roots.
 *   - Units are the host's units (ages_space.meters_per_unit); angles are
 *     radians, time is seconds. Libraries scale their internal tuning constants
 *     by meters_per_unit, so no unit is assumed.
 *   - Directions that matter (up for ground/height, forward for facing, the
 *     sign of yaw) come from ages_space. No axis is assumed.
 *   - Names cross the ABI as UTF-8 at cook time and as 32-bit ages_name_id()
 *     values on hot paths.
 */
#ifndef AGES_ANIM_TYPES_H
#define AGES_ANIM_TYPES_H

#include "ages_plugin.h"

AGES_BEGIN_C

#define AGES_ANIM_TYPES_VERSION 1u

#define AGES_ANIM_MAX_BONES   1024u
#define AGES_ANIM_MAX_CURVES  1024u
#define AGES_ANIM_NO_BONE     (-1)

/* ---- assets ---------------------------------------------------------------- *
 * Assets are immutable, pointer-free, little-endian blobs. The library that
 * cooks them defines their payload (versioned per kind); hosts treat them as
 * opaque bytes, store them (e.g. as a byte array in an engine asset) and
 * register them under a HOST-CHOSEN nonzero 64-bit id. The same ids are used
 * again when the host re-registers assets after a hot swap (ARCHITECTURE §3
 * step 4), so instance state that names an asset id stays valid.
 * Blobs reference other blobs by content_hash, never by id. Blobs are untrusted
 * input: every library validates them fully on register. */
typedef uint64_t ages_asset_id;

#define AGES_ASSET_SKELETON    AGES_FOURCC('A','S','K','L')
#define AGES_ASSET_CLIP        AGES_FOURCC('A','C','L','P')
#define AGES_ASSET_MASK        AGES_FOURCC('A','M','S','K') /* per-bone blend weights */
#define AGES_ASSET_RIG         AGES_FOURCC('A','R','I','G') /* chains, goals, IK solver stack */
#define AGES_ASSET_RETARGETER  AGES_FOURCC('A','R','T','G') /* two rigs, retarget poses, op stack */
#define AGES_ASSET_MM_SCHEMA   AGES_FOURCC('A','M','S','C') /* motion matching feature schema */
#define AGES_ASSET_MM_DATABASE AGES_FOURCC('A','M','D','B') /* cooked search index */

typedef struct ages_asset_header {
    uint32_t magic;        /* AGES_ASSET_* */
    uint32_t version;      /* per-kind payload version */
    uint64_t total_size;   /* bytes including this header */
    uint64_t content_hash; /* 64-bit FNV-1a over every byte after this header */
    uint32_t flags;        /* reserved, 0 */
    uint32_t _pad0;
} ages_asset_header;
AGES_ASSERT_SIZE(ages_asset_header, 32);

/* asset_register flags */
#define AGES_ASSET_REG_COPY   0u /* the library copies the blob (AGES_MEM_ASSET) */
#define AGES_ASSET_REG_RETAIN 1u /* zero-copy: the library keeps the pointer until
                                  * asset_unregister or shutdown. The host keeps the
                                  * bytes alive, unmoved and unchanged (e.g. a pinned
                                  * persistent NativeArray). */

typedef struct ages_asset_info {
    uint32_t size; uint32_t version;   /* AGES_ASSET_INFO_VERSION */
    uint32_t magic; uint32_t asset_version;
    uint64_t content_hash;
    uint64_t total_size;
    uint32_t ref_count;                /* live instances using it; unregister fails while > 0 */
    uint32_t _pad0;
} ages_asset_info;
#define AGES_ASSET_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_asset_info, 40);

/* ---- skeleton cook input ---------------------------------------------------- */
typedef struct ages_skeleton_desc {
    uint32_t size; uint32_t version;     /* AGES_SKELETON_DESC_VERSION */
    uint32_t bone_count;                 /* 1..AGES_ANIM_MAX_BONES */
    uint32_t flags;                      /* reserved, 0 */
    const int32_t* parents;              /* [bone_count]; parents[i] < i; -1 = root */
    const char** names;            /* [bone_count]; UTF-8, unique, non-empty */
    const ages_transform* ref_local;     /* [bone_count]; reference pose, LOCAL */
} ages_skeleton_desc;
#define AGES_SKELETON_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_skeleton_desc, 40);

typedef struct ages_skeleton_info {
    uint32_t size; uint32_t version;     /* AGES_SKELETON_INFO_VERSION */
    uint32_t bone_count; uint32_t root_count;
    uint64_t content_hash;
} ages_skeleton_info;
#define AGES_SKELETON_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_skeleton_info, 24);

/* ---- clip events ------------------------------------------------------------ *
 * Markers and windows on a clip's timeline. Cooked into the clip; read back by
 * the libraries (sync, warping, motion matching flags) and reported to the host
 * when crossed during playback. */
#define AGES_CLIP_EVENT_MARKER          1 /* instant notify; params unused */
#define AGES_CLIP_EVENT_WINDOW          2 /* notify window [start,end] */
#define AGES_CLIP_EVENT_SYNC            3 /* sync marker (e.g. left/right foot plant), name_id = marker name */
#define AGES_CLIP_EVENT_WARP            4 /* motion-warp window; name_id = warp target name;
                                           * params[0] = AGES_WARP_MODE_*, params[1] = AGES_WARP_FLAG_*
                                           * bits (as float, exact below 2^24), params[2] = rotation
                                           * time multiplier (1), or the translation scale (1) in
                                           * AGES_WARP_MODE_SCALE, params[3] = max rotation rate rad/s
                                           * (0 = unlimited) */
#define AGES_CLIP_EVENT_MM_BLOCK        5 /* motion matching: no transitions INTO poses in this window */
#define AGES_CLIP_EVENT_MM_EXCLUDE      6 /* motion matching: poses in this window are not indexed */
#define AGES_CLIP_EVENT_MM_COST_ADDEND  7 /* motion matching: params[0] = cost addend for poses in window */
#define AGES_CLIP_EVENT_CONTACT         8 /* foot/hand contact window; params[0] = bone index (as float) */

/* Motion-warp window settings carried by AGES_CLIP_EVENT_WARP. */
#define AGES_WARP_MODE_SKEW            0  /* shear + scale toward the target (default) */
#define AGES_WARP_MODE_SCALE           1  /* scale root motion only, no target */
#define AGES_WARP_MODE_ADJUSTMENT      2  /* adjustment blend; API 1.1 */
#define AGES_WARP_FLAG_TRANSLATION       1u  /* warp translation (default on) */
#define AGES_WARP_FLAG_IGNORE_VERTICAL   2u  /* leave motion along ages_space.up alone (default on) */
#define AGES_WARP_FLAG_TO_FEET           4u  /* target is at the feet, not the root (default on) */
#define AGES_WARP_FLAG_ROTATION          8u  /* warp rotation (default on) */
#define AGES_WARP_FLAG_ROTATE_FACING    16u  /* face the target instead of matching its rotation */
#define AGES_WARP_FLAG_ROTATE_CLAMPED   32u  /* slerp, capped at params[3] */
#define AGES_WARP_FLAG_ROTATE_CONSTANT  64u  /* constant rate params[3] */
#define AGES_WARP_FLAG_SUBTRACT_REMAINING 128u

typedef struct ages_clip_event {
    float    start_time;   /* seconds */
    float    end_time;     /* seconds; == start_time for instant events */
    int32_t  kind;         /* AGES_CLIP_EVENT_* */
    uint32_t name_id;      /* ages_name_id() of the event, marker or warp-target name */
    float    params[4];    /* kind-specific */
} ages_clip_event;
AGES_ASSERT_SIZE(ages_clip_event, 32);

/* A clip event that fired during playback (ages_anim players, ages_motion
 * characters). Written into caller-provided per-instance arrays. */
#define AGES_ANIM_EVENT_INSTANT 0
#define AGES_ANIM_EVENT_BEGIN   1         /* window entered */
#define AGES_ANIM_EVENT_END     2         /* window left (or clip faded out) */

typedef struct ages_anim_event {
    uint64_t user_data;                   /* the instance's user_data */
    ages_asset_id clip;
    uint32_t name_id;                     /* ages_clip_event.name_id */
    int32_t  kind;                        /* AGES_CLIP_EVENT_* */
    int32_t  phase;                       /* AGES_ANIM_EVENT_* */
    float    time;                        /* clip time at which it fired */
    float    weight;                      /* blend weight when fired */
    uint32_t layer;                       /* player layer, or 0 */
} ages_anim_event;
AGES_ASSERT_SIZE(ages_anim_event, 40);

/* Easing curves for blends (crossfades, inertialization fall-off). */
#define AGES_EASE_LINEAR         0
#define AGES_EASE_CUBIC          1
#define AGES_EASE_HERMITE_CUBIC  2
#define AGES_EASE_SINUSOIDAL     3
#define AGES_EASE_QUAD_IN_OUT    4
#define AGES_EASE_CUBIC_IN_OUT   5
#define AGES_EASE_QUARTIC_IN_OUT 6
#define AGES_EASE_QUINTIC_IN_OUT 7
#define AGES_EASE_CIRC_IN        8
#define AGES_EASE_CIRC_OUT       9
#define AGES_EASE_CIRC_IN_OUT   10
#define AGES_EASE_EXP_IN        11
#define AGES_EASE_EXP_OUT       12
#define AGES_EASE_EXP_IN_OUT    13

/* ---- clip cook input -------------------------------------------------------- */
#define AGES_CLIP_LOOPING   1u
#define AGES_CLIP_ADDITIVE  2u  /* frames are LOCAL deltas from the reference pose */

#define AGES_ROOT_MOTION_NONE    0 /* root bone animates in place */
#define AGES_ROOT_MOTION_EXTRACT 1 /* root bone motion is stored as a root-motion track and
                                    * removed from the pose (the root bone keeps frame 0's
                                    * transform projected to the ground plane) */
#define AGES_ROOT_MOTION_KEEP    2 /* stored as a root-motion track AND left in the pose */

#define AGES_CLIP_COMPRESS_RAW      0 /* float tracks, no compression (tests, tools) */
#define AGES_CLIP_COMPRESS_ACL      1 /* ACL 2.1 variable bit rate, object-space error metric */
#define AGES_CLIP_COMPRESS_ACL_SAFE 2 /* ACL with high precision settings (cinematics) */

typedef struct ages_clip_desc {
    uint32_t size; uint32_t version;     /* AGES_CLIP_DESC_VERSION */
    uint32_t frame_count;                /* >= 1 */
    uint32_t track_count;                /* must equal the skeleton's bone_count */
    float    sample_rate;                /* frames per second, > 0 */
    uint32_t flags;                      /* AGES_CLIP_* */
    const ages_transform* frames;        /* [frame_count * track_count], frame-major, LOCAL */
    uint32_t curve_count;                /* 0..AGES_ANIM_MAX_CURVES */
    uint32_t event_count;
    const char** curve_names;      /* [curve_count] UTF-8; null with curve_name_ids */
    const float* curve_values;           /* [frame_count * curve_count], frame-major */
    const ages_clip_event* events;       /* [event_count] */
    int32_t  root_motion_bone;           /* AGES_ANIM_NO_BONE = no root motion */
    int32_t  root_motion_mode;           /* AGES_ROOT_MOTION_* */
    int32_t  compression;                /* AGES_CLIP_COMPRESS_* */
    float    max_error;                  /* host units; object-space error budget (ACL) */
    float    shell_distance;             /* host units; ACL virtual-vertex distance */
    uint32_t _pad0;
    /* Appended in anim API 1.1; read only when `size` covers it. */
    const uint32_t* curve_name_ids;      /* [curve_count] ages_name_id() values, unique, for
                                          * callers without the names. With curves, set this
                                          * or curve_names, not both. */
} ages_clip_desc;
#define AGES_CLIP_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_clip_desc, 96);

typedef struct ages_clip_info {
    uint32_t size; uint32_t version;     /* AGES_CLIP_INFO_VERSION */
    uint64_t skeleton_hash;              /* content_hash of the skeleton it was cooked for */
    float    duration;                   /* seconds = (frame_count - 1) / sample_rate */
    float    sample_rate;
    uint32_t frame_count; uint32_t track_count;
    uint32_t curve_count; uint32_t event_count;
    uint32_t flags; int32_t root_motion_mode;
    ages_transform root_motion_total;    /* root-motion delta over the whole clip */
    uint64_t compressed_bytes;
    float    measured_max_error;         /* host units, as measured by the cooker */
    uint32_t _pad0;
} ages_clip_info;
#define AGES_CLIP_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_clip_info, 112);

/* ---- axes ------------------------------------------------------------------- *
 * Per-axis settings come in two flavours and never in engine X/Y/Z terms:
 *   space axes - float[3] indexed by AGES_AXIS_*, meaning the host's
 *                ages_space right/up/forward in MODEL space (e.g. "scale vertical");
 *   bone axes  - the bone's own local x/y/z (joint limits, hinge axes); these
 *                come from the skeleton's data, not from any engine convention. */
#define AGES_AXIS_RIGHT   0
#define AGES_AXIS_UP      1
#define AGES_AXIS_FORWARD 2

#define AGES_BONE_AXIS_NONE 0
#define AGES_BONE_AXIS_X    1
#define AGES_BONE_AXIS_Y    2
#define AGES_BONE_AXIS_Z    3
#define AGES_BONE_AXIS_NEG_X 4
#define AGES_BONE_AXIS_NEG_Y 5
#define AGES_BONE_AXIS_NEG_Z 6

/* A (name, value) curve sample for paths where the curve set varies per frame. */
typedef struct ages_curve_value {
    uint32_t name_id;
    float    value;
} ages_curve_value;
AGES_ASSERT_SIZE(ages_curve_value, 8);

/* ---- trajectory (host-provided path of the character) ---------------------- *
 * Used by motion matching queries and warping. Positions and facings are in the
 * host's world space; time is relative to "now" (negative = history). */
typedef struct ages_trajectory_sample {
    ages_vec3 position;
    float     time;      /* seconds relative to now */
    ages_quat facing;    /* character facing (its ages_space.forward rotated by this) */
} ages_trajectory_sample;
AGES_ASSERT_SIZE(ages_trajectory_sample, 32);

AGES_END_C

#endif /* AGES_ANIM_TYPES_H */
