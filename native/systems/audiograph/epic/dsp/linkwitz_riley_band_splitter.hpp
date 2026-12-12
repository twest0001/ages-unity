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
// Changes from 5.9.0:
//  - FVariablePoleFilter and the splitter are plain structs with fixed arrays
//    (5 bands, 4 biquads per filter), so init can be called while running.
//  - Planar band outputs; every sample goes through the whole chain at once, so
//    the shared and per-band work buffers are gone. Same output.
#ifndef AGES_AG_EPIC_DSP_LINKWITZ_RILEY_BAND_SPLITTER_HPP
#define AGES_AG_EPIC_DSP_LINKWITZ_RILEY_BAND_SPLITTER_HPP

#include <stdint.h>

#include "epic/dsp/filter.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxSplitterBands = 5;
constexpr int32_t kMaxPoleFilters = 4;

enum class FilterOrder : int32_t { TwoPole = 1, FourPole, SixPole, EightPole };

// A cascade of identical biquads.
struct VariablePoleFilter {
    BiquadFilter filters[kMaxPoleFilters];
    int32_t num_filters;
    int32_t num_channels;

    void init(FilterOrder order, float sample_rate, int32_t channels, float frequency, BiquadFilterType type,
              float bandwidth);
    void set_params(BiquadFilterType type, float frequency, float bandwidth);
    void process_audio_frame(const float* in, float* out); // out may be in
};

struct LinkwitzRileyBandSplitter {
    VariablePoleFilter filters[kMaxSplitterBands][kMaxSplitterBands - 1];
    int32_t filter_count[kMaxSplitterBands];
    float crossovers[kMaxSplitterBands - 1];
    float bandwidth;
    float sample_rate;
    FilterOrder order;
    int32_t num_bands;
    int32_t num_channels;

    // `in_crossovers` holds num_bands - 1 frequencies.
    void init(int32_t channels, float in_sample_rate, FilterOrder in_order, bool phase_compensate,
              const float* in_crossovers, int32_t bands);
    void set_crossovers(const float* in_crossovers); // num_bands - 1 values
    // `in` is interleaved; out[band] receives num_frames * num_channels values.
    void process_audio(const float* in, float* const* out, int32_t num_frames);

private:
    void for_each_filter_param(bool initialise);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
