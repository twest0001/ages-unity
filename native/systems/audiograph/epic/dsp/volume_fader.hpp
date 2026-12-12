// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/VolumeFader.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A plain struct set up by init() (the 5.9 constructor).
//  - StartingValue, uninitialised in 5.9, starts at 0.
//  - Math through dsp_math.hpp / amath.
#ifndef AGES_AG_EPIC_DSP_VOLUME_FADER_HPP
#define AGES_AG_EPIC_DSP_VOLUME_FADER_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

enum class FaderCurve : int32_t { Linear, Logarithmic, SCurve, Sin, Count };

struct VolumeFader {
    float alpha;
    float target;
    float active_duration;
    float fade_duration;
    float elapsed;
    FaderCurve curve;
    float starting_value;

    void init();
    void activate();
    void deactivate();
    float get_active_duration() const { return active_duration; }
    float get_volume() const;
    float get_volume_after_time(float delta_time) const;
    float get_fade_duration() const { return fade_duration; }
    float get_target_volume() const;
    bool is_active() const { return elapsed < active_duration || active_duration < 0.0f; }
    bool is_fading() const { return elapsed < fade_duration; }
    bool is_fading_in() const { return is_fading() && target > alpha; }
    bool is_fading_out() const { return is_fading() && target < alpha; }
    void set_active_duration(float duration);
    void set_volume(float volume);
    void start_fade(float volume, float duration, FaderCurve in_curve);
    void stop_fade();
    void update(float delta_time);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
