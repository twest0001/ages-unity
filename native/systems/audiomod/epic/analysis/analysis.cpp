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
//  - Plain functions over caller-owned buffers; no UObject results, no allocation, no SIMD.
//  - Meter: one result per hop of the caller; an overall row holds the loudest channel and the clip count sum.
//  - Loudness: A-weighting-free choices are fixed at the 5.9 defaults (Blackman window, D curve, 20 Hz to 10 kHz, back-compatible scaling); min_hz and max_hz override the range. Channel weights follow the default channel order for up to eight channels.
//  - YIN: the cross-correlation uses this system's FFT; multi-channel input is averaged to mono; the window is limited to the 5.9 range of 512 to 8192.
#include "epic/analysis/analysis.hpp"

#include <math.h>

#include "src/fft.hpp"

namespace ages {
namespace am {
namespace {

float maxf(float a, float b) { return a > b ? a : b; }
float clean(float v) { return __builtin_isfinite(v) ? v : 0.0f; }

float smoothing(float ms, float sample_rate, bool analog)
{
    if (!(ms > 0.0f)) return 0.0f;
    const float constant = analog ? 1.00239343f : 4.60517019f;
    return expf(-1000.0f * constant / (ms * sample_rate));
}

/* The 5.9 D curve as written there: h1 and h2 are not squared. */
float d_weight(float f)
{
    const float f2 = f * f;
    const float h1 = 1037918.48f - f2;
    const float h2 = 9837328.f - f2;
    const float h = (h1 + 1080768.16f * f2) / (h2 + 11723776.f * f2);
    return (f / 6.8966888496476e-5f) * sqrtf(h / ((f2 + 79919.29f) * (f2 + 1345600.f)));
}

float channel_weight(uint32_t channel)
{
    if (channel == 3) return 0.0f;           /* low frequency */
    return channel >= 4 ? 1.41421356f : 1.0f; /* side and back */
}

} // namespace

MeterConfig meter_config(const ages_am_analyzer_desc& desc)
{
    MeterConfig c = {};
    const float rate = float(desc.sample_rate);
    const bool analog = (desc.flags & AGES_AM_ANALYZER_FLAG_ANALOG) != 0;
    c.mode = desc.mode;
    c.channels = desc.channels;
    c.alpha = expf(-1000.0f / (rate * 5.0f));
    c.beta = 1.0f - c.alpha;
    c.attack = smoothing(desc.attack_ms, rate, analog);
    c.release = smoothing(desc.release_ms, rate, analog);
    const float hold = roundf(desc.peak_hold_ms * rate / 1000.0f);
    c.hold_frames = hold > 1.0f ? uint32_t(hold) : 1u;
    c.clip_threshold = desc.clip_threshold;
    return c;
}

void meter_run(const MeterConfig& c, MeterChannel* channels, const float* interleaved, uint32_t frames, float* rows)
{
    float* overall = rows + 4u * c.channels;
    overall[0] = overall[1] = overall[2] = overall[3] = 0.0f;
    for (uint32_t ch = 0; ch < c.channels; ++ch) {
        MeterChannel& s = channels[ch];
        float max_envelope = 0.0f, max_peak = 0.0f, clip = 0.0f;
        uint32_t clipped = 0;
        for (uint32_t n = 0; n < frames; ++n) {
            const float x = clean(interleaved[n * c.channels + ch]);
            const float magnitude = fabsf(x);
            if (magnitude > c.clip_threshold) {
                ++clipped;
                clip = maxf(clip, magnitude);
            }
            float value = magnitude;
            if (c.mode != AGES_AM_METER_PEAK) {
                s.mean_square = c.beta * x * x + c.alpha * s.mean_square;
                value = c.mode == AGES_AM_METER_RMS ? sqrtf(s.mean_square) : s.mean_square;
            }
            const float coefficient = s.envelope <= value ? c.attack : c.release;
            s.envelope = coefficient * (s.envelope - value) + value;
            max_envelope = maxf(max_envelope, s.envelope);
            if (s.envelope >= s.peak || s.held >= c.hold_frames) {
                s.peak = s.envelope;
                s.held = 0;
            } else {
                ++s.held;
            }
            max_peak = maxf(max_peak, s.peak);
        }
        float* row = rows + 4u * ch;
        row[0] = max_envelope;
        row[1] = max_peak;
        row[2] = clip;
        row[3] = float(clipped);
        overall[0] = maxf(overall[0], row[0]);
        overall[1] = maxf(overall[1], row[1]);
        overall[2] = maxf(overall[2], row[2]);
        overall[3] += row[3];
    }
}

LoudnessConfig loudness_config(const ages_am_analyzer_desc& desc, uint32_t fft, float* window, float* weights)
{
    LoudnessConfig c = {};
    c.channels = desc.channels;
    c.fft = fft;
    const float rate = float(desc.sample_rate);
    const float low = desc.min_hz > 0.0f ? desc.min_hz : 20.0f;
    const float high = desc.max_hz > low ? desc.max_hz : 10000.0f;
    /* 5.9 maps the range with the size of the transform's float output. */
    const float per_bin = rate / float(fft + 2u);
    c.min_bin = uint32_t(maxf(roundf(low / per_bin), 0.0f));
    const float top = roundf(high / per_bin) + 1.0f;
    c.max_bin = top < float(fft / 2u + 1u) ? uint32_t(maxf(top, 0.0f)) : fft / 2u + 1u;
    for (uint32_t i = 0; i < fft; ++i) {
        const float phase = 6.2831853f * float(i) / float(fft - 1u);
        window[i] = 0.42f - 0.5f * cosf(phase) + 0.08f * cosf(2.0f * phase);
        const float w = d_weight(float(i) * rate / float(fft));
        weights[i] = w * w;
    }
    const float at_1khz = d_weight(1000.0f);
    const float curve = at_1khz > 0.0f ? 1.0f / (at_1khz * at_1khz) : 1.0f;
    /* 5.9 scales its power spectrum by 1 / N, then divides by the FFT size. */
    c.energy_scale = curve / (float(fft) * float(fft));
    return c;
}

void loudness_run(const LoudnessConfig& c, const float* input, const float* window, const float* weights,
                  const float* cosines, const float* sines, float* real, float* imag, float* rows)
{
    float total = 0.0f;
    for (uint32_t ch = 0; ch < c.channels; ++ch) {
        for (uint32_t i = 0; i < c.fft; ++i) {
            real[i] = clean(input[i * c.channels + ch]) * window[i];
            imag[i] = 0.0f;
        }
        fft_forward(c.fft, cosines, sines, real, imag);
        float energy = 0.0f;
        for (uint32_t i = c.min_bin; i < c.max_bin; ++i)
            energy += (real[i] * real[i] + imag[i] * imag[i]) * weights[i];
        energy *= c.energy_scale;
        rows[2u * ch] = energy;
        rows[2u * ch + 1u] = 10.0f * log10f(maxf(energy, 1.e-12f));
        total += channel_weight(ch) * energy;
    }
    rows[2u * c.channels] = total;
    rows[2u * c.channels + 1u] = 10.0f * log10f(maxf(total, 1.e-12f));
}

PitchConfig pitch_config(const ages_am_analyzer_desc& desc)
{
    PitchConfig c = {};
    const float rate = float(desc.sample_rate);
    const float low = maxf(desc.min_hz > 0.0f ? desc.min_hz : 80.0f, 1.0f);
    const float high = maxf(desc.max_hz > 0.0f ? desc.max_hz : 2000.0f, low);
    c.channels = desc.channels;
    c.sample_rate = rate;
    c.threshold = desc.threshold > 0.0f ? (desc.threshold < 1.0f ? desc.threshold : 1.0f) : 0.15f;
    const float longest = roundf(2.0f * rate / low);
    c.window = 512u;
    while (c.window < 8192u && float(c.window) < longest) c.window <<= 1;
    const uint32_t half = c.window / 2u;
    const float shortest_lag = floorf(rate / high);
    const float longest_lag = ceilf(rate / low);
    c.min_lag = shortest_lag > 1.0f ? uint32_t(shortest_lag) : 1u;
    c.max_lag = longest_lag < float(half - 1u) ? uint32_t(longest_lag) : half - 1u;
    return c;
}

void pitch_run(const PitchConfig& c, const float* input, const float* cosines, const float* sines, float* scratch,
               float* out)
{
    const uint32_t size = c.window, half = size / 2u;
    float* mono = scratch;
    float* real_a = mono + size;
    float* imag_a = real_a + size;
    float* real_b = imag_a + size;
    float* imag_b = real_b + size;
    float* difference = imag_b + size; /* half + 1 values */
    out[0] = 0.0f;
    out[1] = 0.0f;
    if (c.min_lag >= c.max_lag) return;

    for (uint32_t i = 0; i < size; ++i) {
        float sum = 0.0f;
        for (uint32_t ch = 0; ch < c.channels; ++ch) sum += clean(input[i * c.channels + ch]);
        mono[i] = sum / float(c.channels);
        real_a[i] = i < half ? mono[i] : 0.0f;
        real_b[i] = mono[i];
        imag_a[i] = imag_b[i] = 0.0f;
    }
    /* r(tau) = sum over the first half of x[t] x[t + tau]: the inverse of
     * conj(A) B, computed as a forward transform of its conjugate. */
    fft_forward(size, cosines, sines, real_a, imag_a);
    fft_forward(size, cosines, sines, real_b, imag_b);
    for (uint32_t i = 0; i < size; ++i) {
        const float r = real_a[i] * real_b[i] + imag_a[i] * imag_b[i];
        const float m = real_a[i] * imag_b[i] - imag_a[i] * real_b[i];
        real_a[i] = r;
        imag_a[i] = -m;
    }
    fft_forward(size, cosines, sines, real_a, imag_a);
    const float scale = 1.0f / float(size);

    const float m1 = real_a[0] * scale;
    float m2 = m1;
    float running = 0.0f;
    difference[0] = 1.0f;
    for (uint32_t tau = 1; tau <= half; ++tau) {
        m2 += mono[tau + half - 1u] * mono[tau + half - 1u] - mono[tau - 1u] * mono[tau - 1u];
        const float d = maxf(0.0f, m1 + m2 - 2.0f * real_a[tau] * scale);
        running += d;
        difference[tau] = running > 0.0f ? d * float(tau) / running : 1.0f;
    }

    uint32_t best = 0;
    for (uint32_t tau = c.min_lag; tau <= c.max_lag; ++tau) {
        if (difference[tau] < c.threshold) {
            while (tau + 1u <= c.max_lag && difference[tau + 1u] < difference[tau]) ++tau;
            best = tau;
            break;
        }
    }
    if (!best) {
        best = c.min_lag;
        for (uint32_t tau = c.min_lag + 1u; tau <= c.max_lag; ++tau)
            if (difference[tau] < difference[best]) best = tau;
        if (difference[best] >= c.threshold) return;
    }
    float lag = float(best);
    float strength = 1.0f - difference[best];
    if (best > 0u && best < half) {
        const float a = -difference[best - 1u], b = -difference[best], d = -difference[best + 1u];
        const float denominator = a - 2.0f * b + d;
        if (denominator < 0.0f) {
            const float offset = 0.5f * (a - d) / denominator;
            if (offset <= 0.5f && offset >= -0.5f) {
                lag = float(best) + offset;
                strength = 1.0f + (b - 0.25f * (a - d) * offset);
            }
        }
    }
    if (!(lag >= 1.0f)) return;
    out[0] = c.sample_rate / lag;
    out[1] = strength < 0.0f ? 0.0f : (strength > 1.0f ? 1.0f : strength);
}

} // namespace am
} // namespace ages
