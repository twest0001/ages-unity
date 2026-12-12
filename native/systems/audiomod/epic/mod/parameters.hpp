// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationParameter.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Parameter classes become one POD with a kind; their lambdas become switches.
//  - Maths on libm; the dB floor is kept as SMALL_NUMBER.
#ifndef AGES_AM_EPIC_MOD_PARAMETERS_HPP
#define AGES_AM_EPIC_MOD_PARAMETERS_HPP

#include <math.h>
#include <stdint.h>

#include "ages/ages_audiomod.h"

namespace ages {
namespace am {

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float db_to_linear(float db) { return powf(10.0f, db / 20.0f); }

inline bool param_clamps(const ages_am_parameter& p) { return (p.flags & AGES_AM_PARAM_FLAG_CLAMP) != 0; }

/* Folds `b` into the accumulator `a` with the parameter's mix function. */
inline float param_mix(const ages_am_parameter& p, float a, float b)
{
    switch (p.kind) {
    case AGES_AM_PARAM_BIPOLAR: return a + (b - 0.5f);
    case AGES_AM_PARAM_LPF: return a < b ? a : b;
    case AGES_AM_PARAM_HPF: return a > b ? a : b;
    case AGES_AM_PARAM_ADDITIVE: return a + b;
    default: return a * b; /* plain, scaled, volume */
    }
}

/* Normalised value to the parameter's unit. */
inline float param_to_unit(const ages_am_parameter& p, float v)
{
    switch (p.kind) {
    case AGES_AM_PARAM_VOLUME: {
        float db = v > 0.0f ? 20.0f * log10f(v > 1.e-8f ? v : 1.e-8f) : p.unit_min;
        return clampf(db, p.unit_min, param_clamps(p) ? 0.0f : p.unit_max);
    }
    case AGES_AM_PARAM_LPF:
    case AGES_AM_PARAM_HPF: {
        if (!(v > 0.0f)) return p.unit_min;
        if (v >= 1.0f) return p.unit_max;
        float lo = logf(p.unit_min);
        float hi = logf(p.unit_max);
        if (!(lo > 1.e-8f)) lo = 1.e-8f;
        return expf(lo + (hi - lo) * v);
    }
    case AGES_AM_PARAM_BIPOLAR: {
        const float range = p.unit_max - p.unit_min;
        return range * v - 0.5f * range;
    }
    case AGES_AM_PARAM_SCALED:
    case AGES_AM_PARAM_ADDITIVE: return p.unit_min + (p.unit_max - p.unit_min) * v;
    default: return v;
    }
}

} // namespace am
} // namespace ages

#endif
