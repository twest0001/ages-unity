/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Function table of the spike 0 stub. Mirrored by hand in
 * Assets/AgesSamples/Animation/Spike/SpikeNative.cs. */
#ifndef AGES_SPIKE_H
#define AGES_SPIKE_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

typedef struct ages_spike_frame {
    ages_transform* src;          /* LOCAL poses, character_count x bone_count */
    ages_transform* dst;          /* LOCAL output, same shape */
    const ages_transform* from;   /* pose the blend starts at, same shape */
    uint32_t bone_count;
    uint32_t character_count;
    float time;                   /* seconds since the blend started */
    float duration;
} ages_spike_frame;
AGES_ASSERT_SIZE(ages_spike_frame, 40);

typedef struct ages_spike_api {
    uint32_t size; uint32_t version;
    /* RANGE: blend src towards `from` into dst for characters [begin, end). */
    void (AGES_CALL *process_range)(ages_plugin_ctx* ctx, const ages_spike_frame* frame,
                                    uint32_t begin, uint32_t end, uint32_t worker_index);
    /* RANGE: write a synthetic animated pose into src for characters [begin, end). */
    void (AGES_CALL *sample_range)(ages_plugin_ctx* ctx, const ages_spike_frame* frame,
                                   uint32_t begin, uint32_t end, uint32_t worker_index);
} ages_spike_api;
AGES_ASSERT_SIZE(ages_spike_api, 24);

AGES_END_C

#endif
