// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Scattered bokeh sprites of depth of field: one quad per bright, widely blurred
// pixel, added into a layer texture. Pass 0 draws the foreground list, pass 1
// the background list (the two differ by which way the aperture table is read).
// The sprite maths (Petzval, aperture table, barrel visibility) is the derived
// include, as in the gather kernels.
Shader "Hidden/AGES/Post/DofScatter"
{
    SubShader
    {
        ZWrite Off
        ZTest Always
        Cull Off
        Blend One One
        ColorMask RGB

        HLSLINCLUDE
        #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
        #include "../EpicDerived/AgesPostDofGather.hlsl"

        StructuredBuffer<float4> _AgesPostScatterList;
        Texture2D<float4> _AgesPostOcclusion;   // background gather: average and variance of coc; flat 0 and 1 for the foreground
        float _AgesPostUseOcclusion;

        struct Varyings
        {
            float4 position : SV_Position;
            nointerpolation float4 sprite : TEXCOORD0;   // centre xy, radius in gather pixels
            nointerpolation float4 color : TEXCOORD1;
            nointerpolation float4 barrel : TEXCOORD2;
            nointerpolation float4 petzval : TEXCOORD3;
        };

        Varyings ScatterVertex(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
        {
            const float4 a = _AgesPostScatterList[instanceId * 3u + 0u];
            const float4 b = _AgesPostScatterList[instanceId * 3u + 1u];
            const float4 c = _AgesPostScatterList[instanceId * 3u + 2u];
            const float2 gatherSize = (float2)dof_gather.xy;
            const float2 clipCenter = a.xy / gatherSize * 2.0f - 1.0f;
            const float2x2 petzval = AgesPetzvalTransform(clipCenter, false);

            const uint v = vertexId % 6u;
            const float2 corners[6] = { float2(-1, 1), float2(1, 1), float2(1, -1), float2(-1, -1), float2(1, -1), float2(-1, 1) };
            // The quad covers the widest extent of the aperture, plus a pixel for the soft edge.
            const float2 extent = a.z * dof_blades.x * float2(rcp(AgesDofSqueeze()), 1.0f) + 1.0f;
            const float2 pixel = a.xy + corners[v] * extent;
            const float2 screen = pixel / gatherSize * 2.0f - 1.0f;

            Varyings o;
            o.position = float4(screen.x, screen.y, 0.0f, 1.0f);
#if UNITY_UV_STARTS_AT_TOP
            o.position.y = -o.position.y;
#endif
            o.sprite = a;
            o.color = b;
            o.barrel = c;
            o.petzval = float4(petzval[0], petzval[1]);
            return o;
        }

        float4 ScatterFragment(Varyings i, float mirror)
        {
            float2 offset = i.position.xy - i.sprite.xy;
            offset = mul(offset, float2x2(i.petzval.xy, i.petzval.zw));
            offset.x *= AgesDofSqueeze();
            const float visibility = AgesBarrelVisibility(i.barrel, offset);
            const float dist = length(offset);
            const float lutSize = (float)AgesDofLutSize();
            // The aperture table is centred on the origin and wraps.
            const float2 lookup = offset * (mirror * (0.5f - 1.0f / lutSize) * AgesSafeRcp(dist));
            const float edge = _AgesPostBokehEdge.SampleLevel(sampler_LinearRepeat, lookup, 0).x;
            const float intersection = saturate(i.sprite.z * edge - dist + 0.5f);
            float occlusionVisibility = 1.0f;
            if (_AgesPostUseOcclusion > 0.5f)
            {
                const float2 uv = i.position.xy / (float2)dof_gather.xy;
                const float4 sample = _AgesPostOcclusion.SampleLevel(sampler_LinearRepeat, uv, 0);
                const float comparison = max(i.sprite.z * (1.0f - AGES_DOF_FAST_GATHER_COC_ERROR) - sample.x, 0.0f);
                occlusionVisibility = sample.y / (sample.y + comparison * comparison);
            }
            return float4(i.color.rgb * (intersection * visibility * occlusionVisibility), 0.0f);
        }
        ENDHLSL

        Pass
        {
            Name "Foreground"
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex ScatterVertex
            #pragma fragment Fragment
            float4 Fragment(Varyings i) : SV_Target { return ScatterFragment(i, -1.0f); }
            ENDHLSL
        }

        Pass
        {
            Name "Background"
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex ScatterVertex
            #pragma fragment Fragment
            float4 Fragment(Varyings i) : SV_Target { return ScatterFragment(i, 1.0f); }
            ENDHLSL
        }
    }
}
