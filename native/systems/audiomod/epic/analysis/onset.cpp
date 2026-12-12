// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/OnsetAnalyzer.cpp
//           Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/PeakPicker.cpp
//           Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesia/Private/OnsetNRT.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/FloatArrayMath.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Mel bands of the power spectrum, floored at -60 dB; the strength is the mean rise over four hops.
//  - Sensitivity is fixed at 0.5 and `threshold`, when set, replaces the mean delta it gives.
//  - Offline picks peaks over the whole signal, as 5.9 does, with filter windows clamped at the ends.
//  - Live detection is new: it normalises by the range seen so far and answers post-window hops late.
//  - Multi-channel input is averaged to mono.
#include "epic/analysis/analysis.hpp"

#include <math.h>
#include <stddef.h>

namespace ages {
namespace am {
namespace {

/* FMath::InterpExpoIn at alpha = 0.5. */
float at_half(float low, float high) { return low + (high - low) * 0.03125f; }

uint32_t hops(float seconds, float hop_rate)
{
    const float n = roundf(seconds * hop_rate);
    return n > 1.0f ? uint32_t(n) : 1u;
}

} // namespace

OnsetConfig onset_config(const ages_am_analyzer_desc& desc)
{
    OnsetConfig c = {};
    const uint32_t window = 4u * desc.hop_frames;
    uint32_t fft = 64u;
    while (fft < window) fft <<= 1;
    c.mel.scale = AGES_AM_SCALE_MEL;
    c.mel.channels = desc.channels;
    c.mel.fft = fft;
    c.mel.bands = kOnsetBands;
    c.mel.frames = window;
    const float rate = float(desc.sample_rate) / float(desc.hop_frames);
    c.pre_max = hops(at_half(0.01f, 0.3f), rate);
    c.post_max = hops(at_half(0.01f, 0.1f), rate);
    c.pre_mean = hops(at_half(0.05f, 0.5f), rate);
    c.post_mean = hops(at_half(0.05f, 0.5f), rate);
    c.wait = hops(at_half(0.01f, 0.25f), rate);
    c.delta = desc.threshold > 0.0f ? desc.threshold : at_half(0.01f, 0.2f);
    return c;
}

ages_am_analyzer_desc onset_kernel_desc(const ages_am_analyzer_desc& desc)
{
    ages_am_analyzer_desc k = desc;
    const float low = (desc.min_hz > 0.0f ? desc.min_hz : 20.0f) * 1.1f;
    const float high = (desc.max_hz > 0.0f ? desc.max_hz : 16000.0f) * 0.9f;
    k.min_hz = low > 20.0f ? low : 20.0f;
    k.max_hz = high < 20000.0f ? high : 20000.0f;
    return k;
}

float onset_strength(OnsetState& state, float* mel, float* previous)
{
    float* old = previous + state.lag_index * kOnsetBands;
    float sum = 0.0f;
    for (uint32_t b = 0; b < kOnsetBands; ++b) {
        float db = mel[b] > 0.0f ? 10.0f * log10f(mel[b]) : -90.0f;
        if (db < -60.0f) db = -60.0f;
        mel[b] = db;
        const float rise = db - old[b];
        if (rise > 0.0f) sum += rise;
        old[b] = db;
    }
    state.lag_index = (state.lag_index + 1u) % kOnsetLag;
    return sum / float(kOnsetBands);
}

bool onset_is_peak(const OnsetConfig& c, const float* x, uint32_t stride, uint32_t count, uint32_t index, float low,
                   float high)
{
    const float scale = high > low ? 1.0f / (high - low) : 0.0f;
    const float value = x[size_t(index) * stride];
    uint32_t from = index > c.pre_max ? index - c.pre_max : 0u;
    uint32_t to = index + c.post_max < count ? index + c.post_max : count - 1u;
    for (uint32_t i = from; i <= to; ++i)
        if (x[size_t(i) * stride] > value) return false;
    from = index > c.pre_mean ? index - c.pre_mean : 0u;
    to = index + c.post_mean < count ? index + c.post_mean : count - 1u;
    float sum = 0.0f;
    for (uint32_t i = from; i <= to; ++i) sum += x[size_t(i) * stride];
    const float mean = sum / float(to - from + 1u);
    return (value - low) * scale >= (mean - low) * scale + c.delta;
}

bool onset_push(const OnsetConfig& c, OnsetState& state, float* ring, float strength)
{
    const uint32_t size = onset_ring(c);
    for (uint32_t i = 1; i < size; ++i) ring[i - 1u] = ring[i];
    ring[size - 1u] = strength;
    if (!state.count || strength < state.low) state.low = strength;
    if (!state.count || strength > state.high) state.high = strength;
    ++state.count;
    if (state.cooldown) {
        --state.cooldown;
        return false;
    }
    const uint32_t post = c.post_max > c.post_mean ? c.post_max : c.post_mean;
    if (state.count <= post) return false;
    const uint32_t filled = state.count < size ? state.count : size;
    const float* x = ring + (size - filled);
    if (!onset_is_peak(c, x, 1u, filled, filled - 1u - post, state.low, state.high)) return false;
    state.cooldown = c.wait - 1u;
    return true;
}

void onset_pick(const OnsetConfig& c, float* entries, uint32_t count)
{
    float low = 0.0f, high = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float v = entries[2u * size_t(i)];
        if (!i || v < low) low = v;
        if (!i || v > high) high = v;
        entries[2u * size_t(i) + 1u] = 0.0f;
    }
    for (uint32_t i = 0; i < count;) {
        if (onset_is_peak(c, entries, 2u, count, i, low, high)) {
            entries[2u * size_t(i) + 1u] = 1.0f;
            i += c.wait;
        } else {
            ++i;
        }
    }
}

} // namespace am
} // namespace ages
