// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/VolumeFader.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see volume_fader.hpp.
#include "epic/dsp/volume_fader.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

float alpha_to_volume(float alpha, FaderCurve curve, float starting_value, float target)
{
    switch (curve) {
    case FaderCurve::Linear:
        return alpha;
    case FaderCurve::SCurve: {
        const float normalized = mapped_range_clamped(starting_value, target, 0.0f, 1.0f, alpha);
        float volume = 0.5f * fast_sin(kPi * normalized - kHalfPi) + 0.5f;
        volume = mapped_range_clamped(0.0f, 1.0f, starting_value, target, volume);
        return max_of(0.0f, volume);
    }
    case FaderCurve::Sin: {
        const float normalized = mapped_range_clamped(starting_value, target, 0.0f, 1.0f, alpha);
        float volume = fast_sin(kHalfPi * normalized);
        volume = mapped_range_clamped(0.0f, 1.0f, starting_value, target, volume);
        return max_of(0.0f, volume);
    }
    case FaderCurve::Logarithmic:
        return convert_to_linear(alpha);
    default:
        break;
    }
    return 1.0f;
}

} // namespace

void VolumeFader::init()
{
    alpha = 1.0f;
    target = 1.0f;
    active_duration = -1.0f;
    fade_duration = -1.0f;
    elapsed = 0.0f;
    curve = FaderCurve::Linear;
    starting_value = 0.0f;
}

void VolumeFader::activate()
{
    if (active_duration == 0.0f) active_duration = -1.0f;
}

void VolumeFader::deactivate()
{
    stop_fade();
    active_duration = 0.0f;
}

float VolumeFader::get_volume() const { return alpha_to_volume(alpha, curve, starting_value, target); }

float VolumeFader::get_volume_after_time(float delta_time) const
{
    delta_time = max_of(0.0f, delta_time);
    float future_alpha = alpha;
    const float duration = elapsed + delta_time;
    if (active_duration >= 0.0f && duration > active_duration) return 1.0f;
    if (duration < fade_duration) {
        const float low = alpha < target ? alpha : target;
        const float high = alpha < target ? target : alpha;
        future_alpha = alpha + ((target - alpha) * delta_time / (fade_duration - elapsed));
        future_alpha = clamp_of(future_alpha, low, high);
    }
    return alpha_to_volume(future_alpha, curve, starting_value, target);
}

float VolumeFader::get_target_volume() const
{
    switch (curve) {
    case FaderCurve::Linear:
    case FaderCurve::SCurve:
    case FaderCurve::Sin:
        return target;
    case FaderCurve::Logarithmic:
        return convert_to_linear(target);
    default:
        break;
    }
    return 1.0f;
}

void VolumeFader::set_active_duration(float duration)
{
    if (duration < 0.0f) {
        activate();
    } else {
        active_duration = duration;
        elapsed = 0.0f;
    }
}

void VolumeFader::set_volume(float volume)
{
    alpha = volume;
    elapsed = 0.0f;
    curve = FaderCurve::Linear;
    fade_duration = -1.0f;
    target = volume;
}

void VolumeFader::start_fade(float volume, float duration, FaderCurve in_curve)
{
    if (duration <= 0.0f) {
        set_volume(volume);
        return;
    }
    if (in_curve != FaderCurve::Logarithmic) {
        if (curve == FaderCurve::Logarithmic) alpha = convert_to_linear(alpha);
        target = volume;
    } else {
        const float decibel_floor = kKindaSmallNumber; // -80dB
        if (curve != FaderCurve::Logarithmic) alpha = convert_to_decibels(alpha, decibel_floor);
        target = convert_to_decibels(volume, decibel_floor);
    }
    elapsed = 0.0f;
    curve = in_curve;
    fade_duration = duration;
    starting_value = alpha;
}

void VolumeFader::stop_fade()
{
    if (curve == FaderCurve::Logarithmic) alpha = convert_to_linear(alpha);
    target = alpha;
    curve = FaderCurve::Linear;
    elapsed = active_duration;
    fade_duration = -1.0f;
}

void VolumeFader::update(float delta_time)
{
    const bool fading = is_fading();
    const bool active = is_active();
    elapsed += delta_time;
    if (!fading || !active) return;

    float low = 0.0f;
    float high = 0.0f;
    if (fade_duration < elapsed) {
        alpha = target;
        stop_fade();
        return;
    } else if (alpha < target) {
        low = alpha;
        high = target;
    } else {
        low = target;
        high = alpha;
    }
    alpha += (target - alpha) * delta_time / (fade_duration - elapsed);
    alpha = clamp_of(alpha, low, high);
    if (delta_time > kSmallNumber && is_nearly_equal(alpha, target)) stop_fade();
}

} // namespace dsp
} // namespace ag
} // namespace ages
