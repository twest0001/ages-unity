// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <S>/<P>ScreenProbeGatherTemporal.usf   (placeholders: docs/systems/gi/DESIGN.md section 1)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Temporal accumulation: history is gathered with bilinear weights times a
// per-sample visibility, the number of accumulated frames travels with it, and
// the new value gets 1 / (1 + frames). A pixel without a valid new value leans
// four times as hard on its history. History validity is tested here (plane
// distance) instead of in a separate reprojection pass. Not ported: fast update
// mode, neighbourhood clamp, short range AO and GI, tiles.
// Included by Denoise.hlsl, which declares the textures.
#ifndef AGES_GI_TEMPORAL_ACCUMULATION_HLSL
#define AGES_GI_TEMPORAL_ACCUMULATION_HLSL

[numthreads(8, 8, 1)]
void AgesGiTemporal(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiScreenSize.xy)) return;
    float4 current = _AgesGiDenoiseInput.Load(int3(id.xy, 0));
    float depth = _AgesGiSceneDepth.Load(int3(id.xy, 0));
    if (AgesGiIsSky(depth))
    {
        _AgesGiDenoiseOutput[id.xy] = 0;
        _AgesGiHistoryLengthOut[id.xy] = 0;
        return;
    }
    float sceneDepth = AgesGiLinearDepth(depth);
    float3 position = AgesGiWorldFromDepth((id.xy + 0.5) * _AgesGiScreenSize.zw, depth);
    // Camera motion only: moving objects need motion vectors.
    float4 prev = AgesGiProject(_AgesGiPrevViewProj, position);

    float3 history = 0;
    float frames = 0;
    float totalWeight = 0;
    if (_AgesGiDenoiseParams.z > 0 && prev.w > 0 && all(prev.xy >= 0) && all(prev.xy <= 1))
    {
        float2 pixel = prev.xy * _AgesGiScreenSize.xy - 0.5;
        int2 first = (int2)floor(pixel);
        float2 f = frac(pixel);
        for (int i = 0; i < 4; i++)
        {
            int2 offset = int2(i & 1, i >> 1);
            int2 at = first + offset;
            if (any(at < 0) || any(at >= (int2)_AgesGiScreenSize.xy)) continue;
            float4 value = _AgesGiHistory.Load(int3(at, 0));
            bool visible = value.a > 0 && abs(value.a - prev.w) <= prev.w * 0.05;
            float2 bilinear = lerp(1 - f, f, (float2)offset);
            float weight = bilinear.x * bilinear.y * (visible ? 1.0 : 0.0);
            history += value.rgb * weight;
            frames += (_AgesGiHistoryLength.Load(int3(at, 0)) + 1.0) * weight;
            totalWeight += weight;
        }
    }

    bool historyValid = totalWeight > 0.01;
    bool currentValid = current.a > 0;
    float newFrames = historyValid ? min(frames / totalWeight, _AgesGiDenoiseParams.x) : 0;
    float alpha = 1.0 / (1.0 + newFrames);
    if (!currentValid && newFrames >= 1) alpha = 1.0 / (1.0 + 4.0 * newFrames);

    float3 result = historyValid ? lerp(history / totalWeight, current.rgb, alpha) : current.rgb;
    _AgesGiDenoiseOutput[id.xy] = float4(result, sceneDepth);
    _AgesGiHistoryLengthOut[id.xy] = newFrames;
}

#endif // AGES_GI_TEMPORAL_ACCUMULATION_HLSL
