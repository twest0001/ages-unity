// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/SynesthesiaSpectrumAnalyzer.cpp
//           Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/ConstantQAnalyzer.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/ConstantQ.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/MelScale.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - One analyzer covers the three scales; input channels are averaged.
//  - Linear: 512 sample rectangular window, power over fft / 2 + 1 bins (the 5.9 defaults).
//  - Constant-Q: 1024 samples, Blackman, 12 bands per octave from 40 Hz, equal energy, decibels with a -90 dB floor.
//  - Mel: the 5.9 mel kernel (26 bands, 100 Hz to 10 kHz) over a Blackman window, as power; 5.9 has no mel analyzer of its own.
#include "epic/analysis/analysis.hpp"

#include <math.h>

#include "src/fft.hpp"

namespace ages {
namespace am {
namespace {

float mel_to_hz(float mel) { return 700.f * (expf(mel / 1127.f) - 1.f); }
float hz_to_mel(float hz) { return 1127.f * logf(hz / 700.f + 1.f); }
float larger(float a, float b) { return a > b ? a : b; }
float clamped(float v, float low, float high) { return v < low ? low : (v > high ? high : v); }

uint32_t mel_row(const SpectrumConfig& c, const ages_am_analyzer_desc& desc, uint32_t band, float* row,
                 uint32_t* start)
{
    const float low_hz = desc.min_hz > 0.0f ? desc.min_hz : 100.0f;
    const float high_hz = desc.max_hz > low_hz ? desc.max_hz : larger(10000.0f, low_hz);
    const float min_mel = hz_to_mel(low_hz);
    const float delta = (hz_to_mel(high_hz) - min_mel) / float(c.bands > 1u ? c.bands - 1u : 1u);
    const float bins_per_hz = float(c.fft) / float(desc.sample_rate);
    const float center_mel = min_mel + delta * float(band);
    const float lower = mel_to_hz(center_mel - delta) * bins_per_hz;
    const float center = mel_to_hz(center_mel) * bins_per_hz;
    const float upper = mel_to_hz(center_mel + delta) * bins_per_hz;
    const uint32_t bins = c.fft / 2u + 1u;
    const int32_t first = lower > 0.0f ? int32_t(ceilf(lower)) : 0;
    const int32_t last = int32_t(floorf(upper));
    *start = 0;
    if (last < first || uint32_t(first) >= bins) return 0;
    uint32_t count = uint32_t(last - first + 1);
    if (count > bins - uint32_t(first)) count = bins - uint32_t(first);
    const float rise = 1.0f / larger(1.e-8f, center - lower);
    const float fall = 1.0f / larger(1.e-8f, upper - center);
    const float norm = 0.5f * (upper - lower);
    for (uint32_t i = 0; i < count; ++i) {
        const float at = float(uint32_t(first) + i);
        const float value = at < center ? (at - lower) * rise : (upper - at) * fall;
        row[i] = larger(value, 0.0f) / (norm > 0.0f ? norm : 1.0f);
    }
    *start = uint32_t(first);
    return count;
}

uint32_t constant_q_row(const SpectrumConfig& c, const ages_am_analyzer_desc& desc, uint32_t band, float* row,
                        uint32_t* start)
{
    const float rate = float(desc.sample_rate);
    const float lowest = desc.min_hz > 0.0f ? desc.min_hz : 40.0f;
    const float center = lowest * powf(2.0f, float(band) / 12.0f);
    const float width = larger(1.e-8f, center * (powf(2.0f, 1.0f / 12.0f) - 1.0f));
    *start = 0;
    if (center - width > rate || center > 2.0f * rate) return 0;

    const uint32_t bins = c.fft / 2u + 1u;
    const float reach = width * sqrtf(-2.0f * logf(1.e-8f));
    const float low_hz = clamped(center - reach, 0.0f, rate / 2.0f);
    const float high_hz = clamped(center + reach, 0.0f, rate / 2.0f);
    const int32_t first = int32_t(ceilf(float(c.fft) * low_hz / rate));
    const int32_t last = int32_t(floorf(float(c.fft) * high_hz / rate));
    uint32_t count = last >= first ? uint32_t(last - first + 1) : 1u;
    if (uint32_t(first) >= bins) return 0;
    if (count > bins - uint32_t(first)) count = bins - uint32_t(first);

    float sum = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float delta = float(uint32_t(first) + i) * rate / float(c.fft) - center;
        row[i] = expf(-0.5f * (delta * delta) / (width * width));
        if (!__builtin_isfinite(row[i])) row[i] = 0.0f;
        sum += row[i];
    }
    float digital = larger(1.0f / float(c.fft), width / rate);
    if (sum < 0.95f) { /* the band is narrower than a bin: interpolate */
        for (uint32_t i = 0; i < count; ++i) row[i] = 0.0f;
        const float position = float(c.fft) * center / rate - float(first);
        const int32_t lower = int32_t(floorf(position));
        const int32_t upper = lower + 1;
        const bool has_lower = lower >= 0 && uint32_t(lower) < count;
        const bool has_upper = upper >= 0 && uint32_t(upper) < count;
        if (has_lower && has_upper) {
            row[lower] = 1.0f - (position - float(lower));
            row[upper] = 1.0f - row[lower];
        } else if (has_lower) {
            row[lower] = 1.0f;
        } else if (has_upper) {
            row[upper] = 1.0f;
        }
        if (has_lower || has_upper) digital = 1.0f / float(c.fft);
    }
    const float norm = digital * float(c.fft) * sqrtf(6.2831853f);
    for (uint32_t i = 0; i < count; ++i) row[i] /= norm;
    *start = uint32_t(first);
    return count;
}

} // namespace

SpectrumConfig spectrum_config(const ages_am_analyzer_desc& desc)
{
    SpectrumConfig c = {};
    c.scale = desc.mode;
    c.channels = desc.channels;
    c.fft = desc.fft_size;
    if (c.scale == AGES_AM_SCALE_LINEAR)
        c.bands = c.fft / 2u + 1u;
    else
        c.bands = desc.bands ? desc.bands : (c.scale == AGES_AM_SCALE_MEL ? 26u : 96u);
    c.frames = c.fft;
    c.floor_db = desc.noise_floor_db < 0.0f ? desc.noise_floor_db : -90.0f;
    return c;
}

uint32_t spectrum_kernel(const SpectrumConfig& config, const ages_am_analyzer_desc& desc, uint32_t band, float* row,
                         uint32_t* start)
{
    return config.scale == AGES_AM_SCALE_MEL ? mel_row(config, desc, band, row, start)
                                             : constant_q_row(config, desc, band, row, start);
}

void spectrum_run(const SpectrumConfig& c, const float* input, const float* window, const float* bounds,
                  const float* weights, const float* cosines, const float* sines, float* real, float* imag,
                  float* out)
{
    for (uint32_t i = 0; i < c.fft; ++i) {
        float sum = 0.0f;
        for (uint32_t ch = 0; i < c.frames && ch < c.channels; ++ch) {
            const float v = input[i * c.channels + ch];
            if (__builtin_isfinite(v)) sum += v;
        }
        real[i] = sum / float(c.channels) * window[i];
        imag[i] = 0.0f;
    }
    fft_forward(c.fft, cosines, sines, real, imag);
    const uint32_t bins = c.fft / 2u + 1u;
    const float scale = 1.0f / float(c.fft);
    for (uint32_t i = 0; i < bins; ++i) real[i] = (real[i] * real[i] + imag[i] * imag[i]) * scale;
    if (c.scale == AGES_AM_SCALE_LINEAR) {
        for (uint32_t i = 0; i < bins; ++i) out[i] = real[i];
        return;
    }
    for (uint32_t band = 0; band < c.bands; ++band) {
        const uint32_t start = uint32_t(bounds[2u * band]);
        const uint32_t count = uint32_t(bounds[2u * band + 1u]);
        float sum = 0.0f;
        for (uint32_t i = 0; i < count; ++i) sum += real[start + i] * weights[i];
        weights += count;
        if (c.scale == AGES_AM_SCALE_CONSTANT_Q)
            sum = larger(sum > 0.0f ? 10.0f * log10f(sum) : c.floor_db, c.floor_db);
        out[band] = sum;
    }
}

} // namespace am
} // namespace ages
