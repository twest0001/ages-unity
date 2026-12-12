// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/GrainEnvelope.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see grain_envelope.hpp.
#include "epic/dsp/grain_envelope.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

void generate_grain_envelope(float* data, int32_t num, GrainEnvelopeType type)
{
    const float count = static_cast<float>(num);
    const float last = count - 1.0f;
    float n = 0.0f;
    switch (type) {
    case GrainEnvelopeType::Gaussian: {
        const float denominator = 0.3f * last / 2.0f;
        for (int32_t i = 0; i < num; ++i, n += 1.0f)
            data[i] = amath::exp(-0.5f * amath::pow((n - 0.5f * last) / denominator, 2.0f));
        break;
    }
    case GrainEnvelopeType::Triangle: {
        const float half = 0.5f * last;
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = 1.0f - abs_of((n - half) / half);
        break;
    }
    case GrainEnvelopeType::DownwardTriangle:
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = 1.0f - n / last;
        break;
    case GrainEnvelopeType::UpwardTriangle:
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = n / last;
        break;
    case GrainEnvelopeType::ExponentialDecay:
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = amath::pow((n - count + 1.0f) / last, 4.0f);
        break;
    case GrainEnvelopeType::ExponentialAttack:
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = amath::pow(n / last, 4.0f);
        break;
    case GrainEnvelopeType::Hann:
        for (int32_t i = 0; i < num; ++i, n += 1.0f) data[i] = 0.5f - 0.5f * amath::cos(2.0f * kPi * n / last);
        break;
    default:
        for (int32_t i = 0; i < num; ++i) data[i] = 0.f;
        break;
    }
}

float grain_envelope_value(const float* data, int32_t num, float fraction)
{
    const float frame = fraction * (num - 1);
    const int32_t previous = static_cast<int32_t>(frame);
    const int32_t next = min_of(num - 1, previous + 1);
    const float alpha = frame - static_cast<float>(previous);
    return lerp(data[previous], data[next], alpha);
}

} // namespace dsp
} // namespace ag
} // namespace ages
