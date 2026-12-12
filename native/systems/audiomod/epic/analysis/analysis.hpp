// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/MeterAnalyzer.cpp
//           Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/YINPitchDetector.cpp
//           Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Public/YINPitchDetector.h
//           Engine/Source/Runtime/SignalProcessing/Private/EnvelopeFollower.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/LoudnessAnalyzer.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/AudioChannelUtils.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See analysis.cpp.
#ifndef AGES_AM_EPIC_ANALYSIS_ANALYSIS_HPP
#define AGES_AM_EPIC_ANALYSIS_ANALYSIS_HPP

#include <stdint.h>

#include "ages/ages_audiomod.h"

namespace ages {
namespace am {

/* Floats of history and scratch a kernel needs, all allocated by the caller. */
struct AnalysisSizes {
    uint32_t window;  /* mono or interleaved input frames per result */
    uint32_t fft;     /* transform size, 0 = none */
    uint32_t stride;  /* floats per result row */
    uint32_t rows;
};

/* Per channel state of the meter. */
struct MeterChannel {
    float mean_square;
    float envelope;
    float peak;
    uint32_t held;
};

struct MeterConfig {
    int32_t mode;
    uint32_t channels;
    float alpha, beta;           /* 5 ms mean square */
    float attack, release;       /* per-sample coefficients */
    uint32_t hold_frames;
    float clip_threshold;
};

MeterConfig meter_config(const ages_am_analyzer_desc& desc);

/* `rows` is (channels + 1) rows of [level, peak, clip value, clipped]. */
void meter_run(const MeterConfig& config, MeterChannel* channels, const float* interleaved, uint32_t frames,
               float* rows);

struct LoudnessConfig {
    uint32_t channels;
    uint32_t fft;
    uint32_t min_bin, max_bin;
    float energy_scale;
};

/* Fills `window` and `weights` (fft values each). */
LoudnessConfig loudness_config(const ages_am_analyzer_desc& desc, uint32_t fft, float* window, float* weights);

/* `input` is fft interleaved frames; `rows` is (channels + 1) rows of
 * [energy, loudness]. real and imag are fft values of scratch. */
void loudness_run(const LoudnessConfig& config, const float* input, const float* window, const float* weights,
                  const float* cosines, const float* sines, float* real, float* imag, float* rows);

/* BS.1770 loudness: K weighted mean square of 4096 sample windows. */
struct LkfsConfig {
    LoudnessConfig loudness;
    uint32_t hop;             /* between windows */
    uint32_t windows;         /* averaged per result, and before the first one */
    uint32_t every;           /* windows between results */
    uint32_t short_results;   /* results in the short term average */
    uint32_t history;         /* results kept for integrated and range */
    uint32_t integrated_every;
};

/* Fills `window` and `weights` (4096 values each). */
LkfsConfig lkfs_config(const ages_am_analyzer_desc& desc, float* window, float* weights);

struct LkfsState {
    uint32_t window_count;
    uint32_t result_count;
    float integrated, gated, range_low, range_high;
};

constexpr uint32_t kLkfsFft = 4096u;
constexpr uint32_t kLkfsHistory = 600u;

/* Floats of `memory` lkfs_run needs: the window ring, two histories and a
 * sorting buffer. */
inline uint32_t lkfs_memory(const LkfsConfig& config) { return config.windows + 3u * kLkfsHistory; }

/* Analyses one window. True when `row` holds a new result: [energy, momentary,
 * short term, integrated, gated, range low, range high]. */
bool lkfs_run(const LkfsConfig& config, LkfsState& state, float* memory, const float* input, const float* window,
              const float* weights, const float* cosines, const float* sines, float* real, float* imag, float* row);

struct SpectrumConfig {
    int32_t scale;      /* AGES_AM_SCALE_* */
    uint32_t channels;
    uint32_t fft;
    uint32_t bands;     /* result rows */
    uint32_t frames;    /* input frames; the rest of the transform is zero */
    float floor_db;     /* constant-Q results are decibels */
};

SpectrumConfig spectrum_config(const ages_am_analyzer_desc& desc);

/* The weights of one mel or constant-Q band over the fft / 2 + 1 bins: writes
 * them to `row` (that many values) and returns how many, from bin `start`. */
uint32_t spectrum_kernel(const SpectrumConfig& config, const ages_am_analyzer_desc& desc, uint32_t band, float* row,
                         uint32_t* start);

/* `input` is fft interleaved frames. `bounds` holds {start, count} per band and
 * `weights` the rows one after another; both unused for the linear scale. */
void spectrum_run(const SpectrumConfig& config, const float* input, const float* window, const float* bounds,
                  const float* weights, const float* cosines, const float* sines, float* real, float* imag,
                  float* out);

constexpr uint32_t kOnsetBands = 26u;
constexpr uint32_t kOnsetLag = 4u;

struct OnsetConfig {
    SpectrumConfig mel;
    uint32_t pre_max, post_max, pre_mean, post_mean, wait; /* in hops */
    float delta;
};

struct OnsetState {
    uint32_t count;     /* strengths so far */
    uint32_t lag_index;
    uint32_t cooldown;  /* hops before another onset */
    float low, high;
};

/* `desc.hop_frames` is the hop; the window is four hops. */
OnsetConfig onset_config(const ages_am_analyzer_desc& desc);

/* The description spectrum_kernel takes for the onset's mel bands. */
ages_am_analyzer_desc onset_kernel_desc(const ages_am_analyzer_desc& desc);

inline uint32_t onset_ring(const OnsetConfig& c)
{
    const uint32_t pre = c.pre_max > c.pre_mean ? c.pre_max : c.pre_mean;
    const uint32_t post = c.post_max > c.post_mean ? c.post_max : c.post_mean;
    return pre + post + 1u;
}

/* Turns kOnsetBands mel powers into an onset strength. `previous` holds
 * kOnsetLag * kOnsetBands values, zero at the start. */
float onset_strength(OnsetState& state, float* mel, float* previous);

/* Is x[index] a peak, with x normalised from [low, high]? */
bool onset_is_peak(const OnsetConfig& config, const float* x, uint32_t stride, uint32_t count, uint32_t index,
                   float low, float high);

/* Live detection: appends `strength` and returns whether the frame post hops
 * back is an onset. `ring` holds onset_ring(config) values. */
bool onset_push(const OnsetConfig& config, OnsetState& state, float* ring, float strength);

/* Offline detection over `count` entries of [strength, flag]. */
void onset_pick(const OnsetConfig& config, float* entries, uint32_t count);

struct PitchConfig {
    uint32_t channels;
    uint32_t window;  /* power of two */
    uint32_t min_lag, max_lag;
    float threshold;
    float sample_rate;
};

PitchConfig pitch_config(const ages_am_analyzer_desc& desc);

/* `input` is window interleaved frames, mixed to mono. `scratch` is
 * 6 * window values. `out` is [frequency, strength]. */
void pitch_run(const PitchConfig& config, const float* input, const float* cosines, const float* sines,
               float* scratch, float* out);

} // namespace am
} // namespace ages

#endif
