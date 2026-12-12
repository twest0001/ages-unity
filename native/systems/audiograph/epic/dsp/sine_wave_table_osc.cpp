// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/SineWaveTableOsc.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see sine_wave_table_osc.hpp. The table is computed at
// compile time with a double series, so every platform gets the same bytes.
#include "epic/dsp/sine_wave_table_osc.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

constexpr double kPiD = 3.141592653589793238462643383279502884;

// sin(x) for x in [0, 2 pi]: reduce to [-pi/2, pi/2], then a Taylor series.
constexpr double series_sin(double x)
{
    if (x > kPiD) x -= 2.0 * kPiD;
    if (x > kPiD / 2.0) x = kPiD - x;
    if (x < -kPiD / 2.0) x = -kPiD - x;
    const double x2 = x * x;
    double term = x;
    double sum = x;
    for (int n = 1; n <= 12; ++n) {
        term *= -x2 / (double)((2 * n) * (2 * n + 1));
        sum += term;
    }
    return sum;
}

struct SineTable {
    float values[kSineWaveTableSize];
};

constexpr SineTable make_sine_table()
{
    SineTable table{};
    for (int32_t i = 0; i < kSineWaveTableSize; ++i) {
        // 5.9: FMath::Sin(Phase * 2.f * PI), all in float.
        const float phase = (float)i / kSineWaveTableSize;
        const float angle = phase * 2.f * kPi;
        table.values[i] = (float)series_sin((double)angle);
    }
    return table;
}

constexpr SineTable kSineTable = make_sine_table();

} // namespace

const float* sine_wave_table() { return kSineTable.values; }

void SineWaveTableOsc::init_default()
{
    frequency_hz = 440.0f;
    sample_rate = 48000.0f;
    read_index = 0.0f;
    initial_phase = 0.0f;
    instantaneous_phase = 0.0f;
    set_frequency_hz(frequency_hz);
}

void SineWaveTableOsc::init(float in_sample_rate, float in_frequency_hz, float in_phase)
{
    sample_rate = clamp_of(in_sample_rate, 0.0f, in_sample_rate);
    frequency_hz = clamp_of(in_frequency_hz, 0.0f, in_frequency_hz);
    initial_phase = clamp_of(in_phase, 0.0f, 1.0f);
    instantaneous_phase = initial_phase;
    reset();
    update_phase_increment();
}

void SineWaveTableOsc::set_sample_rate(float in_sample_rate)
{
    sample_rate = clamp_of(in_sample_rate, 0.0f, in_sample_rate);
    update_phase_increment();
}

void SineWaveTableOsc::reset()
{
    read_index = initial_phase * kSineWaveTableSize;
    while (read_index >= kSineWaveTableSize) read_index -= kSineWaveTableSize;
}

void SineWaveTableOsc::set_frequency_hz(float in_frequency_hz)
{
    frequency_hz = clamp_of(in_frequency_hz, 0.0f, in_frequency_hz);
    update_phase_increment();
}

void SineWaveTableOsc::set_phase(float in_phase)
{
    const float clamped = clamp_of(in_phase, 0.0f, 1.0f);
    if (!is_nearly_equal(clamped, initial_phase)) {
        const float difference = clamped - initial_phase;
        instantaneous_phase = clamped;
        read_index += difference * kSineWaveTableSize;
        while (read_index >= kSineWaveTableSize) read_index -= kSineWaveTableSize;
        while (read_index < 0.0f) read_index += kSineWaveTableSize;
    }
}

void SineWaveTableOsc::update_phase_increment()
{
    phase_increment = (float)kSineWaveTableSize * frequency_hz / (float)sample_rate;
}

void SineWaveTableOsc::generate(float* out, int32_t num)
{
    const float half_num = max_of(1.f, static_cast<float>(num / 2));
    float triangle_peak = 0.0f;
    const bool interpolate_phase = !is_nearly_equal(initial_phase, instantaneous_phase);
    if (interpolate_phase) {
        const float difference = instantaneous_phase - initial_phase;
        triangle_peak = difference * 2 / num;
        initial_phase = instantaneous_phase;
    }
    // A non-finite increment (huge frequency) would never wrap: 5.9 spins, we stop.
    if (!(abs_of(phase_increment) < 1.e9f)) phase_increment = 0.f;
    if (!(abs_of(read_index) < 1.e9f)) read_index = 0.f;

    const float* table = kSineTable.values;
    for (int32_t i = 0; i < num; ++i) {
        const int32_t prev = clamp_of((int32_t)read_index, 0, kSineWaveTableSize - 1);
        const float alpha = clamp_of(read_index - (float)prev, 0.f, 1.f);
        const int32_t next = (prev + 1) % kSineWaveTableSize;
        out[i] = lerp(table[prev], table[next], alpha);

        if (interpolate_phase) {
            const float block_fraction = static_cast<float>(i);
            const float shift = triangle_peak * abs_of((abs_of(1.f - block_fraction / half_num) - 1.f));
            read_index += phase_increment + shift;
        } else {
            read_index += phase_increment;
        }
        // 5.9 subtracts the table size in a loop; one remainder gives the same
        // value without a loop whose length depends on the frequency.
        if (read_index >= kSineWaveTableSize) {
            read_index -= (float)kSineWaveTableSize * floor_of(read_index / kSineWaveTableSize);
        }
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
