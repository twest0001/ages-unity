// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableTransform.h
//           Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableTransform.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Only the unipolar, single-value path that modulation uses; no cached tables.
//  - Custom and shared curves are piecewise linear keys (am::curve_eval).
//  - Log of a value <= 0 uses 1e-8 instead of producing -inf.
//  - The modulation transform does not clamp, as in 5.9 (FSoundModulationTransform).
#ifndef AGES_AM_EPIC_MOD_TRANSFORM_HPP
#define AGES_AM_EPIC_MOD_TRANSFORM_HPP

#include <math.h>

#include "src/am_internal.hpp"

namespace ages {
namespace am {

/* `keys` is the whole key array of the bank or motor; the range was validated. */
inline float apply_transform(const ages_am_transform& t, const ages_am_curve_key* keys, float v)
{
    constexpr float kPiF = 3.14159265358979323846f;
    switch (t.kind) {
    case AGES_AM_CURVE_LINEAR_INV: return 1.0f - v;
    case AGES_AM_CURVE_EXP: return v * powf(10.0f, t.scalar * (v - 1.0f));
    case AGES_AM_CURVE_EXP_INV: return (v - 1.0f) * powf(10.0f, -t.scalar * v) + 1.0f;
    case AGES_AM_CURVE_LOG: return t.scalar * log10f(v > 1.e-8f ? v : 1.e-8f) + 1.0f;
    case AGES_AM_CURVE_SIN: return sinf(0.5f * kPiF * v);
    case AGES_AM_CURVE_SIN_FULL: return 0.5f * sinf(2.0f * kPiF * v) + 0.5f;
    case AGES_AM_CURVE_SCURVE: return 0.5f * sinf(kPiF * v - 0.5f * kPiF) + 0.5f;
    case AGES_AM_CURVE_CUSTOM: return curve_eval(keys + t.first_key, t.key_count, v);
    default: return v;
    }
}

} // namespace am
} // namespace ages

#endif
