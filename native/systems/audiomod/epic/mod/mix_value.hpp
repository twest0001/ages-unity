// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Public/SoundModulationValue.h
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationValue.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A POD that is stored in the state blob; init() replaces the constructor and member defaults.
#ifndef AGES_AM_EPIC_MOD_MIX_VALUE_HPP
#define AGES_AM_EPIC_MOD_MIX_VALUE_HPP

#include <math.h>
#include <stdint.h>

namespace ages {
namespace am {

constexpr int32_t kFadeAttack = 0;
constexpr int32_t kFadeRelease = 1;
constexpr int32_t kFadeOverride = 2;

inline bool nearly_equal(float a, float b) { return fabsf(a - b) <= 1.e-8f; }

struct MixValue {
    float target;
    float attack_time;
    float release_time;
    float lerp_time;
    float value;
    float last_target;
    float delta;
    int32_t fade;

    void init(float start, float in_target, float attack, float release)
    {
        target = in_target;
        attack_time = attack;
        release_time = release;
        lerp_time = -1.0f;
        value = start;
        last_target = -1.0f;
        delta = 0.0f;
        fade = kFadeAttack;
    }

    void set_active_fade(int32_t in_fade, float fade_time = -1.0f)
    {
        if (fade != kFadeOverride && in_fade == fade) return;
        fade = in_fade;
        if (fade == kFadeAttack) {
            if (fade_time > 0.0f) attack_time = fade_time;
            lerp_time = attack_time;
        } else if (fade == kFadeRelease) {
            if (fade_time > 0.0f) release_time = fade_time;
            lerp_time = release_time;
        } else {
            if (fade_time >= 0.0f)
                lerp_time = fade_time;
            else if (lerp_time < 0.0f)
                lerp_time = attack_time >= 0.0f ? attack_time : 0.0f;
        }
        update_delta();
    }

    float current() const { return lerp_time > 0.0f ? value : target; }

    void update(double elapsed)
    {
        if (!nearly_equal(last_target, target)) update_delta();
        if (value < target) {
            value = static_cast<float>(value + delta * elapsed);
            if (value > target) value = target;
        } else if (value > target) {
            value = static_cast<float>(value - delta * elapsed);
            if (value < target) value = target;
        }
    }

    void update_delta()
    {
        if (lerp_time < 0.0f) lerp_time = fade == kFadeAttack && attack_time >= 0.0f ? attack_time : 0.0f;
        if (lerp_time > 0.0f) {
            delta = fabsf(value - target) / lerp_time;
        } else {
            delta = 0.0f;
            value = target;
        }
        last_target = target;
    }
};
static_assert(sizeof(MixValue) == 32, "state layout");

} // namespace am
} // namespace ages

#endif
