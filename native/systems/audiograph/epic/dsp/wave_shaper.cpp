// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/WaveShaper.h
//           Engine/Source/Runtime/SignalProcessing/Private/WaveShaper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see wave_shaper.hpp.
#include "epic/dsp/wave_shaper.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {
float sign_of(float x) { return x > 0.f ? 1.f : (x < 0.f ? -1.f : 0.f); }
} // namespace

void WaveShaper::init()
{
    output_gain = 1.0f;
    bias = 0.f;
    type = WaveShaperType::ATan;
    set_amount(1.0f);
}

void WaveShaper::set_amount(float in)
{
    amount = max_of(in, 1.f);
    one_over_atan_amount = 1.f / amath::atan(amount);
    one_over_tanh_amount = 1.f / fast_tanh(amount);
}

void WaveShaper::set_bias(float in) { bias = clamp_of(in, -1.f, 1.f); }
void WaveShaper::set_output_gain_db(float db) { output_gain = convert_to_linear(db); }

void WaveShaper::process_audio(const float* in, float* out, int32_t num) const
{
    switch (type) {
    case WaveShaperType::ATan:
        for (int32_t i = 0; i < num; ++i)
            out[i] = output_gain * amath::atan((in[i] + bias) * amount) * one_over_atan_amount;
        break;
    case WaveShaperType::Cubic:
        for (int32_t i = 0; i < num; ++i) {
            const float x = (in[i] + bias) * amount;
            if (abs_of(x) > 1.f) out[i] = sign_of(x) * (2.f / 3.f);
            else out[i] = x - (x * x * x * (1.f / 3.f));
            out[i] *= output_gain;
        }
        break;
    case WaveShaperType::Sin:
        for (int32_t i = 0; i < num; ++i) {
            const float x = (in[i] + bias) * amount;
            if (abs_of(x) > kHalfPi) out[i] = sign_of(x);
            else out[i] = fast_sin3(x);
            out[i] *= output_gain;
        }
        break;
    case WaveShaperType::HardClip:
        for (int32_t i = 0; i < num; ++i) out[i] = output_gain * clamp_of(amount * (in[i] + bias), -1.f, 1.f);
        break;
    case WaveShaperType::Tanh:
    default:
        for (int32_t i = 0; i < num; ++i)
            out[i] = output_gain * fast_tanh((in[i] + bias) * amount) * one_over_tanh_amount;
        break;
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
