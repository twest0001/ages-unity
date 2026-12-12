// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Landscape/Private/LandscapeRender.cpp (LOD screen ratios, ComputeLODFromScreenSize); Engine/Source/Runtime/Engine/Private/SceneManagement.cpp (ComputeBoundsScreenRadiusSquared)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_terrain_epic.h"

namespace {

float at_least(float v, float lo) { return v > lo ? v : lo; }

// Natural logarithm of a positive finite float. Written out so that both
// platforms give the same bits (no libm).
float log_positive(float x)
{
    union { float f; uint32_t u; } bits = {x};
    int32_t exponent = int32_t(bits.u >> 23) - 127;
    bits.u = (bits.u & 0x007FFFFFu) | 0x3F800000u; // mantissa in [1, 2)
    float m = bits.f;
    if (m > 1.41421356f) {
        m *= 0.5f;
        ++exponent;
    }
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float series = t * (2.0f + t2 * (0.666666667f + t2 * (0.4f + t2 * (0.285714286f + t2 * 0.222222222f))));
    return series + float(exponent) * 0.693147181f;
}

} // namespace

void ages_terrain_epic_lod_init(const ages_terrain_lod_settings* settings, uint32_t lod_count, ages_terrain_epic_lod* out)
{
    const int32_t max_lod = lod_count > 0 ? int32_t(lod_count) - 1 : 0;
    int32_t last = max_lod;
    if (settings->max_lod >= 0 && settings->max_lod < last) last = settings->max_lod;

    float divider = at_least(settings->lod0_distribution, 1.01f);
    float current = settings->lod0_screen_size;
    out->lod0_screen_size_sq = current * current;
    current /= divider;
    out->lod1_screen_size_sq = current * current;
    divider = at_least(settings->lod_distribution, 1.01f);
    out->one_plus_distribution_sq = divider * divider;

    float last_sq = out->lod0_screen_size_sq;
    for (int32_t lod = 1; lod <= last; ++lod) {
        last_sq = current * current;
        current /= divider;
    }
    out->last_lod = last;
    out->last_lod_screen_size_sq = last_sq;
    out->forced_lod = settings->forced_lod < 0 ? -1 : (settings->forced_lod > last ? last : settings->forced_lod);
}

float ages_terrain_epic_screen_radius_sq(float radius, float distance_sq, float screen_multiple, float min_distance_sq)
{
    const float projected = screen_multiple * radius;
    return projected * projected / at_least(distance_sq, min_distance_sq);
}

float ages_terrain_epic_lod_from_screen_size(const ages_terrain_epic_lod* lod, float screen_size_sq)
{
    if (!(screen_size_sq > lod->last_lod_screen_size_sq)) return float(lod->last_lod);
    if (screen_size_sq > lod->lod1_screen_size_sq) {
        const float clamped = screen_size_sq < lod->lod0_screen_size_sq ? screen_size_sq : lod->lod0_screen_size_sq;
        return (lod->lod0_screen_size_sq - clamped) / (lod->lod0_screen_size_sq - lod->lod1_screen_size_sq);
    }
    // No longer a linear fraction.
    return 1.0f + log_positive(lod->lod1_screen_size_sq / screen_size_sq) / log_positive(lod->one_plus_distribution_sq);
}
