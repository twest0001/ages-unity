// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Rendering/BurleyNormalizedSSS.cpp, SubsurfaceProfile.cpp,
//           Engine/Source/Runtime/Engine/Classes/Engine/SubsurfaceScatteringMath.h, SubsurfaceProfile.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Burley normalized diffusion: the kernels, the transmission profile and one row
 * of the profile table. UE stores the table as 16-bit unorm; ours is float with
 * the same encodings, so the ported shaders decode it unchanged. */
#include <math.h>
#include <string.h>

#include "ages/epic/ages_sslight_epic.h"

#define SSL_PI 3.14159265358979323846f
#define MAX_KERNEL 13u
#define RADIUS_SCALE 1024.0f          /* SUBSURFACE_RADIUS_SCALE */
#define TABLE_MAX_A 3.0f
#define PROFILE_RADIUS_OFFSET 0.06f
#define MAX_TRANSMISSION_DISTANCE 5.0f

static float clampf(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;
    return v > hi ? hi : v;
}

static float max3(float a, float b, float c)
{
    const float m = a > b ? a : b;
    return m > c ? m : c;
}

static float search_light_scaling(float albedo)
{
    const float d = albedo - 0.33f;
    return 3.5f + 100.0f * d * d * d * d;  /* AGES-AXIS-OK: coefficient of the scaling fit */
}

static float perpendicular_scaling(float albedo)
{
    const float d = fabsf(albedo - 0.8f);
    return 1.85f - albedo + 7.0f * d * d * d;
}

static float diffusion_profile(float radius_mm, float a, float s, float l)
{
    if (l <= 0.0f) return 0.0f;
    const float r_over_d = -(radius_mm / l) / (1.0f / s);
    const float v = (expf(r_over_d) + expf(r_over_d / 3.0f)) / ((1.0f / s) * l) * (1.0f / (8.0f * SSL_PI));
    return a * (v > 0.0f ? v : 0.0f);
}

static float transmission(float radius_mm, float a, float s, float l)
{
    if (l <= 0.0f) return 0.0f;
    return 0.25f * a * (expf(-s * radius_mm / l) + 3.0f * expf(-s * radius_mm / (3.0f * l)));
}

void ages_sslight_epic_mirrored_kernel(float (*out)[4], uint32_t count, const float surface_albedo[3],
                                       const float dmfp_mm[3], float scatter_radius_cm)
{
    float kernel[2u * MAX_KERNEL - 1u][4];
    if (count == 0u || count > MAX_KERNEL) return;
    const uint32_t total = count * 2u - 1u;

    float scaling[3];
    for (uint32_t c = 0; c < 3u; ++c) scaling[c] = search_light_scaling(surface_albedo[c]);

    const float range = total > 20u ? 3.0f : 2.0f;
    const float step = total > 1u ? 2.0f * range / (float)(total - 1u) : 0.0f;
    for (uint32_t i = 0; i < total; ++i) {
        const float o = -range + (float)i * step;
        const float sign = o < 0.0f ? -1.0f : 1.0f;
        kernel[i][3] = range * sign * (o * o) / (range * range);
    }
    kernel[total / 2u][3] = 0.0f;

    const float space_scale = scatter_radius_cm * 10.0f;
    for (uint32_t i = 0; i < total; ++i) {
        const float w0 = i > 0u ? fabsf(kernel[i][3] - kernel[i - 1u][3]) : 0.0f;
        const float w1 = i + 1u < total ? fabsf(kernel[i][3] - kernel[i + 1u][3]) : 0.0f;
        const float area = (w0 + w1) / 2.0f;
        const float r = fabsf(kernel[i][3]) * space_scale;
        for (uint32_t c = 0; c < 3u; ++c)
            kernel[i][c] = area * diffusion_profile(r, surface_albedo[c], scaling[c], dmfp_mm[c]);
    }

    /* Offsets doubled to match the radius the shader expects. */
    for (uint32_t i = 0; i < total; ++i) kernel[i][3] *= 2.0f;

    /* Offset 0 comes first. */
    float centre[4];
    memcpy(centre, kernel[total / 2u], sizeof(centre));
    for (uint32_t i = total / 2u; i > 0u; --i) memcpy(kernel[i], kernel[i - 1u], sizeof(centre));
    memcpy(kernel[0], centre, sizeof(centre));

    for (uint32_t c = 0; c < 3u; ++c) {
        float sum = 0.0f;
        for (uint32_t i = 0; i < total; ++i) sum += kernel[i][c];
        if (sum > 0.0f) {
            for (uint32_t i = 0; i < total; ++i) kernel[i][c] /= sum;
        } else {
            kernel[0][c] = 1.0f; /* no scattering in this channel */
        }
    }

    /* The centre and the positive half. */
    memcpy(out[0], kernel[0], sizeof(centre));
    for (uint32_t i = 0; i + 1u < count; ++i) memcpy(out[i + 1u], kernel[count + i], sizeof(centre));
}

static void transmission_samples(float (*out)[4], const ages_sslight_profile_desc* p,
                                 const float albedo[3], const float dmfp_mm[3])
{
    const float unit_scale = p->world_unit_scale / 0.1f;
    const float inv_unit_scale = 1.0f / unit_scale;
    const float inv_size = 1.0f / 32.0f;
    const float tint[3] = {p->transmission_tint.x, p->transmission_tint.y, p->transmission_tint.z};

    for (uint32_t i = 0; i < 32u; ++i) {
        const float distance_mm = (float)i * inv_size * (MAX_TRANSMISSION_DISTANCE * 10.0f) * inv_unit_scale;
        const float offset_mm = (PROFILE_RADIUS_OFFSET * 10.0f) * inv_unit_scale;
        for (uint32_t c = 0; c < 3u; ++c)
            out[i][c] = transmission(distance_mm + offset_mm, 1.0f, search_light_scaling(albedo[c]), dmfp_mm[c]) *
                        clampf(tint[c], 0.009f, 1.0f);
        out[i][3] = expf(-distance_mm * p->extinction_scale);
    }
    /* The last sample is black so nothing thicker than the range scatters. */
    out[31][0] = out[31][1] = out[31][2] = 0.0f;
    out[31][3] = 1.0f;
}

/* Clamped albedo and diffuse mean free path (mm) of a profile. */
static void albedo_and_dmfp(const ages_sslight_profile_desc* p, float albedo[3], float dmfp_mm[3])
{
    const float a[3] = {p->surface_albedo.x, p->surface_albedo.y, p->surface_albedo.z};
    const float m[3] = {p->mean_free_path_color.x, p->mean_free_path_color.y, p->mean_free_path_color.z};
    for (uint32_t c = 0; c < 3u; ++c) {
        albedo[c] = clampf(a[c], 0.009f, 1.0f);
        float distance = clampf(m[c], 0.009f, 1.0f) * p->mean_free_path_distance_cm;
        if (p->flags & AGES_SSLIGHT_PROFILE_MEAN_FREE_PATH)
            distance *= search_light_scaling(albedo[c]) / (perpendicular_scaling(albedo[c]) * 0.6f);
        dmfp_mm[c] = distance * 10.0f;
    }
}

void ages_sslight_epic_transmission_profile(float (*out)[4], const ages_sslight_profile_desc* profile)
{
    float albedo[3], dmfp_mm[3];
    albedo_and_dmfp(profile, albedo, dmfp_mm);
    transmission_samples(out, profile, albedo, dmfp_mm);
}

static void set4(float row[4], float x, float y, float z, float w)
{
    row[0] = x;
    row[1] = y;
    row[2] = z;
    row[3] = w;
}

void ages_sslight_epic_profile_row(const ages_sslight_profile_desc* p, float (*row)[4])
{
    float albedo[3], dmfp_mm[3];
    albedo_and_dmfp(p, albedo, dmfp_mm);
    memset(row, 0, AGES_SSLIGHT_PROFILE_ROW_TEXELS * sizeof(row[0]));

    set4(row[AGES_SSLIGHT_ROW_TINT_SCALE], clampf(p->tint.x, 0.0f, 1.0f), clampf(p->tint.y, 0.0f, 1.0f),
         clampf(p->tint.z, 0.0f, 1.0f), p->world_unit_scale * 0.02f);

    /* The alpha channel holds the channel with the largest mean free path. */
    float by_mfp[3];
    for (uint32_t c = 0; c < 3u; ++c)
        by_mfp[c] = dmfp_mm[c] * (perpendicular_scaling(albedo[c]) / search_light_scaling(albedo[c])) * 0.6f;
    const float biggest = max3(by_mfp[0], by_mfp[1], by_mfp[2]);
    const uint32_t k = by_mfp[0] == biggest ? 0u : (by_mfp[1] == biggest ? 1u : 2u);
    set4(row[AGES_SSLIGHT_ROW_SURFACE_ALBEDO], albedo[0], albedo[1], albedo[2], albedo[k]);

    float dmfp[4] = {dmfp_mm[0], dmfp_mm[1], dmfp_mm[2], dmfp_mm[k]};
    for (uint32_t c = 0; c < 3u; ++c) dmfp_mm[c] = clampf(dmfp_mm[c], 0.0f, 500.0f);
    for (uint32_t c = 0; c < 4u; ++c) row[AGES_SSLIGHT_ROW_MEAN_FREE_PATH][c] = clampf(dmfp[c], 0.0f, 500.0f) * 0.002f;

    set4(row[AGES_SSLIGHT_ROW_BOUNDARY_BLEED], p->boundary_color_bleed.x, p->boundary_color_bleed.y,
         p->boundary_color_bleed.z, (p->flags & AGES_SSLIGHT_PROFILE_BURLEY) ? 0.0f : 1.0f);

    const float average = p->roughness0 * (1.0f - p->lobe_mix) + p->roughness1 * p->lobe_mix;
    set4(row[AGES_SSLIGHT_ROW_DUAL_SPECULAR], clampf(p->roughness0 / 2.0f, 0.0f, 1.0f),
         clampf(p->roughness1 / 2.0f, 0.0f, 1.0f), p->lobe_mix, clampf(average / 2.0f, 0.0f, 1.0f));

    set4(row[AGES_SSLIGHT_ROW_TRANSMISSION], p->extinction_scale * 0.01f, p->normal_scale,
         (p->scattering_distribution + 1.0f) * 0.5f, 1.0f / p->ior);

    float radius = max3(dmfp_mm[0], dmfp_mm[1], dmfp_mm[2]) * 0.1f;
    if (radius < 0.1f) radius = 0.1f;
    ages_sslight_epic_mirrored_kernel(&row[AGES_SSLIGHT_ROW_KERNEL0], 13u, albedo, dmfp_mm, radius);
    ages_sslight_epic_mirrored_kernel(&row[AGES_SSLIGHT_ROW_KERNEL1], 9u, albedo, dmfp_mm, radius);
    ages_sslight_epic_mirrored_kernel(&row[AGES_SSLIGHT_ROW_KERNEL2], 6u, albedo, dmfp_mm, radius);

    transmission_samples(&row[AGES_SSLIGHT_ROW_TRANSMISSION_PROFILE], p, albedo, dmfp_mm);

    radius *= p->world_unit_scale * 10.0f;
    for (uint32_t i = AGES_SSLIGHT_ROW_KERNEL0; i < AGES_SSLIGHT_ROW_TRANSMISSION_PROFILE; ++i)
        row[i][3] *= (1.0f / TABLE_MAX_A) * (radius / RADIUS_SCALE);
}
