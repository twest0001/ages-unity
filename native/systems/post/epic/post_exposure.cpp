// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessEyeAdaptation.cpp
//           (LuminanceMaxFromLensAttenuation, CalculateManualAutoExposure,
//           GetEyeAdaptationScalarParameters),
//           Engine/Shaders/Private/PostProcessHistogramCommon.ush (CalculateLogLocalExposure)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: no console variables (their defaults are constants here), extended
// luminance range always on, no compensation curve, plain arithmetic in place
// of engine types. Lines marked "ours" guard divisions. Not compiled yet.

#include "epic/post_epic.hpp"

#include "post/post_core.h"

#include <math.h>

namespace post_epic {
namespace {

constexpr float kMiddleGrey = 0.18f;
constexpr float kBlackHistogramBucketInfluence = 0.0f; // r.EyeAdaptation.BlackHistogramBucketInfluence
constexpr float kExponentialTransitionDistance = 1.5f; // r.EyeAdaptation.ExponentialTransitionDistance
// 0.78 (ISO 12232) / r.EyeAdaptation.LensAttenuation (0.78) = 1.
constexpr float kLuminanceMax = 1.0f;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float ev100_to_luminance(float ev100) { return kLuminanceMax * exp2f(ev100); }
float ev100_to_log2(float ev100) { return ev100 + log2f(kLuminanceMax); }

float manual_white_point(const ages_post_exposure_settings& e, const ages_post_dof_settings& camera)
{
    const float ev100 = e.apply_physical_camera != 0u
                            ? post_core_camera_ev100(camera.fstop, e.shutter_speed, e.iso)
                            : 0.0f;
    return ev100_to_luminance(ev100);
}

float smoothstep(float a, float b, float x)
{
    const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// The shader divides by (1 - strength) and relies on +inf giving 0.
float threshold_weight(float threshold, float strength, float x)
{
    if (!(strength < 1.0f)) return 0.0f; // ours
    return smoothstep(threshold, threshold + 1.0f / (1.0f - strength), x);
}

} // namespace

float manual_exposure(const ages_post_exposure_settings& e, const ages_post_dof_settings& camera)
{
    return exp2f(e.bias_ev) / manual_white_point(e, camera);
}

void exposure_constants(const ages_post_exposure_settings& e, const ages_post_dof_settings& camera,
                        bool camera_cut, ages_post_gpu_exposure* out)
{
    const bool manual = e.method == AGES_POST_EXPOSURE_MANUAL;

    const float high_percent = clampf(e.high_percent, 1.0f, 99.0f) * 0.01f;
    float low_percent = clampf(e.low_percent, 1.0f, 99.0f) * 0.01f;
    if (low_percent > high_percent) low_percent = high_percent;

    const float log_max = ev100_to_log2(e.histogram_max_ev100);
    float log_min = ev100_to_log2(e.histogram_min_ev100);
    if (log_min > log_max - 1.0f) log_min = log_max - 1.0f;

    float min_white = manual ? manual_white_point(e, camera) : ev100_to_luminance(e.min_ev100);
    const float max_white = manual ? min_white : ev100_to_luminance(e.max_ev100);
    if (min_white > max_white) min_white = max_white;

    const float scale = 1.0f / (log_max - log_min);

    const float speed_up = e.speed_up > 0.001f ? e.speed_up : 0.001f;       // ours: exp2 below is never 1
    const float speed_down = e.speed_down > 0.001f ? e.speed_down : 0.001f; // ours
    const float frame_eps = 1.0f / 60.0f;
    const float m_up = frame_eps / ((1.0f - exp2f(-frame_eps * speed_up)) *
                                    (kExponentialTransitionDistance / speed_up));
    const float m_down = frame_eps / ((1.0f - exp2f(-frame_eps * speed_down)) *
                                      (kExponentialTransitionDistance / speed_down));

    const bool valid_range = e.min_ev100 < e.max_ev100;
    const bool valid_speeds = e.speed_up >= 0.0f && e.speed_down >= 0.0f;
    const bool force = camera_cut || manual || !valid_range || !valid_speeds;

    out->histogram = ages_post_f4{scale, -log_min * scale, exp2f(log_min), kBlackHistogramBucketInfluence};
    out->percent = ages_post_f4{low_percent, high_percent, min_white * kMiddleGrey, max_white * kMiddleGrey};
    out->adaptation = ages_post_f4{e.speed_up, e.speed_down, m_up, m_down};
    out->apply = ages_post_f4{exp2f(e.bias_ev), manual ? 1.0f : kMiddleGrey, force ? 1.0f : 0.0f,
                              kExponentialTransitionDistance};
}

float log_local_exposure(const ages_post_local_exposure_settings& l, float log_lum, float base_log_lum,
                         float log_middle_grey)
{
    const float detail = log_lum - base_log_lum;
    float centered = base_log_lum - log_middle_grey;
    const float contrast = centered > 0.0f ? l.highlight_contrast : l.shadow_contrast;

    float m = 0.0f, t = 0.0f;
    if (centered > 0.0f) {
        m = fmaxf(0.0f, centered - l.highlight_threshold);
        t = threshold_weight(l.highlight_threshold, l.highlight_threshold_strength, fabsf(centered));
    } else {
        m = fminf(0.0f, centered + l.shadow_threshold);
        t = threshold_weight(l.shadow_threshold, l.shadow_threshold_strength, fabsf(centered));
    }
    const float offset = (centered - m) * (1.0f - t);
    centered -= offset;

    const float local = log_middle_grey + offset + centered * contrast + detail * l.detail_strength;
    return local - log_lum;
}

} // namespace post_epic
