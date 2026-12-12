// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/AlphaBlend.cpp (FAlphaBlend::AlphaToBlendOption)
//           Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h (InvExpApprox and the Interp* eases)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_MOTION_EPIC_BLEND_EASE_HPP
#define AGES_MOTION_EPIC_BLEND_EASE_HPP

#include "ages/ages_anim_types.h"
#include "src/mathx.hpp"

namespace ages {
namespace motion {

inline float inv_exp_approx(float x)
{
    constexpr float A = 1.00746054f;  // 1 / 1! in Taylor series
    constexpr float B = 0.45053901f;  // 1 / 2! in Taylor series
    constexpr float C = 0.25724632f;  // 1 / 3! in Taylor series
    return 1.0f / (1.0f + A * x + B * x * x + C * x * x * x);
}

namespace ease_detail {

inline float ease_in_out(float a, float exponent)
{
    return a < 0.5f ? mathx::pow(a * 2.0f, exponent) * 0.5f
                    : (1.0f - mathx::pow(1.0f - (a * 2.0f - 1.0f), exponent)) * 0.5f + 0.5f;
}
inline float circ_in(float a) { return -1.0f * (dmath::sqrt(mathx::maxf(1.0f - a * a, 0.0f)) - 1.0f); }
inline float circ_out(float a)
{
    a -= 1.0f;
    return dmath::sqrt(mathx::maxf(1.0f - a * a, 0.0f));
}
inline float expo_in(float a) { return a == 0.0f ? 0.0f : mathx::pow(2.0f, 10.0f * (a - 1.0f)); }
inline float expo_out(float a) { return a == 1.0f ? 1.0f : -mathx::pow(2.0f, -10.0f * a) + 1.0f; }

}  // namespace ease_detail

// AGES_EASE_* applied to alpha. Custom curves are not part of the ABI.
inline float blend_ease(float alpha, int32_t ease)
{
    using namespace ease_detail;
    const float a = mathx::clampf(alpha, 0.0f, 1.0f);
    float v = a;
    switch (ease) {
    case AGES_EASE_SINUSOIDAL: v = (dmath::sin(a * mathx::kPi - mathx::kPi * 0.5f) + 1.0f) / 2.0f; break;
    case AGES_EASE_CUBIC:
    case AGES_EASE_HERMITE_CUBIC: v = a * a * (3.0f - 2.0f * a); break;
    case AGES_EASE_QUAD_IN_OUT: v = ease_in_out(a, 2.0f); break;
    case AGES_EASE_CUBIC_IN_OUT: v = ease_in_out(a, 3.0f); break;
    case AGES_EASE_QUARTIC_IN_OUT: v = ease_in_out(a, 4.0f); break;
    case AGES_EASE_QUINTIC_IN_OUT: v = ease_in_out(a, 5.0f); break;
    case AGES_EASE_CIRC_IN: v = circ_in(a); break;
    case AGES_EASE_CIRC_OUT: v = circ_out(a); break;
    case AGES_EASE_CIRC_IN_OUT:
        v = a < 0.5f ? circ_in(a * 2.0f) * 0.5f : circ_out(a * 2.0f - 1.0f) * 0.5f + 0.5f;
        break;
    case AGES_EASE_EXP_IN: v = expo_in(a); break;
    case AGES_EASE_EXP_OUT: v = expo_out(a); break;
    case AGES_EASE_EXP_IN_OUT:
        v = a < 0.5f ? expo_in(a * 2.0f) * 0.5f : expo_out(a * 2.0f - 1.0f) * 0.5f + 0.5f;
        break;
    default: break;  // linear
    }
    return mathx::clampf(v, 0.0f, 1.0f);
}

}  // namespace motion
}  // namespace ages

#endif
