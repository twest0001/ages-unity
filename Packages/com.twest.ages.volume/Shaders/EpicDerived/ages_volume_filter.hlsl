// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesComposite.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// HeterogeneousVolumesFilterCS, Gaussian 3x3 (the engine's default filter), over
// the bilinearly upsampled march. Changes: runs in the composite fragment shader,
// one output pixel apart, with the sampler clamping the edges.
#ifndef AGES_VOLUME_FILTER_HLSL
#define AGES_VOLUME_FILTER_HLSL

float4 AgesVolumeFilterGaussian3x3(float2 uv)
{
    const float weights[9] = {
        1.0, 2.0, 1.0,
        2.0, 4.0, 2.0,
        1.0, 2.0, 1.0
    };
    const float2 pixel = float2(ddx(uv.x), ddy(uv.y));
    float4 radiance = 0.0;
    float weightSum = 0.0;
    for (int x = 0; x < 3; ++x)
    {
        for (int y = 0; y < 3; ++y)
        {
            const float2 offset = float2(x - 1, y - 1);
            const float weight = weights[y * 3 + x];
            radiance += SAMPLE_TEXTURE2D_X_LOD(_BlitTexture, sampler_LinearClamp, uv + offset * pixel, 0) * weight;
            weightSum += weight;
        }
    }
    return radiance / weightSum;
}

#endif
