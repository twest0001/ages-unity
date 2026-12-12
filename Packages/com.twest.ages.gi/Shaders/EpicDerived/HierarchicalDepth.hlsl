// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HZB.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Closest-depth pyramid (reversed Z, so "closest" is the maximum). Mip 0 is half
// the next power of two of the screen. One mip per dispatch.
// Entry points: AgesGiHzbReduceDepth, AgesGiHzbReduceMip.
#ifndef AGES_GI_HIERARCHICAL_DEPTH_HLSL
#define AGES_GI_HIERARCHICAL_DEPTH_HLSL

#include "../src/AgesGiGpu.hlsl"

Texture2D<float> _AgesGiSceneDepth;
RWTexture2D<float> _AgesGiHzbSource; // the previous mip
RWTexture2D<float> _AgesGiHzbOutput;
float4 _AgesGiHzbSourceSize; // xy: source texels with content

int2 AgesGiHzbSourceTexel(uint2 outPixel, int2 offset)
{
    return min(int2(outPixel) * 2 + offset, int2(_AgesGiHzbSourceSize.xy) - 1);
}

float AgesGiHzbMax2x2(uint2 outPixel)
{
    float a = _AgesGiSceneDepth.Load(int3(AgesGiHzbSourceTexel(outPixel, int2(0, 0)), 0));
    float b = _AgesGiSceneDepth.Load(int3(AgesGiHzbSourceTexel(outPixel, int2(1, 0)), 0));
    float c = _AgesGiSceneDepth.Load(int3(AgesGiHzbSourceTexel(outPixel, int2(0, 1)), 0));
    float d = _AgesGiSceneDepth.Load(int3(AgesGiHzbSourceTexel(outPixel, int2(1, 1)), 0));
    return max(max(a, b), max(c, d));
}

[numthreads(8, 8, 1)]
void AgesGiHzbReduceDepth(uint3 id : SV_DispatchThreadID)
{
    _AgesGiHzbOutput[id.xy] = AgesGiHzbMax2x2(id.xy);
}

[numthreads(8, 8, 1)]
void AgesGiHzbReduceMip(uint3 id : SV_DispatchThreadID)
{
    float a = _AgesGiHzbSource[AgesGiHzbSourceTexel(id.xy, int2(0, 0))];
    float b = _AgesGiHzbSource[AgesGiHzbSourceTexel(id.xy, int2(1, 0))];
    float c = _AgesGiHzbSource[AgesGiHzbSourceTexel(id.xy, int2(0, 1))];
    float d = _AgesGiHzbSource[AgesGiHzbSourceTexel(id.xy, int2(1, 1))];
    _AgesGiHzbOutput[id.xy] = max(max(a, b), max(c, d));
}

#endif // AGES_GI_HIERARCHICAL_DEPTH_HLSL
