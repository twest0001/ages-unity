/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_ag_shim.h - the permanent Unity audio shim, AudioPluginAgesGraph
 * (docs/systems/audiograph/DESIGN.md 8.1 and 10.2). It is never hot-swapped and
 * links nothing of ages_audiograph: the host hands it the current function table
 * and context, and hands it the new ones after every swap.
 *
 * Threads. "Control" functions are for the host's main thread only, one at a
 * time. "Audio" functions are for the engine's audio thread(s): no allocation, no
 * lock, no system call. Both may run at the same time.
 */
#ifndef AGES_AG_SHIM_H
#define AGES_AG_SHIM_H

#include "ages/ages_audiograph.h"

AGES_BEGIN_C

#if defined(_WIN32)
#  define AGES_AG_SHIM_API __declspec(dllexport)
#else
#  define AGES_AG_SHIM_API __attribute__((visibility("default")))
#endif

#define AGES_AG_SHIM_VERSION 1
#define AGES_AG_SHIM_MAX_VOICES 512
#define AGES_AG_SHIM_MAX_BUSES 32
#define AGES_AG_SHIM_FADE_FRAMES 64u

#define AGES_AG_SHIM_RUNNING 0
#define AGES_AG_SHIM_PREROLL 1
#define AGES_AG_SHIM_FENCED  2

typedef struct ages_ag_shim_voice_desc {
    uint32_t size; uint32_t version;  /* sizeof, 1 */
    ages_ag_instance instance;
    uint32_t sample_rate;             /* Hz, for underrun times */
    uint32_t channels;                /* output channels of the audio callback, 1..8 */
    uint32_t max_frames;              /* largest callback expected (the DSP buffer size) */
    uint32_t reserve_frames;          /* most a fence can pre-render for this voice */
    int32_t  bus;                     /* -1 = its own audio source, else the mixer bus */
    uint32_t render_flags;            /* AGES_AG_RENDER_METER | AGES_AG_RENDER_VALUES */
} ages_ag_shim_voice_desc;
AGES_ASSERT_SIZE(ages_ag_shim_voice_desc, 40);

typedef struct ages_ag_shim_event {
    int32_t  voice;
    int32_t  kind;                    /* AGES_AG_EVENT_* */
    uint32_t index;
    int32_t  type;
    uint64_t frame;                   /* on the voice's own frame clock */
    uint64_t bits;
} ages_ag_shim_event;
AGES_ASSERT_SIZE(ages_ag_shim_event, 32);

typedef struct ages_ag_shim_stats {
    uint32_t size; uint32_t version;  /* caller sets: sizeof, 1 */
    uint32_t voices;                  /* active voices */
    uint32_t events_dropped;
    uint64_t callbacks;               /* audio entry points served */
    uint64_t frames;                  /* voice frames served */
    uint64_t render_ns_last;          /* library time of the last callback */
    uint64_t render_ns_max;           /* worst callback since the last reset */
    uint64_t render_ns_total;
    uint64_t underruns;               /* voice callbacks a fence left short */
    uint64_t underrun_frames;
    uint32_t render_errors;           /* items the library refused */
    uint32_t fence_state;             /* AGES_AG_SHIM_* */
} ages_ag_shim_stats;
AGES_ASSERT_SIZE(ages_ag_shim_stats, 80);

/* ---- control ---------------------------------------------------------------- */
AGES_AG_SHIM_API int32_t ages_ag_shim_version(void);
/* Point the audio side at a library image (nulls: silence). Safe at any time; a
 * swap calls it between fence_close and fence_open. */
AGES_AG_SHIM_API void ages_ag_shim_bind(const ages_ag_api* api, ages_plugin_ctx* ctx);
/* Returns a voice id > 0 or a negative ages_result. */
AGES_AG_SHIM_API int32_t ages_ag_shim_voice_add(const ages_ag_shim_voice_desc* desc);
/* Returns once no audio thread renders the voice, so instance_destroy may follow. */
AGES_AG_SHIM_API int32_t ages_ag_shim_voice_remove(int32_t voice);
AGES_AG_SHIM_API int32_t ages_ag_shim_bus_assign(int32_t voice, int32_t bus);
AGES_AG_SHIM_API int32_t ages_ag_shim_voice_gain(int32_t voice, float gain);
/* status = AGES_AG_STATUS_* once every frame has left the shim; frames = frames served. */
AGES_AG_SHIM_API int32_t ages_ag_shim_voice_status(int32_t voice, int32_t* out_status, uint64_t* out_frames);
/* Remove every voice, drop pending events, clear statistics and unbind. */
AGES_AG_SHIM_API void ages_ag_shim_reset(void);

/* The fence (DESIGN 8.1). preroll: every voice renders `reserve_frames` ahead on
 * its next callback. close: waits for that (at most timeout_ms), then stops all
 * library calls. open: audio resumes with the bound table and drains the reserve
 * first; *out_underrun_frames = the longest gap any voice had. */
AGES_AG_SHIM_API int32_t ages_ag_shim_fence_preroll(uint32_t reserve_frames);
AGES_AG_SHIM_API int32_t ages_ag_shim_fence_close(uint32_t timeout_ms);
AGES_AG_SHIM_API int32_t ages_ag_shim_fence_open(uint32_t* out_underrun_frames);
AGES_AG_SHIM_API int32_t ages_ag_shim_fence_state(void);

AGES_AG_SHIM_API uint32_t ages_ag_shim_drain_events(ages_ag_shim_event* out, uint32_t max);
AGES_AG_SHIM_API int32_t ages_ag_shim_stats_get(ages_ag_shim_stats* out);
AGES_AG_SHIM_API void ages_ag_shim_stats_reset(void);

/* ---- audio ------------------------------------------------------------------ */
/* data[i] *= graph output (the source plays 1.0 samples, so data holds the
 * engine's spatial gains). Silence for an unknown voice. */
AGES_AG_SHIM_API int32_t ages_ag_shim_render_voice(int32_t voice, float* data, int32_t frames, int32_t channels);
/* data = graph output. */
AGES_AG_SHIM_API int32_t ages_ag_shim_render_voice_into(int32_t voice, float* data, int32_t frames, int32_t channels);
/* data += every voice of `bus`, in one library call where possible. */
AGES_AG_SHIM_API int32_t ages_ag_shim_render_bus(int32_t bus, float* data, int32_t frames, int32_t channels);

AGES_END_C

#endif /* AGES_AG_SHIM_H */
