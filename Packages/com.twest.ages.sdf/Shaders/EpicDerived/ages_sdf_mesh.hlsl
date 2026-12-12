// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DistanceFieldLightingShared.ush (SampleSparseMeshSignedDistanceField);
//           Engine/Shaders/Private/MeshDistanceFieldCommon.ush (DistanceToNearestSurfaceForObject)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: affine rows instead of large-world matrices; our brick atlas addressing.
#ifndef AGES_SDF_EPIC_MESH_HLSL
#define AGES_SDF_EPIC_MESH_HLSL

#include "../../ShaderLibrary/ages_sdf_bindings.hlsl"

float3 AgesSdfAffine(float4 row0, float4 row1, float4 row2, float3 p)
{
    return float3(dot(row0.xyz, p) + row0.w, dot(row1.xyz, p) + row1.w, dot(row2.xyz, p) + row2.w);
}

// Volume-space distance at a volume-space position, from one resident mip.
float AgesSdfSampleMesh(float3 volumePosition, AgesSdfGpuAssetMip mip)
{
    const float3 indirectionPosition = clamp(volumePosition * mip.scale.xyz + mip.add.xyz, 0.0f, float3(mip.dims_offset.xyz) - 1e-4f);
    const uint3 cell = uint3(indirectionPosition);
    const uint index = (cell.z * mip.dims_offset.y + cell.y) * mip.dims_offset.x + cell.x; // AGES-AXIS-OK: volume space
    const uint brick = _AgesSdfIndirection[mip.dims_offset.w + index];
    // A brick that was not stored holds the largest encodable distance.
    if (brick == AGES_SDF_INVALID_BRICK) return mip.scale.w + mip.add.w;
    const uint3 brickCoord = uint3(brick & 1023u, (brick >> 10) & 1023u, brick >> 20);
    const float3 local = indirectionPosition - float3(cell);
    const float3 texel = float3(brickCoord * AGES_SDF_BRICK_SIZE) + local * float(AGES_SDF_UNIQUE_BRICK_SIZE) + 0.5f;
    const float encoded = _AgesSdfBrickAtlas.SampleLevel(sampler_AgesSdfLinearClamp, texel * AgesSdf_brick_atlas_inv_texels.xyz, 0).x;
    return encoded * mip.scale.w + mip.add.w;
}

float DistanceToNearestSurfaceForObject(AgesSdfGpuObject o, float3 worldPosition, float maxDistance)
{
    if (o.info.y == 0u) return maxDistance;  // nothing resident, or destroyed
    const float3 volumePosition = AgesSdfAffine(o.world_to_volume[0], o.world_to_volume[1], o.world_to_volume[2], worldPosition);
    const float3 extent = o.volume_extent_bias.xyz;
    const float3 clamped = clamp(volumePosition, -extent, extent);
    const float3 toBox = (abs(volumePosition) - extent) * o.volume_scale.xyz;
    const float distanceToBox = length(max(0.0f, toBox)) + min(0.0f, max(toBox.x, max(toBox.y, toBox.z))); // AGES-AXIS-OK: box space
    if (distanceToBox >= maxDistance) return maxDistance;
    const AgesSdfGpuAssetMip mip = _AgesSdfAssetMips[o.info.x + (AGES_SDF_NUM_MIPS - o.info.y)];
    const float distanceToSurface = AgesSdfSampleMesh(clamped, mip) * o.volume_scale.w + max(0.0f, distanceToBox);
    // Don't allow a negative distance to stick out of the bounding box.
    return max(distanceToSurface, distanceToBox);
}

#endif
