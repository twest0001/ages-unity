/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * post_core.h - the seam inside the "post" library: all maths on one side
 * (track A: core/ and epic/), the plugin, validation and state on the other
 * (track C: src/). Internal; not part of the ABI and not bound to C# (it sits
 * outside include/ages/ on purpose).
 *
 * Rules:
 *   - Core functions are pure apart from `view`: no allocation, no logging, no
 *     globals, no host calls.
 *   - The plugin validates pointers, handles, size/version prefixes and
 *     finiteness BEFORE calling. Core functions clamp ranges but assume finite
 *     inputs, and must produce finite outputs for any finite input.
 *   - Our own code (src/) includes this header, never one under epic/.
 */
#ifndef AGES_POST_CORE_H
#define AGES_POST_CORE_H

#include "ages/ages_post.h"

AGES_BEGIN_C

/* Per-view temporal state. POD; the plugin owns it, zeroes it at view_create
 * and serialises it field by field in the state blob. Only post_core_frame
 * changes it. All zero = a new view. */
typedef struct post_core_view {
    uint32_t frames;        /* completed build_frame calls */
    uint32_t history_valid; /* 0/1 */
    uint32_t kernel_key;    /* hash of what the prepared bloom kernel was built from; 0 = none */
    uint32_t bokeh_key;     /* hash of what the bokeh LUT was built from; 0 = none */
    uint32_t passes;        /* of the last frame */
    float    exposure;      /* last known linear exposure; 0 = none */
    float    exposure_ev100;
    uint32_t _pad0;
    ages_post_sizes sizes;  /* last reported */
} post_core_view;
AGES_ASSERT_SIZE(post_core_view, 96);

typedef struct post_core_frame_args {
    const ages_post_frame_input* input;    /* validated */
    const ages_post_settings*    settings; /* validated; may still be out of range */
    const ages_post_quality*     quality;  /* already clamped */
    float meters_per_unit;                   /* > 0 */
    uint32_t _pad0;
} post_core_frame_args;
AGES_ASSERT_SIZE(post_core_frame_args, 32);

/* Fill every field; size/version are set to the current versions. */
void post_core_default_settings(ages_post_settings* out);
/* `preset` is one of AGES_POST_PRESET_*. */
void post_core_quality_preset(int32_t preset, ages_post_quality* out);

/* Clamp in place. Returns the AGES_POST_FEATURE_* bits of the blocks changed. */
uint32_t post_core_clamp_settings(ages_post_settings* settings);
void post_core_clamp_quality(ages_post_quality* quality);

float post_core_camera_ev100(float fstop, float shutter_speed, float iso);

/* Signed radius, see ages_post_api.dof_coc_radius. Clamps settings itself. */
float post_core_coc_radius_px(const ages_post_dof_settings* dof, const ages_post_frame_input* input,
                              float view_depth_m);

/* See ages_post_api.local_exposure_curve. Clamps settings itself. */
float post_core_local_exposure_gain(const ages_post_settings* settings, float luminance_ev100);

/* The whole per-view frame: passes, dirty bits, sizes, exposure and the
 * constant block (every byte written), and the new view state. */
void post_core_frame(const post_core_frame_args* args, post_core_view* view,
                     ages_post_frame_output* out, ages_post_gpu_constants* constants);

AGES_END_C

#endif /* AGES_POST_CORE_H */
