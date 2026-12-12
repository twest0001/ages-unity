// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Channels/MovieSceneCurveChannelImpl.cpp, MovieSceneInterpolation.cpp,
//   MovieScene/Private/MovieSceneSection.cpp, MovieScene/Private/Evaluation/MovieSceneSequenceTransform.cpp,
//   MovieSceneTracks/Private/Systems/MovieScenePiecewiseDoubleBlenderSystem.cpp,
//   MovieSceneTracks/Private/Sections/MovieSceneSkeletalAnimationSection.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Declarations of the ported maths. Pure functions: no allocation, no globals,
// safe from any thread. Times are ticks; "fraction" times are tick + subframe as
// a double. Inputs are already validated by the caller.
#ifndef AGES_CINE_EPIC_H
#define AGES_CINE_EPIC_H

#include "ages/ages_cine.h"

AGES_BEGIN_C

/* ---- curves (cine_curve.cpp, cine_tangents.cpp, cine_channels.cpp) ------- */
/* For both evaluators `keys` is the whole key array; the channel's keys start at
 * channel->first_key. Returns 0 when the channel has no value at `time` (no keys and no default, or
 * outside the keys with AGES_CINE_EXTRAP_NONE). A curve with exactly one key
 * has that value everywhere. Segment rule: a linear key
 * followed by a cubic key evaluates as cubic with linear tangents. */
int32_t ages_cine_epic_curve_eval(const ages_cine_channel_desc* channel, const ages_cine_key* keys,
                                  ages_cine_rate tick_rate, double time, double* out_value);
int32_t ages_cine_epic_stepped_eval(const ages_cine_channel_desc* channel, const ages_cine_key* keys,
                                    double time, double* out_value);
void ages_cine_epic_auto_tangents(ages_cine_key* keys, uint32_t count, ages_cine_rate tick_rate);

/* ---- easing (cine_easing.cpp) -------------------------------------------- */
double ages_cine_epic_ease(int32_t curve, double t); /* t clamped to [0, 1] */
/* ease_in(time) * ease_out(time) for a section; 1 when it has no easing. */
float ages_cine_epic_section_ease(const ages_cine_section_desc* section, double time);

/* ---- blending (cine_blend.cpp) ------------------------------------------- */
/* One component of one slot. Zero-initialise, add every contribution, resolve. */
typedef struct ages_cine_epic_accum {
    double absolute_total;
    double relative_total;
    double additive_total;
    float  absolute_weight;
    float  relative_weight;
    float  additive_weight;
    uint32_t override_count;
} ages_cine_epic_accum;
typedef struct ages_cine_epic_override {
    double  value;
    float   weight;
    int32_t order;
    int32_t additive; /* 1: an additive applied in blending order */
    int32_t _pad0;
} ages_cine_epic_override;
/* blend is AGES_CINE_BLEND_ABSOLUTE, RELATIVE or ADDITIVE. For
 * ADDITIVE_FROM_BASE the caller subtracts the base and passes ADDITIVE. */
void ages_cine_epic_accum_add(ages_cine_epic_accum* accum, int32_t blend, double value, float weight);
/* `overrides` sorted by order, ascending. has_initial = 0 only for slots with an
 * absolute contribution and nothing to ramp from. */
double ages_cine_epic_accum_resolve(const ages_cine_epic_accum* accum, const ages_cine_epic_override* overrides,
                                    uint32_t override_count, int32_t has_initial, double initial);

/* Integer channels (MovieScenePiecewiseIntegerBlenderSystem): the same combine with every
 * weighted contribution truncated to an integer, and the result truncated again. */
void ages_cine_epic_int_accum_add(ages_cine_epic_accum* accum, int32_t blend, double value, float weight);
double ages_cine_epic_int_accum_resolve(const ages_cine_epic_accum* accum, const ages_cine_epic_override* overrides,
                                        uint32_t override_count, int32_t has_initial, double initial);
/* Bool channels (MovieScenePiecewiseBoolBlenderSystem): contributors are ORed, weight is ignored. */
double ages_cine_epic_bool_or(double accumulated, double contributor);
/* Byte, enum and name channels step: the contributor with the highest order wins, and one that
 * is easing in at zero weight does not count yet. Returns 1 when `candidate` replaces the pick. */
int32_t ages_cine_epic_step_pick(int32_t has_pick, int32_t pick_order, int32_t order, float weight);

/* ---- nested time (cine_time.cpp) ----------------------------------------- */
typedef struct ages_cine_epic_transform {
    double  outer_start;  /* section start, outer ticks */
    double  scale;        /* inner ticks per outer tick (play rate x tick-rate ratio) */
    double  start_offset; /* inner ticks */
    double  first_loop_offset;
    double  inner_start;  /* inner playback range */
    double  inner_end;
    int32_t loop;
    int32_t _pad0;
} ages_cine_epic_transform;
double ages_cine_epic_inner_time(const ages_cine_epic_transform* t, double outer_time, int32_t* out_loop_index);

/* ---- events (cine_events.cpp) -------------------------------------------- */
/* Keys crossed moving from `from` to `to`: (from, to] forwards, [to, from) when
 * from > to. Writes key indices in play order; returns the number crossed, which
 * may exceed `capacity` (only `capacity` are written). */
uint32_t ages_cine_epic_sweep_events(const ages_cine_event_key* keys, uint32_t count, double from, double to,
                                     int32_t include_from, uint32_t* out_indices, uint32_t capacity);

/* ---- animation (cine_anim.cpp) ------------------------------------------- */
/* The position inside the clip, in seconds, at section-local `time` (ticks). */
double ages_cine_epic_clip_time(const ages_cine_clip_desc* clip, int32_t section_start, int32_t section_end,
                                ages_cine_rate tick_rate, double time);

AGES_END_C

#endif /* AGES_CINE_EPIC_H */
