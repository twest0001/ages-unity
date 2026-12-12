// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/LKFSAnalyzer.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/LKFSUtils.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/LKFSAnalyzer.h
//           Engine/Source/Runtime/SignalProcessing/Private/LoudnessAnalyzer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Overall (weighted sum) results only; no per-channel results.
//  - Histories are fixed rings of the 60 s integration time; the loudness range sorts a copy.
//  - The energy is the mean square, so a full scale 997 Hz sine in one channel reads -3.01 LKFS.
//  - A silent range reads 0, 0; loudness of silence is floored at -120 dB.
#include "epic/analysis/analysis.hpp"

#include <math.h>

namespace ages {
namespace am {
namespace {

constexpr float kAbsoluteGate = 1.17246636e-7f; /* -70 LKFS */

float lkfs(float energy) { return 10.0f * log10f(energy > 1.e-12f ? energy : 1.e-12f) - 0.691f; }

/* |H|^2 of a biquad at `omega`. */
float biquad_power(double omega, double b0, double b1, double b2, double a1, double a2)
{
    const double c = cos(omega);
    const double numerator = b1 * b1 + (b0 - b2) * (b0 - b2) + 2.0 * b1 * (b0 + b2) * c + 4.0 * b0 * b2 * c * c;
    const double denominator = a1 * a1 + (1.0 - a2) * (1.0 - a2) + 2.0 * a1 * (1.0 + a2) * c + 4.0 * a2 * c * c;
    return denominator != 0.0 ? float(numerator / denominator) : 0.0f;
}

/* The two K weighting filters, defined at 48 kHz. */
float k_power(float hz)
{
    if (hz > 24000.0f) return 0.0f;
    const double omega = double(hz) / 48000.0 * 6.283185307179586;
    const float shelf = biquad_power(omega, 1.53512485958697, -2.69169618940638, 1.19839281085285,
                                     -1.69065929318241, 0.73248077421585);
    const float highpass = biquad_power(omega, 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621);
    return fabsf(shelf * highpass);
}

/* The mean of the newest `count` ring entries above `gate`, 0 if none. */
float gated_mean(const float* ring, uint32_t written, uint32_t count, float gate)
{
    const uint32_t have = written < count ? written : count;
    float sum = 0.0f;
    uint32_t used = 0;
    for (uint32_t i = written - have; i < written; ++i) {
        const float v = ring[i % kLkfsHistory];
        if (v > gate) {
            sum += v;
            ++used;
        }
    }
    return used ? sum / float(used) : 0.0f;
}

void loudness_range(const float* ring, uint32_t written, float* sorted, float* low, float* high)
{
    const uint32_t have = written < kLkfsHistory ? written : kLkfsHistory;
    float gate = gated_mean(ring, written, have, kAbsoluteGate) * 0.01f; /* -20 LU */
    if (gate < kAbsoluteGate) gate = kAbsoluteGate;
    uint32_t n = 0;
    for (uint32_t i = written - have; i < written; ++i) {
        const float v = ring[i % kLkfsHistory];
        if (v >= gate) sorted[n++] = lkfs(v);
    }
    *low = *high = 0.0f;
    if (!n) return;
    for (uint32_t gap = n / 2u; gap; gap /= 2u)
        for (uint32_t i = gap; i < n; ++i) {
            const float v = sorted[i];
            uint32_t j = i;
            for (; j >= gap && sorted[j - gap] > v; j -= gap) sorted[j] = sorted[j - gap];
            sorted[j] = v;
        }
    *low = sorted[uint32_t(roundf(10.0f * float(n - 1u) / 100.0f))];
    *high = sorted[uint32_t(roundf(95.0f * float(n - 1u) / 100.0f))];
}

uint32_t divide_up(uint32_t a, uint32_t b) { return a / b + (a % b ? 1u : 0u); }

} // namespace

LkfsConfig lkfs_config(const ages_am_analyzer_desc& desc, float* window, float* weights)
{
    LkfsConfig c = {};
    const float rate = float(desc.sample_rate);
    c.loudness.channels = desc.channels;
    c.loudness.fft = kLkfsFft;
    const float per_bin = rate / float(kLkfsFft + 2u);
    c.loudness.min_bin = uint32_t(roundf(20.0f / per_bin));
    const float top = roundf(24000.0f / per_bin) + 1.0f;
    c.loudness.max_bin = top < float(kLkfsFft / 2u + 1u) ? uint32_t(top) : kLkfsFft / 2u + 1u;
    c.loudness.energy_scale = 2.0f / (float(kLkfsFft) * float(kLkfsFft));
    for (uint32_t i = 0; i < kLkfsFft; ++i) {
        window[i] = 1.0f;
        weights[i] = k_power(float(i) * rate / float(kLkfsFft));
    }

    /* 5.9 TuneSlidingWindowHopSize: a window hop between 1/4 and 3/4 of the
     * window that divides the 100 ms period best. */
    const uint32_t period = uint32_t(ceilf(0.1f * rate));
    const uint32_t low = kLkfsFft / 4u < period ? kLkfsFft / 4u : period;
    const uint32_t high = 3u * kLkfsFft / 4u < period ? 3u * kLkfsFft / 4u : period;
    uint32_t mismatch = period + 2u;
    for (uint32_t hop = low; hop <= high; ++hop) {
        const uint32_t n = period / hop;
        if (period - hop * n < mismatch) {
            mismatch = period - hop * n;
            c.hop = hop;
            c.every = n;
        }
    }
    const uint32_t analysis = uint32_t(ceilf(0.4f * rate));
    c.windows = (analysis - kLkfsFft / 2u) / c.hop + 1u;
    if (analysis < kLkfsFft / 2u || !c.windows) c.windows = 1u;
    const uint32_t result_frames = c.every * c.hop;
    c.short_results = divide_up(uint32_t(3.0f * rate), result_frames);
    c.history = divide_up(uint32_t(60.0f * rate), result_frames);
    if (c.history > kLkfsHistory) c.history = kLkfsHistory;
    c.integrated_every = divide_up(desc.sample_rate, result_frames);
    return c;
}

bool lkfs_run(const LkfsConfig& c, LkfsState& state, float* memory, const float* input, const float* window,
              const float* weights, const float* cosines, const float* sines, float* real, float* imag, float* row)
{
    float* energies = memory;
    float* results = energies + c.windows;
    float* short_terms = results + kLkfsHistory;
    float* sorted = short_terms + kLkfsHistory;

    float channels[2 * (AGES_AM_MAX_CHANNELS + 1)];
    loudness_run(c.loudness, input, window, weights, cosines, sines, real, imag, channels);
    energies[state.window_count % c.windows] = channels[2u * c.loudness.channels];
    ++state.window_count;
    if (state.window_count < c.windows || (state.window_count - c.windows) % c.every) return false;

    float energy = 0.0f;
    for (uint32_t i = 0; i < c.windows; ++i) energy += energies[i];
    energy /= float(c.windows);
    results[state.result_count % kLkfsHistory] = energy;
    ++state.result_count;
    const uint32_t count = state.result_count;

    const uint32_t recent = count < c.short_results ? count : c.short_results;
    float short_term = 0.0f;
    for (uint32_t i = count - recent; i < count; ++i) short_term += results[i % kLkfsHistory];
    short_term /= float(recent);
    short_terms[(count - 1u) % kLkfsHistory] = short_term;

    if (count == 1u || count % c.integrated_every == 0u) {
        const uint32_t have = count < c.history ? count : c.history;
        float sum = 0.0f;
        for (uint32_t i = count - have; i < count; ++i) sum += results[i % kLkfsHistory];
        state.integrated = lkfs(sum / float(have));
        const float first = gated_mean(results, count, c.history, kAbsoluteGate);
        state.gated = lkfs(gated_mean(results, count, c.history, first * 0.1f));
        loudness_range(short_terms, count, sorted, &state.range_low, &state.range_high);
    }

    row[0] = energy;
    row[1] = lkfs(energy);
    row[2] = lkfs(short_term);
    row[3] = state.integrated;
    row[4] = state.gated;
    row[5] = state.range_low;
    row[6] = state.range_high;
    return true;
}

} // namespace am
} // namespace ages
