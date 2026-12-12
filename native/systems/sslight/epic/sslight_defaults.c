// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Scene.cpp, Classes/Engine/Scene.h, Classes/Engine/SubsurfaceProfile.h;
//           console variable defaults from PostProcessAmbientOcclusion.cpp, Shadows/ScreenSpaceShadows.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* UE defaults and clamps, cm converted to m. shadow_length (UE: off until set on
 * a light) and ssr_temporal_weight are AGES choices. */
#include <string.h>

#include "ages/epic/ages_sslight_epic.h"

static float clampf(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;
    return v > hi ? hi : v;
}

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    if (v < lo) return lo;
    return v > hi ? hi : v;
}

static ages_vec3 vec3(float x, float y, float z)
{
    const ages_vec3 v = {x, y, z};
    return v;
}

static ages_vec3 clamp_color(ages_vec3 v)
{
    return vec3(clampf(v.x, 0.0f, 1.0f), clampf(v.y, 0.0f, 1.0f), clampf(v.z, 0.0f, 1.0f));
}

void ages_sslight_epic_default_settings(int32_t preset, ages_sslight_settings* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SSLIGHT_SETTINGS_VERSION;
    out->effects = AGES_SSLIGHT_EFFECT_AO;

    out->ao_intensity = 0.5f;
    out->ao_radius_m = 2.0f;
    out->ao_power = 2.0f;
    out->ao_bias_m = 0.03f;
    out->ao_quality = 50.0f;
    out->ao_fade_distance_m = 80.0f;
    out->ao_fade_radius_m = 50.0f;
    out->ao_temporal_weight = 0.1f;
    out->ao_thickness_blend = 0.5f;
    out->ao_falloff_end_m = 2.0f;
    out->ao_falloff_start_ratio = 0.5f;
    out->ao_num_angles = 2;
    out->ao_tap_level = 2;
    out->ao_filter_width = 5;
    out->ao_flags = AGES_SSLIGHT_AO_SPATIAL | AGES_SSLIGHT_AO_TEMPORAL | AGES_SSLIGHT_AO_DEPTH_UPSAMPLE;

    out->shadow_length = 0.05f;
    out->shadow_casting_intensity = 1.0f;
    out->shadow_non_casting_intensity = 0.0f;
    out->shadow_surface_thickness = 0.005f;
    out->shadow_bilinear_threshold = 0.02f;
    out->shadow_contrast = 4.0f;
    out->shadow_fade_start_m = 16.0f;
    out->shadow_fade_length_m = 8.0f;
    out->shadow_intensity_mode = AGES_SSLIGHT_SHADOW_INTENSITY_FORCE_CASTING;
    out->shadow_ray_steps = 8;
    out->shadow_flags = AGES_SSLIGHT_SHADOW_BEND;

    out->ssr_quality = 2;
    out->ssr_intensity = 1.0f;
    out->ssr_max_roughness = 0.6f;
    out->ssr_temporal_weight = 0.1f;
    out->ssr_flags = AGES_SSLIGHT_SSR_TEMPORAL;

    out->sss_scale = 1.0f;
    out->sss_kernel = 0;
    out->sss_flags = AGES_SSLIGHT_SSS_HALF_RES | AGES_SSLIGHT_SSS_TRANSMISSION;

    if (preset == AGES_SSLIGHT_PRESET_LOW) {
        out->ao_tap_level = 0;
        out->ao_flags |= AGES_SSLIGHT_AO_HALF_RES;
        out->ssr_quality = 1;
        out->sss_kernel = 2;
    } else if (preset == AGES_SSLIGHT_PRESET_MEDIUM) {
        out->ao_tap_level = 1;
        out->ao_flags |= AGES_SSLIGHT_AO_HALF_RES;
        out->sss_kernel = 1;
    } else if (preset == AGES_SSLIGHT_PRESET_ULTRA) {
        out->ao_tap_level = 3;
        out->ao_num_angles = 4;
        out->ssr_quality = 4;
        out->sss_flags &= ~AGES_SSLIGHT_SSS_HALF_RES;
    }
}

void ages_sslight_epic_default_profile(ages_sslight_profile_desc* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SSLIGHT_PROFILE_VERSION;
    out->surface_albedo = vec3(0.91058f, 0.338275f, 0.2718f);
    out->mean_free_path_color = vec3(1.0f, 0.1983f / 2.229f, 0.1607f / 2.229f);
    out->mean_free_path_distance_cm = 1.2f * 2.229f;
    out->world_unit_scale = 0.1f;
    out->scatter_radius_cm = 1.2f;
    out->tint = vec3(1.0f, 1.0f, 1.0f);  /* AGES-AXIS-OK: colour */
    out->subsurface_color = vec3(0.48f, 0.41f, 0.28f);
    out->falloff_color = vec3(1.0f, 0.37f, 0.3f);
    out->boundary_color_bleed = vec3(1.0f, 1.0f, 1.0f);  /* AGES-AXIS-OK: colour */
    out->transmission_tint = vec3(1.0f, 1.0f, 1.0f);  /* AGES-AXIS-OK: colour */
    out->extinction_scale = 1.0f;
    out->normal_scale = 0.08f;
    out->scattering_distribution = 0.93f;
    out->ior = 1.55f;
    out->roughness0 = 0.75f;
    out->roughness1 = 1.30f;
    out->lobe_mix = 0.85f;
    /* Without MEAN_FREE_PATH, colour x distance is the diffuse mean free path,
     * which is what a new UE profile resolves to. */
    out->flags = AGES_SSLIGHT_PROFILE_BURLEY;
}

void ages_sslight_epic_clamp_settings(ages_sslight_settings* io)
{
    io->effects &= AGES_SSLIGHT_EFFECT_AO | AGES_SSLIGHT_EFFECT_SHADOWS | AGES_SSLIGHT_EFFECT_SSR |
                   AGES_SSLIGHT_EFFECT_SSS;
    io->ao_intensity = clampf(io->ao_intensity, 0.0f, 1.0f);
    io->ao_radius_m = clampf(io->ao_radius_m, 0.001f, 50.0f);
    io->ao_power = clampf(io->ao_power, 0.1f, 8.0f);
    io->ao_bias_m = clampf(io->ao_bias_m, 0.0f, 0.1f);
    io->ao_quality = clampf(io->ao_quality, 0.0f, 100.0f);  /* AGES-AXIS-OK: quality range */
    io->ao_fade_distance_m = clampf(io->ao_fade_distance_m, 0.0f, 200.0f);
    io->ao_fade_radius_m = clampf(io->ao_fade_radius_m, 0.01f, 200.0f);
    io->ao_temporal_weight = clampf(io->ao_temporal_weight, 0.01f, 1.0f);
    io->ao_thickness_blend = clampf(io->ao_thickness_blend, 0.0f, 1.0f);
    io->ao_falloff_end_m = clampf(io->ao_falloff_end_m, 0.01f, 100.0f);  /* AGES-AXIS-OK: range in metres */
    io->ao_falloff_start_ratio = clampf(io->ao_falloff_start_ratio, 0.0f, 0.999f);
    io->ao_num_angles = clampi(io->ao_num_angles, 1, 16);
    io->ao_tap_level = clampi(io->ao_tap_level, 0, 4);
    io->ao_filter_width = clampi(io->ao_filter_width, 4, 5);
    io->shadow_length = clampf(io->shadow_length, 0.0f, 100.0f);  /* AGES-AXIS-OK: setting range */
    io->shadow_casting_intensity = clampf(io->shadow_casting_intensity, 0.0f, 1.0f);
    io->shadow_non_casting_intensity = clampf(io->shadow_non_casting_intensity, 0.0f, 1.0f);
    io->shadow_surface_thickness = clampf(io->shadow_surface_thickness, 0.0001f, 1.0f);
    io->shadow_bilinear_threshold = clampf(io->shadow_bilinear_threshold, 0.0f, 1.0f);
    io->shadow_contrast = clampf(io->shadow_contrast, 1.0f, 64.0f);
    io->shadow_fade_start_m = clampf(io->shadow_fade_start_m, 0.0f, 100000.0f);
    io->shadow_fade_length_m = clampf(io->shadow_fade_length_m, 0.01f, 100000.0f);
    io->shadow_intensity_mode = clampi(io->shadow_intensity_mode, AGES_SSLIGHT_SHADOW_INTENSITY_BY_DEPTH,
                                       AGES_SSLIGHT_SHADOW_INTENSITY_FORCE_CASTING);
    io->shadow_ray_steps = clampi(io->shadow_ray_steps, 1, 64);
    io->ssr_quality = clampi(io->ssr_quality, 1, 4);
    io->ssr_intensity = clampf(io->ssr_intensity, 0.0f, 1.0f);
    io->ssr_max_roughness = clampf(io->ssr_max_roughness, 0.01f, 1.0f);
    io->ssr_temporal_weight = clampf(io->ssr_temporal_weight, 0.01f, 1.0f);
    io->sss_scale = clampf(io->sss_scale, 0.0f, 100.0f);  /* AGES-AXIS-OK: setting range */
    io->sss_kernel = clampi(io->sss_kernel, 0, 2);
}

void ages_sslight_epic_clamp_profile(ages_sslight_profile_desc* io)
{
    io->surface_albedo = clamp_color(io->surface_albedo);
    io->mean_free_path_color = clamp_color(io->mean_free_path_color);
    io->tint = clamp_color(io->tint);
    io->subsurface_color = clamp_color(io->subsurface_color);
    io->falloff_color = clamp_color(io->falloff_color);
    io->boundary_color_bleed = clamp_color(io->boundary_color_bleed);
    io->transmission_tint = clamp_color(io->transmission_tint);
    /* ClampMin / ClampMax of SubsurfaceProfile.h. */
    io->mean_free_path_distance_cm = clampf(io->mean_free_path_distance_cm, 0.1f, 50.0f);
    io->world_unit_scale = clampf(io->world_unit_scale, 0.1f, 50.0f);
    io->scatter_radius_cm = clampf(io->scatter_radius_cm, 0.1f, 1000.0f);
    io->extinction_scale = clampf(io->extinction_scale, 0.01f, 100.0f);  /* AGES-AXIS-OK: setting range */
    io->normal_scale = clampf(io->normal_scale, 0.01f, 1.0f);
    io->scattering_distribution = clampf(io->scattering_distribution, 0.01f, 1.0f);
    io->ior = clampf(io->ior, 1.0f, 3.0f);
    io->roughness0 = clampf(io->roughness0, 0.5f, 2.0f);
    io->roughness1 = clampf(io->roughness1, 0.5f, 2.0f);
    io->lobe_mix = clampf(io->lobe_mix, 0.1f, 0.9f);
    io->flags &= AGES_SSLIGHT_PROFILE_BURLEY | AGES_SSLIGHT_PROFILE_MEAN_FREE_PATH;
}
