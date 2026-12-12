// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h
//           Engine/Source/Runtime/SignalProcessing/Private/Dsp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Only the helpers the graph ops and their DSP classes use are ported.
//  - FMath:: -> local inline helpers; transcendental functions -> ages::ag::amath (deterministic).
//  - FMath::LogX(10, x) -> amath::log10(x); LogX(2, x) -> amath::log2(x).
//  - FVector2D domains/ranges -> two floats; the mapping is still done in double.
//  - FExponentialEase / FLinearEase are plain structs set up by init() (op state is
//    zeroed, then initialised; no constructors).
//  - The buffer forms of encode/decode mid-side take pointers and a count.
//  - Names follow our style: Audio::ConvertToLinear -> ages::ag::dsp::convert_to_linear.
#ifndef AGES_AG_EPIC_DSP_MATH_HPP
#define AGES_AG_EPIC_DSP_MATH_HPP

#include <stdint.h>

#include "src/amath.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr float kPi = 3.1415926535897932f;
constexpr float kHalfPi = 1.57079632679489661923f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kSmallNumber = 1.e-8f;
constexpr float kKindaSmallNumber = 1.e-4f;
constexpr float kBigNumber = 3.4e+38f;

template <typename T> inline T min_of(T a, T b) { return a < b ? a : b; }
template <typename T> inline T max_of(T a, T b) { return b < a ? a : b; }
inline float abs_of(float x) { return __builtin_fabsf(x); }
inline int32_t abs_of(int32_t x) { return x < 0 ? -x : x; }
inline float floor_of(float x) { return __builtin_floorf(x); }
inline int32_t floor_to_int(float x) { return (int32_t)__builtin_floorf(x); }
inline int32_t ceil_to_int(float x) { return (int32_t)__builtin_ceilf(x); }
inline float sqrt_of(float x) { return __builtin_sqrtf(x); }
inline double sqrt_of(double x) { return __builtin_sqrt(x); }

// FMath::Clamp: x < lo ? lo : (x < hi ? x : hi). With lo > hi (or hi < 0 with
// lo == 0) this keeps UE's result, which the ported code relies on.
template <typename T> inline T clamp_of(T x, T lo, T hi) { return x < lo ? lo : (x < hi ? x : hi); }

inline float lerp(float a, float b, float t) { return a + t * (b - a); }
inline bool is_nearly_equal(float a, float b, float tolerance = kSmallNumber) { return abs_of(a - b) <= tolerance; }
inline bool is_nearly_zero(float a, float tolerance = kSmallNumber) { return abs_of(a) <= tolerance; }
inline bool is_nan(float x) { return x != x; }

// FMath::GetRangePct + GetMappedRangeValueClamped / Unclamped.
inline float range_pct(float lo, float hi, float value)
{
    const float divisor = hi - lo;
    if (is_nearly_zero(divisor)) return value >= hi ? 1.0f : 0.0f;
    return (value - lo) / divisor;
}
inline float mapped_range_clamped(float in_lo, float in_hi, float out_lo, float out_hi, float value)
{
    return lerp(out_lo, out_hi, clamp_of(range_pct(in_lo, in_hi, value), 0.0f, 1.0f));
}
inline double mapped_range_unclamped(double in_lo, double in_hi, double out_lo, double out_hi, double value)
{
    const double divisor = in_hi - in_lo;
    double pct;
    if (__builtin_fabs(divisor) <= 1.e-8) pct = value >= in_hi ? 1.0 : 0.0;
    else pct = (value - in_lo) / divisor;
    return out_lo + pct * (out_hi - out_lo);
}

// ---- levels ------------------------------------------------------------------------
inline float convert_to_decibels(float linear, float floor_value = kSmallNumber)
{
    return 20.0f * amath::log10(max_of(linear, floor_value));
}
inline float convert_to_linear(float decibels) { return amath::pow(10.0f, decibels / 20.0f); }
inline float get_gain_from_velocity(float velocity)
{
    if (velocity == 0.0f) return 0.0f;
    return (velocity * velocity) / (127.0f * 127.0f);
}

// FMath::Sinh. amath has no sinh: a series near zero (where the exponentials
// cancel), the exponential form elsewhere.
inline float sinh_of(float x)
{
    if (abs_of(x) < 0.5f) {
        const float x2 = x * x;
        return x * (1.0f + x2 / 6.0f * (1.0f + x2 / 20.0f * (1.0f + x2 / 42.0f * (1.0f + x2 / 72.0f))));
    }
    return 0.5f * (amath::exp(x) - amath::exp(-x));
}

// ---- fast approximations -----------------------------------------------------------
inline float fast_sin(float x) { return (4.0f * x) / kPi * (1.0f - abs_of(x) / kPi); }
inline float fast_sin2(float x)
{
    float x2 = fast_sin(x);
    x2 = 0.225f * (x2 * abs_of(x2) - x2) + x2;
    return x2;
}
inline float fast_sin3(float x)
{
    const float abs_x = abs_of(x);
    const float numerator = 16.0f * x * (kPi - abs_x);
    const float denominator = 5.0f * kPi * kPi - 4.0f * abs_x * (kPi - abs_x);
    return numerator / denominator;
}
inline float fast_tanh(float x)
{
    if (x < -3) return -1.0f;
    if (x > 3) return 1.0f;
    const float input_squared = x * x;
    return x * (27.0f + input_squared) / (27.0f + 9.0f * input_squared);
}
inline float fast_tan(float x)
{
    const float num = x * (1.0f - abs_of(x) / kPi);
    const float den = (x + 0.5f * kPi) * (1.0f - abs_of(x + 0.5f * kPi) / kPi);
    return num / den;
}

// ---- polarity ------------------------------------------------------------------------
inline float get_bipolar(float x) { return 2.0f * x - 1.0f; }
inline float get_unipolar(float x) { return 0.5f * x + 0.5f; }
inline void convert_bipolar_buffer_to_unipolar(float* buffer, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) buffer[i] = buffer[i] * 0.5f + 0.5f;
}
inline bool is_audio_buffer_silent(const float* buffer, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) {
        if (abs_of(buffer[i]) > kSmallNumber) return false;
    }
    return true;
}

// ---- pitch and frequency -------------------------------------------------------------
inline float get_frequency_from_midi(float note) { return 440.0f * amath::pow(2.0f, (note - 69.0f) / 12.0f); }

// Maps value in [domain_lo, domain_hi] onto [range_lo, range_hi] logarithmically.
inline float get_log_frequency_clamped(float value, float domain_lo, float domain_hi, float range_lo, float range_hi)
{
    if (value <= domain_lo) return range_lo;
    if (value >= domain_hi) return range_hi;
    if (is_nan(value)) return range_lo;
    const double log_lo = max_of((double)amath::log(range_lo), (double)kSmallNumber);
    const double log_hi = min_of((double)amath::log(range_hi), (double)kBigNumber);
    const float linear = (float)mapped_range_unclamped(domain_lo, domain_hi, log_lo, log_hi, (double)value);
    return amath::exp(linear);
}
inline float get_linear_frequency_clamped(float frequency, float domain_lo, float domain_hi, float range_lo, float range_hi)
{
    if (frequency <= range_lo) return domain_lo;
    if (frequency >= range_hi) return domain_hi;
    if (is_nan(frequency)) return domain_lo;
    const double log_lo = max_of((double)amath::log(range_lo), (double)kSmallNumber);
    const double log_hi = min_of((double)amath::log(range_hi), (double)kBigNumber);
    const double frequency_log = amath::log(frequency);
    return (float)mapped_range_unclamped(log_lo, log_hi, domain_lo, domain_hi, frequency_log);
}

inline float get_midi_from_frequency(float frequency) { return 69.0f + 12.0f * amath::log2(frequency / 440.0f); }
inline float get_midi_from_frequency(float frequency, float tuning_frequency)
{
    if (tuning_frequency <= 0.f) return 0.f;
    return 69.0f + 12.0f * amath::log2(frequency / tuning_frequency);
}
inline float get_pitch_scale_from_midi_note(int32_t base_note, int32_t target_note)
{
    const float base_frequency = get_frequency_from_midi(clamp_of((float)base_note, 0.0f, 127.0f));
    const float target_frequency = 440.0f * amath::pow(2.0f, ((float)target_note - 69.0f) / 12.0f);
    return target_frequency / base_frequency;
}
inline float get_frequency_multiplier(float semitones)
{
    if (semitones == 0.0f) return 1.0f;
    return amath::pow(2.0f, semitones / 12.0f);
}
inline float get_semitones(float multiplier)
{
    if (multiplier <= 0.0f) return 12.0f * amath::log2(kSmallNumber);
    return 12.0f * amath::log2(multiplier);
}

// ---- pan and mid-side ------------------------------------------------------------------
inline void get_stereo_pan(float linear_pan, float& out_left, float& out_right)
{
    const float left_phase = 0.5f * kPi * (0.5f * (linear_pan + 1.0f) + 1.0f);
    const float right_phase = 0.25f * kPi * (linear_pan + 1.0f);
    out_left = clamp_of(fast_sin(left_phase), 0.0f, 1.0f);
    out_right = clamp_of(fast_sin(right_phase), 0.0f, 1.0f);
}
inline void encode_mid_side(float& left, float& right)
{
    const float temp = (left - right);
    left = (left + right);
    right = temp;
}
inline void decode_mid_side(float& mid, float& side)
{
    const float temp = (mid - side) * 0.5f;
    mid = (mid + side) * 0.5f;
    side = temp;
}
inline void encode_mid_side(const float* left, const float* right, float* out_mid, float* out_side, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) {
        const float l = left[i], r = right[i];
        out_mid[i] = l + r;
        out_side[i] = l - r;
    }
}
inline void decode_mid_side(const float* mid, const float* side, float* out_left, float* out_right, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) {
        const float m = mid[i], s = side[i];
        out_left[i] = (m + s) * 0.5f;
        out_right[i] = (m - s) * 0.5f;
    }
}

// ---- bandwidth and Q --------------------------------------------------------------------
inline float get_bandwidth_from_q(float q_in)
{
    const float q = max_of(kKindaSmallNumber, q_in);
    const float arg = 0.5f * ((1.0f / q) + sqrt_of(1.0f / (q * q) + 4.0f));
    return 2.0f * amath::log2(arg);
}
inline float get_q_from_bandwidth(float bandwidth)
{
    const float clamped = max_of(kKindaSmallNumber, bandwidth);
    const float temp = amath::pow(2.0f, clamped);
    return sqrt_of(temp) / (temp - 1.0f);
}

// ---- eases ------------------------------------------------------------------------------
// FExponentialEase.
struct ExponentialEase {
    float current_value;
    float threshold;
    float target_value;
    float ease_factor;
    float one_minus_ease;
    float ease_times_target;

    void init(float init_value = 0.0f, float factor = 0.001f, float in_threshold = kKindaSmallNumber)
    {
        current_value = init_value;
        threshold = in_threshold;
        target_value = init_value;
        ease_factor = factor;
        one_minus_ease = 1.0f - factor;
        ease_times_target = factor * init_value;
    }
    bool is_done() const { return abs_of(target_value - current_value) < threshold; }
    float next_value()
    {
        if (is_done()) return current_value;
        // 5.9's form: (1 - ease) * current + ease * target, not current + (target - current) * ease.
        return current_value = one_minus_ease * current_value + ease_times_target;
    }
    float next_value(uint32_t num_ticks)
    {
        while (num_ticks && !is_done()) {
            current_value = one_minus_ease * current_value + ease_times_target;
            --num_ticks;
        }
        return current_value;
    }
    float peek() const { return current_value; }
    void set_ease_factor(float factor)
    {
        ease_factor = factor;
        one_minus_ease = 1.0f - factor;
    }
    void set_value(float value, bool is_init = false)
    {
        target_value = value;
        ease_times_target = ease_factor * target_value;
        if (is_init) current_value = target_value;
    }
    static float factor_for_tau(float tau, float sample_rate)
    {
        return 1.0f - amath::exp(-1.0f / (tau * sample_rate));
    }
};

// FLinearEase.
struct LinearEase {
    float start_value;
    float current_value;
    float delta_value;
    float sample_rate;
    int32_t duration_ticks;
    int32_t current_tick;
    int32_t is_init;

    void init(float in_sample_rate)
    {
        start_value = 0.0f;
        current_value = 0.0f;
        delta_value = 0.0f;
        sample_rate = in_sample_rate;
        duration_ticks = 0;
        current_tick = 0;
        is_init = 1;
    }
    bool is_done() const { return current_tick >= duration_ticks; }
    void set_value_range(float start, float end, float time_sec)
    {
        start_value = start;
        current_value = start;
        set_value(end, time_sec);
    }
    float next_value()
    {
        if (is_done()) return current_value;
        current_value = delta_value * (float)current_tick / (float)duration_ticks + start_value;
        ++current_tick;
        return current_value;
    }
    float next_value(int32_t num_ticks)
    {
        if (is_done()) return current_value;
        current_tick = min_of(current_tick + num_ticks, duration_ticks);
        current_value = delta_value * (float)current_tick / (float)duration_ticks + start_value;
        return current_value;
    }
    float peek() const { return current_value; }
    void set_value_interrupt(float value)
    {
        if (is_done()) {
            current_value = value;
        } else {
            duration_ticks = duration_ticks - current_tick;
            current_tick = 0;
            delta_value = value - current_value;
            start_value = current_value;
        }
    }
    void set_value(float value, float time_sec = 0.0f)
    {
        if (is_init) {
            is_init = 0;
            duration_ticks = 0;
        } else {
            duration_ticks = (int32_t)(sample_rate * time_sec);
        }
        current_tick = 0;
        if (duration_ticks == 0) {
            current_value = value;
        } else {
            delta_value = value - current_value;
            start_value = current_value;
        }
    }
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
