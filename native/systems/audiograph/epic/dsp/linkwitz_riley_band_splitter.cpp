// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/LinkwitzRileyBandSplitter.h
//           Engine/Source/Runtime/SignalProcessing/Private/LinkwitzRileyBandSplitter.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/VariablePoleFilter.h
//           Engine/Source/Runtime/SignalProcessing/Private/VariablePoleFilter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see linkwitz_riley_band_splitter.hpp.
#include "epic/dsp/linkwitz_riley_band_splitter.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

void VariablePoleFilter::init(FilterOrder order, float sample_rate, int32_t channels, float frequency,
                              BiquadFilterType type, float bandwidth)
{
    num_filters = clamp_of((int32_t)order, (int32_t)1, kMaxPoleFilters);
    num_channels = channels;
    for (int32_t i = 0; i < num_filters; ++i)
        filters[i].init(sample_rate, channels, type, frequency, bandwidth, 0.f);
}

void VariablePoleFilter::set_params(BiquadFilterType type, float frequency, float bandwidth)
{
    for (int32_t i = 0; i < num_filters; ++i) filters[i].set_params(type, frequency, bandwidth, 0.f);
}

void VariablePoleFilter::process_audio_frame(const float* in, float* out)
{
    filters[0].process_audio_frame(in, out);
    for (int32_t i = 1; i < num_filters; ++i) filters[i].process_audio_frame(out, out);
}

void LinkwitzRileyBandSplitter::init(int32_t channels, float in_sample_rate, FilterOrder in_order,
                                     bool phase_compensate, const float* in_crossovers, int32_t bands)
{
    num_bands = clamp_of(bands, (int32_t)1, kMaxSplitterBands);
    num_channels = clamp_of(channels, (int32_t)1, (int32_t)8);
    sample_rate = in_sample_rate;
    order = (FilterOrder)clamp_of((int32_t)in_order, (int32_t)1, kMaxPoleFilters);
    for (int32_t b = 0; b < kMaxSplitterBands; ++b) filter_count[b] = 0;
    if (num_bands <= 1) return;

    // GetQ: (3 n - 6) / n decibels for a cascade of n biquads.
    const int32_t n = (int32_t)order;
    const float q_db = (3.f * (float)n - 6.f) / (float)n;
    bandwidth = get_bandwidth_from_q(convert_to_linear(q_db));
    for (int32_t i = 0; i < num_bands - 1; ++i) crossovers[i] = in_crossovers[i];

    filter_count[0] = num_bands - 1;
    for (int32_t b = 1; b < num_bands; ++b) {
        const int32_t count = num_bands - b;
        filter_count[b] = phase_compensate ? count : clamp_of(count, (int32_t)1, (int32_t)2);
    }
    for_each_filter_param(true);
}

void LinkwitzRileyBandSplitter::set_crossovers(const float* in_crossovers)
{
    if (num_bands <= 1) return;
    for (int32_t i = 0; i < num_bands - 1; ++i) crossovers[i] = in_crossovers[i];
    for_each_filter_param(false);
}

void LinkwitzRileyBandSplitter::for_each_filter_param(bool initialise)
{
    auto apply = [&](int32_t band, int32_t filter, BiquadFilterType type, int32_t crossover) {
        VariablePoleFilter& f = filters[band][filter];
        if (initialise) f.init(order, sample_rate, num_channels, crossovers[crossover], type, bandwidth);
        else f.set_params(type, crossovers[crossover], bandwidth);
    };
    apply(0, 0, BiquadFilterType::ButterworthLowPass, 0);
    for (int32_t f = 1; f < filter_count[0]; ++f) apply(0, f, BiquadFilterType::AllPass, f);
    apply(num_bands - 1, 0, BiquadFilterType::ButterworthHighPass, num_bands - 2);
    for (int32_t b = 1; b < num_bands - 1; ++b) {
        apply(b, 0, BiquadFilterType::ButterworthHighPass, b - 1);
        apply(b, 1, BiquadFilterType::ButterworthLowPass, b);
        for (int32_t f = 2; f < filter_count[b]; ++f) apply(b, f, BiquadFilterType::AllPass, b + f - 1);
    }
}

void LinkwitzRileyBandSplitter::process_audio(const float* in, float* const* out, int32_t num_frames)
{
    if (num_bands <= 1) {
        for (int32_t i = 0; i < num_frames * num_channels; ++i) out[0][i] = in[i];
        return;
    }
    // Odd orders invert every other band.
    const bool odd_order = ((int32_t)order & 1) != 0;
    for (int32_t frame = 0; frame < num_frames; ++frame) {
        const int32_t at = frame * num_channels;
        float shared[8];
        float band_frame[8];
        for (int32_t c = 0; c < num_channels; ++c) shared[c] = in[at + c];
        for (int32_t b = 0; b < num_bands; ++b) {
            int32_t f = 0;
            if (b > 0) {
                filters[b][0].process_audio_frame(shared, shared);
                ++f;
            }
            for (int32_t c = 0; c < num_channels; ++c) band_frame[c] = shared[c];
            for (; f < filter_count[b]; ++f) filters[b][f].process_audio_frame(band_frame, band_frame);
            const bool invert = odd_order && (b & 1) != 0;
            for (int32_t c = 0; c < num_channels; ++c) out[b][at + c] = invert ? band_frame[c] * -1.f : band_frame[c];
        }
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
