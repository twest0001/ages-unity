// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shows a sky look-up table or a slice of a camera volume in the debugger window.
Shader "Hidden/AGES/Sky/Debug"
{
    SubShader
    {
        ZTest Always
        ZWrite Off
        Cull Off

        Pass
        {
            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile_fragment _ AGES_SKY_DEBUG_VOLUME

            Texture2D<float4> _AgesSkyDebugTex;
            Texture3D<float4> _AgesSkyDebugVolume;
            SamplerState sampler_LinearClamp;
            float _AgesSkyDebugSlice; // 0..1
            float _AgesSkyDebugScale;
            float _AgesSkyDebugAlpha; // 1: show the alpha channel

            struct Varyings
            {
                float4 position : SV_Position;
                float2 uv : TEXCOORD0;
            };

            Varyings Vert(uint id : SV_VertexID)
            {
                Varyings o;
                float2 p = float2(id == 2 ? 3.0 : -1.0, id == 1 ? 3.0 : -1.0);
                o.position = float4(p, 0.5, 1.0);
                o.uv = p * 0.5 + 0.5;
                return o;
            }

            float4 Frag(Varyings i) : SV_Target0
            {
            #ifdef AGES_SKY_DEBUG_VOLUME
                float4 s = _AgesSkyDebugVolume.SampleLevel(sampler_LinearClamp, float3(i.uv, _AgesSkyDebugSlice), 0.0);
            #else
                float4 s = _AgesSkyDebugTex.SampleLevel(sampler_LinearClamp, i.uv, 0.0);
            #endif
                float3 c = _AgesSkyDebugAlpha > 0.5 ? s.aaa : s.rgb * _AgesSkyDebugScale;
                // Display encoding, so dim values stay visible.
                return float4(pow(saturate(c), 1.0 / 2.2), 1.0);
            }
            ENDHLSL
        }
    }
}
