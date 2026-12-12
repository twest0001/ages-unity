// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/GrainEnvelope.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Pointer and count instead of TArray; FMath -> amath.
//  - get_value limits the upper index to the last entry (5.9 reads one past the
//    end at fraction 1, with a weight of zero).
#ifndef AGES_AG_EPIC_DSP_GRAIN_ENVELOPE_HPP
#define AGES_AG_EPIC_DSP_GRAIN_ENVELOPE_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

enum class GrainEnvelopeType : int32_t {
    Gaussian,
    Triangle,
    DownwardTriangle,
    UpwardTriangle,
    ExponentialDecay,
    ExponentialAttack,
    Hann,
};

void generate_grain_envelope(float* data, int32_t num, GrainEnvelopeType type);
float grain_envelope_value(const float* data, int32_t num, float fraction);

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
