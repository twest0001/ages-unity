// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DistanceField/GlobalDistanceFieldCompositeObjects.usf (CompositeObjectsIntoPagesCS);
//           Engine/Shaders/Private/DistanceField/GlobalDistanceFieldMip.usf (PropagateMipDistanceCS)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: object lists per page come from the CPU instead of a cull grid; no
// coverage atlas; one group per page.
#ifndef AGES_SDF_EPIC_COMPOSITE_HLSL
#define AGES_SDF_EPIC_COMPOSITE_HLSL

#define AGES_SDF_PAGE_ATLAS_DECLARED
RWTexture3D<unorm float> _AgesSdfPageAtlas;

#include "ages_sdf_mesh.hlsl"
#include "../../ShaderLibrary/ages_sdf_bindings.hlsl"

#define AGES_SDF_MIP_FACTOR 4.0f

StructuredBuffer<AgesSdfPageJob> _AgesSdfPageJobs;
StructuredBuffer<uint> _AgesSdfPageObjects;
uint _AgesSdfFirstJob;

uint3 AgesSdfJobAtlasCoord(uint page)
{
    return uint3(page % AgesSdf_page_atlas.x, (page / AgesSdf_page_atlas.x) % AgesSdf_page_atlas.y,
                 page / (AgesSdf_page_atlas.x * AgesSdf_page_atlas.y)) * AGES_SDF_PAGE_SIZE; // AGES-AXIS-OK: atlas space
}

// Dispatch: one group per job. Run every layer 0 job before the layer 1 jobs.
[numthreads(8, 8, 8)]
void AgesSdfCompositePages(uint3 group : SV_GroupID, uint3 texel : SV_GroupThreadID)
{
    const AgesSdfPageJob job = _AgesSdfPageJobs[_AgesSdfFirstJob + group.x];
    const float4 c = AgesSdf_clipmap_center_extent[job.clipmap];
    const float voxel = AgesSdf_clipmap_misc[job.clipmap].x;
    const float influence = AgesSdf_clipmap_misc[job.clipmap].y;
    const uint3 rel = uint3(job.page_coord & 1023u, (job.page_coord >> 10) & 1023u, job.page_coord >> 20);
    // Texel i sits i voxels from the page's low corner (see the page UV).
    const float3 p = c.xyz - c.w + (float3(rel * AGES_SDF_UNIQUE_PAGE_SIZE) + float3(texel)) * voxel;

    float minDistance = influence;
    if (job.parent_page != AGES_SDF_INVALID_PAGE)
    {
        const float parent = _AgesSdfPageAtlas[AgesSdfJobAtlasCoord(job.parent_page) + texel];
        minDistance = min(minDistance, (parent * 2.0f - 1.0f) * influence);
    }
    [loop] for (uint i = 0; i < job.object_count; ++i)
    {
        const AgesSdfGpuObject o = _AgesSdfObjects[_AgesSdfPageObjects[job.object_offset + i]];
        const float query = min(influence, minDistance);
        minDistance = min(minDistance, DistanceToNearestSurfaceForObject(o, p, query));
    }
    _AgesSdfPageAtlas[AgesSdfJobAtlasCoord(job.page_index) + texel] = saturate(minDistance / (2.0f * influence) + 0.5f);
}

// ---- coarse mip ------------------------------------------------------------

Texture3D<float> _AgesSdfCoarsePrevious;
RWTexture3D<unorm float> _AgesSdfCoarseOut;
Texture3D<float> _AgesSdfPagesRead;
uint _AgesSdfMipClipmap;
uint _AgesSdfMipResolution;

// First pass: the full layer's pages, rescaled to the mip's wider range.
[numthreads(4, 4, 4)]
void AgesSdfCoarseFromPages(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= _AgesSdfMipResolution.xxx)) return;
    const float4 c = AgesSdf_clipmap_center_extent[_AgesSdfMipClipmap];
    const float3 p = c.xyz - c.w + (float3(id) + 0.5f) / float(_AgesSdfMipResolution) * (2.0f * c.w);
    const uint pages = AgesSdf_page_atlas.w;
    const float3 uv = frac(p * AgesSdf_clipmap_uv_add_mul[_AgesSdfMipClipmap].w);
    const uint3 entry = min(uint3(uv * pages), pages - 1u);
    const uint layer = AgesSdf_brick_atlas.w - 1u;
    const uint page = _AgesSdfPageTable.Load(int4(entry.x, entry.y, entry.z + pages * (_AgesSdfMipClipmap + AgesSdf_counts.y * layer), 0)); // AGES-AXIS-OK: table space
    float value = 1.0f;
    if (page != AGES_SDF_INVALID_PAGE)
    {
        const float3 texel = float3(AgesSdfJobAtlasCoord(page)) + frac(uv * pages) * float(AGES_SDF_UNIQUE_PAGE_SIZE) + 0.5f;
        value = _AgesSdfPagesRead.SampleLevel(sampler_AgesSdfLinearClamp, texel * AgesSdf_page_atlas_inv_texels.xyz, 0).x;
        if (value < 1.0f) value = value / AGES_SDF_MIP_FACTOR + 0.5f - 0.5f / AGES_SDF_MIP_FACTOR;
    }
    _AgesSdfCoarseOut[id + uint3(0, 0, _AgesSdfMipClipmap * _AgesSdfMipResolution)] = value;
}

float AgesSdfEikonal1(float x, float stepSize) { return x + stepSize; }

float AgesSdfEikonal2(float x, float y, float stepSize)
{
    const float sum = x + y;
    const float d = sum * sum - 2.0f * (x * x + y * y - stepSize * stepSize);
    return 0.5f * (sum + sqrt(d));
}

float AgesSdfEikonal3(float x, float y, float z, float stepSize)
{
    const float sum = x + y + z;
    const float d = sum * sum - 3.0f * (x * x + y * y + z * z - stepSize * stepSize);
    return (sum + sqrt(d)) / 3.0f;
}

float AgesSdfLoadCoarse(int3 coord)
{
    coord = clamp(coord, 0, int(_AgesSdfMipResolution) - 1);
    coord.z += int(_AgesSdfMipClipmap * _AgesSdfMipResolution); // AGES-AXIS-OK: texture space
    return _AgesSdfCoarsePrevious[coord];
}

// Later passes: spread distances outwards by solving the eikonal equation.
[numthreads(4, 4, 4)]
void AgesSdfCoarsePropagate(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= _AgesSdfMipResolution.xxx)) return;
    const int3 at = int3(id);
    float center = AgesSdfLoadCoarse(at);
    const float3 v = float3(min(AgesSdfLoadCoarse(at - int3(1, 0, 0)), AgesSdfLoadCoarse(at + int3(1, 0, 0))),
                            min(AgesSdfLoadCoarse(at - int3(0, 1, 0)), AgesSdfLoadCoarse(at + int3(0, 1, 0))),
                            min(AgesSdfLoadCoarse(at - int3(0, 0, 1)), AgesSdfLoadCoarse(at + int3(0, 0, 1))));
    const float lo = min(v.x, min(v.y, v.z)); // AGES-AXIS-OK: sorting three values
    const float hi = max(v.x, max(v.y, v.z)); // AGES-AXIS-OK: sorting three values
    const float mid = (v.x != lo && v.x != hi) ? v.x : ((v.y != lo && v.y != hi) ? v.y : v.z); // AGES-AXIS-OK: sorting three values
    const float stepSize = 1.0f / 8.0f;  // one mip voxel in encoded units
    center = min(center, AgesSdfEikonal1(lo, stepSize));
    center = min(center, AgesSdfEikonal2(lo, mid, stepSize));
    center = min(center, AgesSdfEikonal3(lo, mid, hi, stepSize));
    _AgesSdfCoarseOut[at + int3(0, 0, int(_AgesSdfMipClipmap * _AgesSdfMipResolution))] = center;
}

#endif
