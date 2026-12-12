// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloud.usf (SHADER_EMPTY_SPACE_SKIPPING_CS);
//           Engine/Source/Runtime/Renderer/Private/VolumetricCloudRendering.cpp
//             (FRenderVolumetricCloudEmptySpaceSkippingCS, r.VolumetricCloud.EmptySpaceSkipping.* defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the AGES cloud model's conservative density replaces the material's
// empty space output, and nothing outside the layer counts; the settings are
// defines with UE's defaults; every reduction step is followed by a barrier.

#ifndef AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING_HLSL
#define AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING_HLSL

#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_model.hlsl"
#include "AgesSkyCloudLayer.hlsl"

#ifndef AGES_SKY_CLOUD_ESS_VOLUME_DEPTH_KM
#define AGES_SKY_CLOUD_ESS_VOLUME_DEPTH_KM 40.0  // how far empty space is looked for
#endif
#ifndef AGES_SKY_CLOUD_ESS_START_SLICE_BIAS
#define AGES_SKY_CLOUD_ESS_START_SLICE_BIAS 0.0  // -1 starts one slice nearer
#endif
#ifndef AGES_SKY_CLOUD_ESS_SAMPLE_CORNERS
#define AGES_SKY_CLOUD_ESS_SAMPLE_CORNERS 1      // 0 samples froxel centres only
#endif

#define AGES_SKY_CLOUD_ESS_SLICES 64

groupshared float AgesSkyCloudEssDepth[AGES_SKY_CLOUD_ESS_SLICES];

// Returns through ages_result so the function has one return.
void AgesSkyCloudEssDensityBody(float2 viewportUv, float distance, AgesSkyCloudLayer layer, AgesSkyCloudModelParams model, inout float ages_result)
{
    float3 origin, direction;
    AgesSkyCloudViewRay(viewportUv, origin, direction);
    float3 positionCR = origin + direction * distance;
    float altitude;
    float heightFraction = AgesSkyCloudHeightFraction(layer, positionCR, altitude);
    if (!layer.enabled || heightFraction <= 0.0 || heightFraction >= 1.0)
        { ages_result = 0.0; return; }
    { ages_result = AgesSkyCloudSample(positionCR, heightFraction, model).conservativeDensity; return; }
}

float AgesSkyCloudEssDensity(float2 viewportUv, float distance, AgesSkyCloudLayer layer, AgesSkyCloudModelParams model)
{
    float ages_result = (float)0;
    AgesSkyCloudEssDensityBody(viewportUv, distance, layer, model, ages_result);
    return ages_result;
}

// Dispatch one group per texel of AgesSkyCloudStartDistanceUav (32 x 32).
[numthreads(1, 1, AGES_SKY_CLOUD_ESS_SLICES)]
void AgesSkyCloudEmptySpaceSkippingCS(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupThreadID)
{
    uint2 size;
    AgesSkyCloudStartDistanceUav.GetDimensions(size.x, size.y);
    float2 invSize = 1.0 / size;

    AgesSkyCloudLayer layer = AgesSkyCloudGetLayer();
    AgesSkyCloudModelParams model = AgesSkyCloudParams();
    float volumeDepthKm = max(1.0, AGES_SKY_CLOUD_ESS_VOLUME_DEPTH_KM);
    float sliceDepth = volumeDepthKm * AgesSkyKmToWorld() / AGES_SKY_CLOUD_ESS_SLICES;

    float density = AgesSkyCloudEssDensity((id.xy + 0.5) * invSize, (group.z + 0.5) * sliceDepth, layer, model); // AGES-AXIS-OK: froxel slice index
#if AGES_SKY_CLOUD_ESS_SAMPLE_CORNERS
    [unroll] for (uint corner = 0u; corner < 8u; ++corner)
    {
        float3 offset = float3(corner & 1u, (corner >> 1u) & 1u, corner >> 2u);
        density = max(density, AgesSkyCloudEssDensity((id.xy + offset.xy) * invSize,
                                                      (group.z + offset.z) * sliceDepth, layer, model)); // AGES-AXIS-OK: froxel slice index
    }
#endif

    AgesSkyCloudEssDepth[group.z] = density > 0.0 // AGES-AXIS-OK: froxel slice index
        ? max(0.0, (group.z + AGES_SKY_CLOUD_ESS_START_SLICE_BIAS) * sliceDepth * AgesSkyWorldToKm()) // AGES-AXIS-OK: froxel slice index
        : volumeDepthKm;
    GroupMemoryBarrierWithGroupSync();

    [unroll] for (uint span = AGES_SKY_CLOUD_ESS_SLICES / 2; span > 0u; span >>= 1u)
    {
        if (group.z < span) // AGES-AXIS-OK: froxel slice index
            AgesSkyCloudEssDepth[group.z] = min(AgesSkyCloudEssDepth[group.z], AgesSkyCloudEssDepth[group.z + span]); // AGES-AXIS-OK: froxel slice index
        GroupMemoryBarrierWithGroupSync();
    }

    if (group.z == 0u && all(id.xy < size)) // AGES-AXIS-OK: froxel slice index
        AgesSkyCloudStartDistanceUav[id.xy] = AgesSkyCloudEssDepth[0];
}

#endif
