// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Source/HairStrandsCore/Private/GroomBuilder.cpp (FHairStrandsDecimation), Shaders/Private/NiagaraDataInterfaceHairStrandsTemplate.ush (SmoothNodePosition), Engine/Source/Runtime/Core/Public/Math/RandomStream.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Curve smoothing, area-metric point decimation and the curve shuffle.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

namespace {

using namespace ages::dmath;

// FRandomStream: a linear congruential step, the high bits as a float in [0, 1).
struct RandomStream {
    uint32_t seed;
    int32_t range(int32_t lo, int32_t hi)
    {
        const int32_t n = hi - lo + 1;
        seed = seed * 196314165u + 907633515u;
        const uint32_t bits = 0x3F800000u | (seed >> 9);
        float f;
        __builtin_memcpy(&f, &bits, sizeof(f));
        return lo + (n > 0 ? (int32_t)((f - 1.0f) * (float)n) : 0);
    }
};

} // namespace

extern "C" void ages_hair_epic_smooth_curve(ages_vec3* points, uint32_t count, float filter)
{
    if (count < 3u) return;
    const float beta = filter;
    const float g1 = 2.0f * (1.0f - beta);
    const float g2 = -(1.0f - beta) * (1.0f - beta);
    const float g3 = beta * beta;
    ages_vec3 original = points[0];
    ages_vec3 dir1 = sub(points[1], points[0]);
    ages_vec3 dir2 = dir1;
    for (uint32_t i = 0u; i + 1u < count; ++i) {
        const ages_vec3 next = points[i + 1u]; // still the input value
        const ages_vec3 dir3 = sub(next, original);
        const ages_vec3 dir = add(add(scale(dir1, g1), scale(dir2, g2)), scale(dir3, g3));
        original = next;
        points[i + 1u] = add(points[i], dir);
        dir2 = dir1;
        dir1 = dir;
    }
}

extern "C" void ages_hair_epic_decimate_curve(const ages_vec3* points, uint32_t count, uint32_t out_count,
                                              uint32_t* out_indices, float* scratch_area, uint32_t* scratch_links)
{
    (void)scratch_area; // the original rescans the areas after every removal
    uint32_t* kept = scratch_links;
    for (uint32_t i = 0u; i < count; ++i) kept[i] = i;
    uint32_t n = count;
    while (n > out_count && n > 2u) {
        float smallest = 3.402823466e38f;
        uint32_t remove = 1u;
        for (uint32_t i = 1u; i + 1u < n; ++i) {
            const ages_vec3 p0 = points[kept[i - 1u]], p1 = points[kept[i]], p2 = points[kept[i + 1u]];
            const float area = length(cross(sub(p0, p1), sub(p2, p1))) * 0.5f;
            if (area < smallest) {
                smallest = area;
                remove = i;
            }
        }
        for (uint32_t i = remove; i + 1u < n; ++i) kept[i] = kept[i + 1u];
        --n;
    }
    for (uint32_t i = 0u; i < n; ++i) out_indices[i] = kept[i];
}

extern "C" void ages_hair_epic_pick_curves(uint32_t in_count, uint32_t out_count, uint32_t seed, uint32_t* out_indices)
{
    RandomStream random = {0xdeedbeedu ^ (seed - 1u)};
    const float bucket = (float)in_count / (float)out_count;
    int32_t last = -1;
    for (uint32_t b = 0u; b < out_count; ++b) {
        const float from = (float)b * bucket > (float)(last + 1) ? (float)b * bucket : (float)(last + 1);
        const float to = (float)(b + 1u) * bucket;
        int32_t pick = last + 1;
        if (to - from > 0.0f) pick = random.range((int32_t)from, (int32_t)(from + (to - from)) - 1);
        // Float rounding must never repeat a curve or leave the range.
        const int32_t highest = (int32_t)(in_count - (out_count - b));
        pick = pick < last + 1 ? last + 1 : (pick > highest ? highest : pick);
        out_indices[b] = (uint32_t)pick;
        last = pick;
    }
}

extern "C" void ages_hair_epic_shuffle_curves(uint32_t curve_count, uint32_t seed, uint32_t* out_order)
{
    RandomStream random = {0xdeedbeedu ^ (seed - 1u)}; // seed 1 is the original's constant
    for (uint32_t i = 0u; i < curve_count; ++i) out_order[i] = i;
    for (uint32_t i = 0u; i < curve_count; ++i) {
        const uint32_t j = (uint32_t)random.range(0, (int32_t)curve_count - 1);
        const uint32_t t = out_order[i];
        out_order[i] = out_order[j];
        out_order[j] = t;
    }
}
