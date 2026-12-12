// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundOscillators.h
//           Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h (FastAsin)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The generator class templates become block functions over one POD Phasor
//    and a wave functor, shared by the oscillator and super oscillator ops.
//  - A wavetable lookup at a NaN phase reads entry 0 (5.9 would read out of range).
//  - generate_block steps the phase and frequency in locals (the same arithmetic).
#ifndef AGES_AG_EPIC_NODES_GEN_OSCILLATORS_HPP
#define AGES_AG_EPIC_NODES_GEN_OSCILLATORS_HPP

#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/sine_wave_table_osc.hpp"
#include "epic/nodes/gen_common.hpp"

namespace ages {
namespace ag {
namespace gen {

// ---- generators ------------------------------------------------------------------
struct GeneratorArgs {
    float sample_rate;
    float frequency_hz;
    float glide_ease;
    float pulse_width;
    bool bipolar;
    float* out;
    const float* fm;
    int32_t num;
};

struct Phasor {
    float phase;
    float current_freq;
};

inline void wrap_phase(float& phase)
{
    if (phase >= 1.f) phase -= __builtin_truncf(phase);
    if (phase < 0.0f) phase -= __builtin_truncf(phase) + 1.f;
}

inline float poly_smooth_saw(float phase, float phase_delta)
{
    float output = 0.0f;
    const float delta = dsp::abs_of(phase_delta);
    if (phase > 1.0f - delta) {
        const float dist = (phase - 1.0f) / delta;
        output = -dist * dist - 2.0f * dist - 1.0f;
    } else if (phase < delta) {
        const float dist = phase / delta;
        output = dist * dist - 2.0f * dist + 1.0f;
    }
    return output;
}

inline float fast_asin(float value)
{
    constexpr float kFastAsinHalfPi = 1.5707963050f;
    const bool nonnegative = value >= 0.0f;
    const float x = dsp::abs_of(value);
    float omx = 1.0f - x;
    if (omx < 0.0f) omx = 0.0f;
    const float root = dsp::sqrt_of(omx);
    float result = ((((((-0.0012624911f * x + 0.0066700901f) * x - 0.0170881256f) * x + 0.0308918810f) * x -
                      0.0501743046f) * x + 0.0889789874f) * x - 0.2145988016f) * x + kFastAsinHalfPi;
    result *= root;
    return nonnegative ? kFastAsinHalfPi - result : result - kFastAsinHalfPi;
}

inline float sine_table_value(float phase)
{
    const float* table = dsp::sine_wave_table();
    float fraction = phase;
    // FMath::Wrap to [0, 1]; the phase is already within a few cycles of it.
    if (fraction > -8.0f && fraction < 8.0f) {
        while (fraction < 0.0f) fraction += 1.0f;
        while (fraction > 1.0f) fraction -= 1.0f;
    }
    const float position = fraction * dsp::kSineWaveTableSize + 0.5f;
    const int32_t index = (position >= 0.0f && position < (float)dsp::kSineWaveTableSize) ? (int32_t)position : 0;
    return table[index];
}

struct SinfWave {
    float operator()(float phase, float, const GeneratorArgs&) const { return amath::sin(phase * dsp::kTwoPi); }
};
struct BhaskaraWave {
    float operator()(float phase, float, const GeneratorArgs&) const
    {
        const float radians = phase * dsp::kTwoPi;
        return dsp::fast_sin3(radians < 0 ? radians + dsp::kPi : radians - dsp::kPi);
    }
};
struct SineTableWave {
    float operator()(float phase, float, const GeneratorArgs&) const { return sine_table_value(phase); }
};
struct SawWave {
    float operator()(float phase, float, const GeneratorArgs&) const { return -1.f + (2.f * phase); }
};
struct SawPolySmoothWave {
    float operator()(float phase, float delta, const GeneratorArgs&) const
    {
        constexpr float kOneOverTanhOnePointFive = 1.10479139f;
        float output = dsp::get_bipolar(phase);
        output = dsp::fast_tanh(1.5f * output) * kOneOverTanhOnePointFive;
        output += poly_smooth_saw(phase, delta);
        return output;
    }
};
struct SquareWave {
    float operator()(float phase, float delta, const GeneratorArgs& args) const
    {
        const float width = (delta >= 0) ? args.pulse_width : 1 - args.pulse_width;
        return phase >= width ? 1.f : -1.f;
    }
};
struct SquarePolySmoothWave {
    float operator()(float phase, float delta, const GeneratorArgs& args) const
    {
        float saw1 = dsp::get_bipolar(phase);
        saw1 += poly_smooth_saw(phase, delta);

        float shifted = 0.0f;
        if (delta > 0.0f) {
            shifted = phase + args.pulse_width;
            if (shifted >= 1.0f) shifted -= 1.0f;
        } else {
            shifted = phase - args.pulse_width;
            if (shifted <= 0.0f) shifted += 1.0f;
        }

        float saw2 = dsp::get_bipolar(shifted);
        saw2 += poly_smooth_saw(shifted, delta);

        if (delta > 0.0f) return saw1 - saw2 + 2.0f * (args.pulse_width - 0.5f);
        return saw1 - saw2 + 2.0f * (0.5f - args.pulse_width);
    }
};
struct TriangleWave {
    float operator()(float phase, float, const GeneratorArgs&) const
    {
        constexpr float kOneOverFastAsinHalfPi = 1.f / 1.5707963050f;
        const float radians = phase * dsp::kTwoPi;
        return fast_asin(dsp::fast_sin3(radians - dsp::kPi)) * kOneOverFastAsinHalfPi;
    }
};

inline bool is_constant_frequency(const Phasor& p, const GeneratorArgs& args)
{
    return dsp::is_nearly_equal(args.frequency_hz, p.current_freq) || p.current_freq < 0.f ||
           dsp::is_nearly_equal(args.glide_ease, 1.0f);
}

// TGenerateBlock.
template <typename W>
void generate_block(Phasor& p, const GeneratorArgs& args, W wave)
{
    float* out = args.out;
    const float one_over_sample_rate = 1.f / args.sample_rate;
    // The phase and frequency step in locals: the stores through `out` could alias p.
    float phase = p.phase;
    if (is_constant_frequency(p, args)) {
        p.current_freq = args.frequency_hz;
        const float delta = args.frequency_hz * one_over_sample_rate;
        for (int32_t i = 0; i < args.num; ++i) {
            wrap_phase(phase);
            const float value = wave(phase, delta, args);
            out[i] = args.bipolar ? value : dsp::get_unipolar(value);
            phase += delta;
        }
    } else {
        float current = p.current_freq;
        for (int32_t i = 0; i < args.num; ++i) {
            wrap_phase(phase);
            const float delta = current * one_over_sample_rate;
            const float value = wave(phase, delta, args);
            out[i] = args.bipolar ? value : dsp::get_unipolar(value);
            phase += delta;
            current = current + args.glide_ease * (args.frequency_hz - current);
        }
        p.current_freq = current;
    }
    p.phase = phase;
}

// TGenerateBlockFM. 5.9 clamps the modulated frequency only for bipolar output.
template <typename W>
void generate_block_fm(Phasor& p, const GeneratorArgs& args, W wave)
{
    const float nyquist = args.sample_rate / 2.0f;
    float* out = args.out;
    const float one_over_sample_rate = 1.f / args.sample_rate;
    const bool constant = is_constant_frequency(p, args);
    for (int32_t i = 0; i < args.num; ++i) {
        float frequency = (constant ? args.frequency_hz : p.current_freq) + args.fm[i];
        if (args.bipolar) frequency = dsp::clamp_of(frequency, -nyquist, nyquist);
        const float delta = frequency * one_over_sample_rate;
        wrap_phase(p.phase);
        const float value = wave(p.phase, delta, args);
        out[i] = args.bipolar ? value : dsp::get_unipolar(value);
        p.phase += delta;
        if (!constant) p.current_freq = p.current_freq + args.glide_ease * (args.frequency_hz - p.current_freq);
    }
    if (constant) p.current_freq = args.frequency_hz;
}

} // namespace gen
} // namespace ag
} // namespace ages

#endif
