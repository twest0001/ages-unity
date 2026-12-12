// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DistanceField/GlobalDistanceFieldShared.ush (page encoding, page UV);
//           Engine/Shaders/Private/DistanceField/GlobalDistanceFieldUtils.ush (RayTraceGlobalDistanceField)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: world-anchored UVs; no coverage layer, dithering or large-world offsets.
#ifndef AGES_SDF_EPIC_GLOBAL_HLSL
#define AGES_SDF_EPIC_GLOBAL_HLSL

#include "../../ShaderLibrary/ages_sdf_bindings.hlsl"

#define AGES_SDF_MIP_FACTOR 4.0f
#define AGES_SDF_MIP_TRANSITION ((4.0f + AGES_SDF_MIP_FACTOR / 4.0f) / 8.0f)

float EncodeGlobalDistanceFieldPageDistance(float distance, float influence)
{
    return saturate(distance / (2.0f * influence) + 0.5f);
}

float DecodeGlobalDistanceFieldPageDistance(float encoded, float influence)
{
    return (encoded * 2.0f - 1.0f) * influence;
}

bool AgesSdfInClipmap(float3 p, uint clipmap)
{
    const float4 c = AgesSdf_clipmap_center_extent[clipmap];
    return AgesSdf_clipmap_misc[clipmap].z > 0.0f && all(abs(p - c.xyz) < c.w - AgesSdf_clipmap_misc[clipmap].x); // AGES-AXIS-OK: z is the clipmap valid flag
}

bool AgesSdfClipmapAt(float3 p, out uint clipmap)
{
    for (clipmap = 0; clipmap < AgesSdf_counts.y; ++clipmap)
        if (AgesSdfInClipmap(p, clipmap)) return true;
    return false;
}

uint3 AgesSdfPageAtlasOffset(uint page)
{
    return uint3(page % AgesSdf_page_atlas.x, (page / AgesSdf_page_atlas.x) % AgesSdf_page_atlas.y,
                 page / (AgesSdf_page_atlas.x * AgesSdf_page_atlas.y)); // AGES-AXIS-OK: atlas space
}

// Distance in one clipmap: the coarse mip, refined by the page where one exists.
float AgesSdfSampleClipmap(float3 p, uint clipmap)
{
    const float4 c = AgesSdf_clipmap_center_extent[clipmap];
    const float influence = AgesSdf_clipmap_misc[clipmap].y;
    const uint clipmaps = AgesSdf_counts.y;

    uint width, height, depth;
    _AgesSdfCoarse.GetDimensions(width, height, depth);
    const float resolution = float(width);
    float3 mipUV = saturate((p - (c.xyz - c.w)) / (2.0f * c.w));
    // Stay inside this clipmap's slab so filtering does not cross clipmaps.
    mipUV.z = (clamp(mipUV.z * resolution, 0.5f, resolution - 0.5f) + float(clipmap) * resolution) / float(depth); // AGES-AXIS-OK: texture space
    const float mipValue = _AgesSdfCoarse.SampleLevel(sampler_AgesSdfLinearClamp, mipUV, 0).x;
    float distance = DecodeGlobalDistanceFieldPageDistance(mipValue, AGES_SDF_MIP_FACTOR * influence);
    if (mipValue >= AGES_SDF_MIP_TRANSITION) return distance;

    const uint pages = AgesSdf_page_atlas.w;
    const float3 uv = frac(p * AgesSdf_clipmap_uv_add_mul[clipmap].w + AgesSdf_clipmap_uv_add_mul[clipmap].xyz); // wraparound
    const uint3 entry = min(uint3(uv * pages), pages - 1u);
    const uint layer = AgesSdf_brick_atlas.w - 1u;  // the full layer
    const uint page = _AgesSdfPageTable.Load(int4(entry.x, entry.y, entry.z + pages * (clipmap + clipmaps * layer), 0)); // AGES-AXIS-OK: table space
    if (page == AGES_SDF_INVALID_PAGE) return distance;
    const float3 texel = float3(AgesSdfPageAtlasOffset(page) * AGES_SDF_PAGE_SIZE) + frac(uv * pages) * float(AGES_SDF_UNIQUE_PAGE_SIZE) + 0.5f;
    const float value = _AgesSdfPageAtlas.SampleLevel(sampler_AgesSdfLinearClamp, texel * AgesSdf_page_atlas_inv_texels.xyz, 0).x;
    return DecodeGlobalDistanceFieldPageDistance(value, influence);
}

// World distance to the nearest surface, or a large value outside every clipmap.
float AgesSdfSampleGlobal(float3 p)
{
    uint clipmap;
    return AgesSdfClipmapAt(p, clipmap) ? AgesSdfSampleClipmap(p, clipmap) : 1.0e8f;
}

struct AgesSdfHit
{
    float time;    // negative on a miss
    uint clipmap;
    uint steps;
};

// Sphere trace through the clipmaps, finest first. `direction` is unit length.
AgesSdfHit AgesSdfTraceGlobal(float3 origin, float3 direction, float minTime, float maxTime)
{
    AgesSdfHit hit;
    hit.time = -1.0f;
    hit.clipmap = 0;
    hit.steps = 0;
    float time = minTime;
    float maxDistance = 0.0f;
    for (uint clipmap = 0; clipmap < AgesSdf_counts.y && hit.time < 0.0f; ++clipmap)
    {
        const float voxel = AgesSdf_clipmap_misc[clipmap].x;
        [loop] for (uint i = 0; i < 256u; ++i)
        {
            if (time > maxTime) return hit;
            const float3 p = origin + direction * time;
            if (!AgesSdfInClipmap(p, clipmap)) break;
            const float distance = AgesSdfSampleClipmap(p, clipmap);
            maxDistance = max(distance, maxDistance);
            // The surface is thickened by up to a voxel, growing in over two.
            const float expand = voxel * saturate(maxDistance / (2.0f * voxel));
            ++hit.steps;
            if (distance < expand)
            {
                hit.time = max(time + distance - expand, 0.0f);
                hit.clipmap = clipmap;
                break;
            }
            time += max(distance, voxel);
        }
    }
    return hit;
}

#endif
