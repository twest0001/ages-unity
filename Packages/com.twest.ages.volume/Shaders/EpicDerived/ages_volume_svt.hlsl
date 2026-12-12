// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Source: Engine/Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.ush
//   (SparseVolumeTextureGetVoxelCoord, SparseVolumeTextureSamplePageTable,
//   SparseVolumeTextureSamplePhysicalTileData).
// Changes: the page table is one structured buffer with a base index per mip
// instead of a mipped Texture3D<uint>; coordinates are mip 0 voxels; no address
// modes (callers clip to the volume); entry bits 24-27 hold the tile mip.
#ifndef AGES_VOLUME_SVT_HLSL
#define AGES_VOLUME_SVT_HLSL

#define AGES_VOLUME_TILE_RES 16
#define AGES_VOLUME_TILE_BORDER 1
#define AGES_VOLUME_TILE_RES_PADDED (AGES_VOLUME_TILE_RES + 2 * AGES_VOLUME_TILE_BORDER)

uint AgesSvtPageBase(uint4 bases[2], uint mip)
{
    return bases[mip >> 2][mip & 3u];
}

// Pages of one mip, the same rounding as the builder (volume_format.hpp).
uint3 AgesSvtMipPages(uint3 voxels, uint mip)
{
    uint3 mipVoxels = max((voxels + ((1u << mip) - 1u)) >> mip, 1u);
    return (mipVoxels + (AGES_VOLUME_TILE_RES - 1u)) / AGES_VOLUME_TILE_RES;
}

// False when the page is empty or nothing is resident: use the fallback values.
bool AgesSvtGetVoxelCoord(uint4 bases[2], uint3 voxels, float3 voxelPos, uint mip, out float3 atlasVoxel)
{
    atlasVoxel = 0.0;
    // As the original clamps below 1: a sample on the far face must not wrap.
    voxelPos = clamp(voxelPos, 0.0, float3(voxels) - 0.01);
    const float3 pageCoord = voxelPos / float((1u << mip) * AGES_VOLUME_TILE_RES);
    const uint3 pages = AgesSvtMipPages(voxels, mip);
    const uint3 page = min(uint3(max(pageCoord, 0.0)), pages - 1u);
    const uint packed = _AgesVolumePages[AgesSvtPageBase(bases, mip) + page.x + pages.x * (page.y + pages.y * page.z)];
    if ((packed & 0x80000000u) == 0u)
        return false;

    const uint3 tile = uint3(packed & 0xFFu, (packed >> 8u) & 0xFFu, (packed >> 16u) & 0xFFu);
    const uint tileMip = (packed >> 24u) & 0xFu;
    // A coarser tile stands in as fallback: rescale before taking the fraction.
    const float tileRcpMipFactor = rcp(float(1u << (tileMip - mip)));
    const float3 fracTile = frac(pageCoord * tileRcpMipFactor);
    atlasVoxel = float3(tile) * float(AGES_VOLUME_TILE_RES_PADDED)
        + (fracTile * float(AGES_VOLUME_TILE_RES) + float(AGES_VOLUME_TILE_BORDER));
    return true;
}

void AgesSvtSample(uint4 bases[2], uint3 voxels, float3 voxelPos, uint mip, float4 fallbackA, float4 fallbackB,
    out float4 a, out float4 b)
{
    float3 atlasVoxel;
    a = fallbackA;
    b = fallbackB;
    if (!AgesSvtGetVoxelCoord(bases, voxels, voxelPos, mip, atlasVoxel))
        return;
    float3 size;
    _AgesVolumeAtlasA.GetDimensions(size.x, size.y, size.z);
    const float3 uvw = atlasVoxel / size;
    a = _AgesVolumeAtlasA.SampleLevel(sampler_linear_clamp, uvw, 0.0);
    b = _AgesVolumeAtlasB.SampleLevel(sampler_linear_clamp, uvw, 0.0);
}

#endif
