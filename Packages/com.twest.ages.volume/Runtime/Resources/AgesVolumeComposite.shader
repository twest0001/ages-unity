// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// scene * transmittance + in-scattered light.
Shader "Hidden/AGES/Volumetrics/Composite"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            ZTest Always ZWrite Off Cull Off
            Blend One SrcAlpha, Zero One

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.core/Runtime/Utilities/Blit.hlsl"
            #include "Packages/com.twest.ages.volume/Shaders/EpicDerived/ages_volume_filter.hlsl"

            float _AgesVolumeSoften;

            // Sharp by default: the march is bilinearly sampled and no filter runs.
            // _AgesVolumeSoften = 1 applies the engine's 3x3 Gaussian on top.
            float4 Frag(Varyings input) : SV_Target
            {
                if (_AgesVolumeSoften > 0.5)
                    return AgesVolumeFilterGaussian3x3(input.texcoord);
                return SAMPLE_TEXTURE2D_X_LOD(_BlitTexture, sampler_LinearClamp, input.texcoord, 0);
            }
            ENDHLSL
        }
    }
}
