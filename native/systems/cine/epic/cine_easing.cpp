// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Generators/MovieSceneEasingCurves.cpp,
//   Engine/Source/Runtime/MovieScene/Private/MovieSceneSection.cpp (UMovieSceneSection::EvaluateEasing)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: the built-in functions only, selected by the AGES curve codes.
// The smoothstep "Cubic" shapes and custom curve assets are not provided.

#include "ages/epic/ages_cine_epic.h"

#include <math.h>

namespace {

const float kPi = 3.14159265358979323846f;

float sin_out(float t) { return sinf(.5f * kPi * t); }
float sin_in(float t) { return 1.f - sin_out(1.f - t); }
float pow_in(float t, float power) { return powf(t, power); }
float pow_out(float t, float power) { return 1.f - powf(1.f - t, power); }
float exp_in(float t) { return powf(2.f, 10 * (t - 1.f)); }
float exp_out(float t) { return 1.f - exp_in(1.f - t); }
float circ_in(float t) { return 1.f - sqrtf(1 - t * t); }
float circ_out(float t) { return 1.f - circ_in(1.f - t); }

float ease_in_shape(int32_t family, float t)
{
    switch (family) {
    case AGES_CINE_EASE_SIN: return sin_in(t);
    case AGES_CINE_EASE_QUAD: return pow_in(t, 2);
    case AGES_CINE_EASE_CUBIC: return pow_in(t, 3);
    case AGES_CINE_EASE_QUART: return pow_in(t, 4);
    case AGES_CINE_EASE_QUINT: return pow_in(t, 5);
    case AGES_CINE_EASE_EXPO: return exp_in(t);
    default: return circ_in(t);
    }
}

float ease_out_shape(int32_t family, float t)
{
    switch (family) {
    case AGES_CINE_EASE_SIN: return sin_out(t);
    case AGES_CINE_EASE_QUAD: return pow_out(t, 2);
    case AGES_CINE_EASE_CUBIC: return pow_out(t, 3);
    case AGES_CINE_EASE_QUART: return pow_out(t, 4);
    case AGES_CINE_EASE_QUINT: return pow_out(t, 5);
    case AGES_CINE_EASE_EXPO: return exp_out(t);
    default: return circ_out(t);
    }
}

float evaluate(int32_t curve, float t)
{
    if (curve <= AGES_CINE_EASE_LINEAR || curve >= AGES_CINE_EASE_COUNT) return t;
    const int32_t shape = (curve - AGES_CINE_EASE_SIN) % 3;
    const int32_t family = curve - shape;
    if (shape == AGES_CINE_EASE_IN) return ease_in_shape(family, t);
    if (shape == AGES_CINE_EASE_OUT) return ease_out_shape(family, t);
    const float in_time = t * 2.f;
    const float out_time = (t - .5f) * 2.f;
    return in_time < 1.f ? .5f * ease_in_shape(family, in_time) : .5f + .5f * ease_out_shape(family, out_time);
}

} // namespace

extern "C" double ages_cine_epic_ease(int32_t curve, double t)
{
    const double clamped = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    return evaluate(curve, static_cast<float>(clamped));
}

extern "C" float ages_cine_epic_section_ease(const ages_cine_section_desc* section, double time)
{
    float ease_in = 1.f;
    float ease_out = 1.f;

    if (!(section->flags & AGES_CINE_SECTION_NO_START) && section->ease_in_ticks > 0) {
        const double x = (time - section->start_tick) / section->ease_in_ticks;
        if (x < 0.0) ease_in = 0.f;
        else if (x > 1.0) ease_in = 1.f;
        else ease_in = evaluate(section->ease_in_curve, static_cast<float>(x));
    }
    if (!(section->flags & AGES_CINE_SECTION_NO_END) && section->ease_out_ticks > 0) {
        const double x = (time - section->end_tick + section->ease_out_ticks) / section->ease_out_ticks;
        if (x < 0.0) ease_out = 1.f;
        else if (x > 1.0) ease_out = 0.f;
        else ease_out = 1.f - evaluate(section->ease_out_curve, static_cast<float>(x));
    }
    return ease_in * ease_out;
}
