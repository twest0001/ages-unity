// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/LocalFogVolumes/LocalFogVolumeTiledCulling.usf,
//           Engine/Shaders/Private/LocalFogVolumes/LocalFogVolumeSplat.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Tile culling of local fog volumes and the pass that draws them over the scene.
//   1. AgesSkyLocalFogResetArgsCS   1 group
//   2. AgesSkyLocalFogCullCS        local_fog.counts.zw threads
//   3. AgesSkyLocalFogSplatVS/PS    indirect draw from AgesSkyLocalFogDrawArgsUav,
//                                   blend: out = src.rgb + dst.rgb * src.a
// The tile texture needs one slice more than the volume cap.
//
// Changes: tile planes are built from the view rays; spheres come from the
// instance records; HZB occlusion culling and the half-resolution path are not
// ported; the argument reset is its own kernel.
//
// Permutation macro AGES_SKY_LFOG_SPLAT_EXCLUDES_VOLUMETRIC (default 1): leave
// the volumetric fog range to volumetric fog when the volumes are voxelised into
// it. 0 matches UE's splat pass, which draws that range again.

#ifndef AGES_SKY_LOCAL_FOG_HLSL
#define AGES_SKY_LOCAL_FOG_HLSL

#ifndef AGES_SKY_LFOG_SPLAT_EXCLUDES_VOLUMETRIC
#define AGES_SKY_LFOG_SPLAT_EXCLUDES_VOLUMETRIC 1
#endif

#include "AgesSkyLocalFogCommon.hlsl"

[numthreads(1, 1, 1)]
void AgesSkyLocalFogResetArgsCS()
{
    // 6 vertices per tile, instance count filled by the culling.
    AgesSkyLocalFogDrawArgsUav.Store4(0, uint4(6, 0, 0, 0));
}

// ---- culling --------------------------------------------------------------------

// Plane through two neighbouring corner rays of a tile, facing away from `inside`.
float4 AgesSkyTilePlane(float3 origin0, float3 direction0, float3 origin1, float3 direction1, float3 inside)
{
    float3 normal = normalize(cross(direction0, (origin1 + direction1) - origin0));
    if (dot(normal, inside - origin0) > 0.0)
    {
        normal = -normal;
    }
    return float4(normal, dot(normal, origin0));
}

[numthreads(8, 8, 1)]
void AgesSkyLocalFogCullCS(uint3 id : SV_DispatchThreadID)
{
    uint2 tile = id.xy;
    if (any(tile >= uint2(AgesSky.local_fog.counts.z, AgesSky.local_fog.counts.w))) // AGES-AXIS-OK: tile counts
    {
        return;
    }

    float2 tileUv = float(AgesSky.local_fog.counts.y) * AgesSky.view.viewport.zw;
    float2 uvMin = float2(tile) * tileUv;
    float2 uvMax = min((float2(tile) + 1.0) * tileUv, 1.0);

    uint tileCount = 0;
    if (all(uvMin < uvMax))
    {
        // Corner rays, counter-clockwise or clockwise: the plane orientation
        // comes from the tile centre.
        float3 origins[4];
        float3 directions[4];
        AgesSkyViewRay(uvMin, origins[0], directions[0]);
        AgesSkyViewRay(float2(uvMax.x, uvMin.y), origins[1], directions[1]);
        AgesSkyViewRay(uvMax, origins[2], directions[2]);
        AgesSkyViewRay(float2(uvMin.x, uvMax.y), origins[3], directions[3]);
        float3 centerOrigin;
        float3 centerDirection;
        AgesSkyViewRay((uvMin + uvMax) * 0.5, centerOrigin, centerDirection);
        float3 inside = centerOrigin + centerDirection;

        float4 planes[4];
        [unroll] for (uint edge = 0; edge < 4; ++edge)
        {
            uint next = (edge + 1) & 3;
            planes[edge] = AgesSkyTilePlane(origins[edge], directions[edge], origins[next], directions[next], inside);
        }

        uint dimensionX;
        uint dimensionY;
        uint slices;
        AgesSkyLocalFogTilesUav.GetDimensions(dimensionX, dimensionY, slices);

        float nearPlane = AgesSky.view.camera_position.w;
        [loop] for (uint index = 0; index < AgesSky.local_fog.counts.x && tileCount + 1 < slices; ++index)
        {
            AgesSkyGpuFogVolume record = AgesSkyLocalFogInstances[index];
            float3 center = asfloat(record.data0.xyz);
            float radius = asfloat(record.data0.w);

            bool outside = AgesSkyViewDepth(center) + radius < nearPlane;
            [unroll] for (uint plane = 0; plane < 4; ++plane)
            {
                outside = outside || dot(planes[plane].xyz, center) - planes[plane].w > radius;
            }
            // HZB occlusion culling was here.

            if (!outside)
            {
                AgesSkyLocalFogTilesUav[uint3(tile, 1 + tileCount)] = index;
                ++tileCount;
            }
        }
    }

    AgesSkyLocalFogTilesUav[uint3(tile, 0)] = tileCount;

    if (tileCount > 0)
    {
        uint slot;
        AgesSkyLocalFogDrawArgsUav.InterlockedAdd(4, 1, slot);
        AgesSkyLocalFogTileListUav[slot] = tile.x | (tile.y << 16);
    }
}

// ---- splat ----------------------------------------------------------------------

struct AgesSkyLocalFogSplatVaryings
{
    float4 position : SV_Position;
    nointerpolation uint tile : TEXCOORD0;
};

// AGES-ENTRY vs
AgesSkyLocalFogSplatVaryings AgesSkyLocalFogSplatVS(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    AgesSkyLocalFogSplatVaryings output;
    uint packed = AgesSkyLocalFogTileList[instanceId];
    uint2 corner = uint2(packed & 0xFFFFu, packed >> 16);
    corner.x += (vertexId == 1 || vertexId == 2 || vertexId == 4) ? 1 : 0;
    corner.y += (vertexId == 2 || vertexId == 4 || vertexId == 5) ? 1 : 0;
    float2 uv = float2(corner * AgesSky.local_fog.counts.y) * AgesSky.view.viewport.zw;

    // The nearest depth any volume starts at, so the depth test can reject
    // surfaces in front of all of them.
    float startDistance = max(max(AgesSky.local_fog.params.x, AgesSky.local_fog.params.w),
                              AgesSky.view.camera_position.w);
    float4 clip = mul(AgesSky.view.cr_to_clip, float4(AgesSky.view.view_forward.xyz * startDistance, 1.0));

    output.position = float4(AgesSkyUvToNdc(uv), saturate(clip.z / clip.w), 1.0); // AGES-AXIS-OK: clip-space depth
    output.tile = packed;
    return output;
}

// AGES-ENTRY ps
float4 AgesSkyLocalFogSplatPS(AgesSkyLocalFogSplatVaryings input) : SV_Target0
{
    float2 pixelPos = input.position.xy;
    float raw = AGES_SKY_LOAD_SCENE_DEPTH(int2(pixelPos));
    // An infinite reversed-Z projection puts the far depth at infinity.
    raw = AgesSkyIsReversedZ() ? max(raw, 1.0e-7) : min(raw, 1.0 - 1.0e-7);
    float3 positionCR = AgesSkyPositionFromDepth(AgesSkyPixelToViewportUv(pixelPos), raw);

    uint2 tile = uint2(input.tile & 0xFFFFu, input.tile >> 16);
    float4 fog = AgesSkyLocalFogInTile(tile, positionCR, AGES_SKY_LFOG_SPLAT_EXCLUDES_VOLUMETRIC != 0);
    if (all(fog == float4(0.0, 0.0, 0.0, 1.0)))
    {
        discard;
    }
    return float4(fog.rgb * AgesSkyPreExposure(), fog.a);
}

#endif
