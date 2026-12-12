// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Adapter for the virtual-shadow-map depth shaders (Shaders/EpicDerived/Raster):
// depth goes into the page pool through a UAV; the colour target is a dummy.
Shader "Hidden/AGES/Shadows/MeshShadowDepth"
{
    SubShader
    {
        Pass
        {
            Name "AgesVsmShadowDepth"
            Cull Off
            ZTest Always
            ZWrite Off
            ZClip True
            ColorMask 0

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma target 5.0
            #pragma use_dxc

            // The raster pass binds the pool at u1 (u0 would overlap the colour target).
            #define AGES_VSM_RWTEXTURE2DARRAY_UINT(name) RWTexture2DArray<uint> name : register(u1)
            #include "Packages/com.twest.ages.shadows/Shaders/AgesVsmPageAccess.hlsl"
            #include "Packages/com.twest.ages.shadows/Casters/Shaders/AgesVsmCasterMath.hlsl"
            #include "Packages/com.twest.ages.shadows/Shaders/EpicDerived/Raster/AgesVsmShadowDepth.hlsl"

            AgesVsmShadowDepthVSToPS Vert(float3 positionOS : POSITION, uint instanceId : SV_InstanceID)
            {
                return AgesVsmShadowDepthVS(positionOS, instanceId);
            }

            float4 Frag(float4 position : SV_Position, float3 virtualTexelH : TEXCOORD0,
                        nointerpolation uint packedPageInfo : TEXCOORD1) : SV_Target
            {
                AgesVsmShadowDepthPS(position, virtualTexelH, packedPageInfo);
                return 0;
            }
            ENDHLSL
        }
    }
}
