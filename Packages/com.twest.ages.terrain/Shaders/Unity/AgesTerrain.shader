// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
Shader "AGES/Terrain"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Opaque" "Queue" = "Geometry" }

        Pass
        {
            Name "ForwardLit"
            Tags { "LightMode" = "UniversalForward" }

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile _ _ADDITIONAL_LIGHTS_VERTEX _ADDITIONAL_LIGHTS
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHT_SHADOWS
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fog
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "ages_terrain_pass.hlsl"

            AgesVaryings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                AgesVaryings o;
                AgesTerrainVertex v = AgesFetchVertex(vertexId, instanceId, o.weightUv);
                o.positionWS = AgesToWorld(v.local);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.normalWS = v.normal.xzy;
                o.grid = v.grid;
                o.fogFactor = ComputeFogFactor(o.positionCS.z);
                o.lod = AgesInstanceLod(instanceId);
                return o;
            }

            half4 Frag(AgesVaryings i) : SV_Target
            {
                AgesClipHoles(i.grid);
                float3 normal = normalize(i.normalWS);
                float3 tangent = normalize(float3(1.0, 0.0, 0.0) - normal * normal.x);
                float3 bitangent = cross(tangent, normal);
                AgesSurface s = AgesBlendLayers(i.grid * _AgesSpacing.xy, i.weightUv);

                InputData input = (InputData)0;
                input.positionWS = i.positionWS;
                input.normalWS = normalize(s.normalTS.x * tangent + s.normalTS.y * bitangent + s.normalTS.z * normal);
                input.viewDirectionWS = GetWorldSpaceNormalizeViewDir(i.positionWS);
                input.shadowCoord = TransformWorldToShadowCoord(i.positionWS);
                input.fogCoord = i.fogFactor;
                input.bakedGI = SampleSH(input.normalWS);
                input.normalizedScreenSpaceUV = GetNormalizedScreenSpaceUV(i.positionCS);
                input.shadowMask = half4(1, 1, 1, 1);

                SurfaceData surface = (SurfaceData)0;
                surface.albedo = AgesDebugLodTint(s.albedo, i.lod);
                surface.smoothness = s.smoothness;
                surface.occlusion = 1.0;
                surface.alpha = 1.0;

                half4 color = UniversalFragmentPBR(input, surface);
                color.rgb = MixFog(color.rgb, input.fogCoord);
                return color;
            }
            ENDHLSL
        }

        Pass
        {
            Name "ShadowCaster"
            Tags { "LightMode" = "ShadowCaster" }
            ZWrite On
            ColorMask 0

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile_vertex _ _CASTING_PUNCTUAL_LIGHT_SHADOW
            #include "ages_terrain_pass.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"

            float3 _LightDirection;
            float3 _LightPosition;

            AgesVaryings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                AgesVaryings o = (AgesVaryings)0;
                AgesTerrainVertex v = AgesFetchVertex(vertexId, instanceId, o.weightUv);
                o.positionWS = AgesToWorld(v.local);
            #if defined(_CASTING_PUNCTUAL_LIGHT_SHADOW)
                float3 lightDirection = normalize(_LightPosition - o.positionWS);
            #else
                float3 lightDirection = _LightDirection;
            #endif
                o.positionCS = ApplyShadowClamping(TransformWorldToHClip(ApplyShadowBias(o.positionWS, v.normal.xzy, lightDirection)));
                o.grid = v.grid;
                return o;
            }

            half4 Frag(AgesVaryings i) : SV_Target
            {
                AgesClipHoles(i.grid);
                return 0;
            }
            ENDHLSL
        }

        Pass
        {
            Name "DepthOnly"
            Tags { "LightMode" = "DepthOnly" }
            ZWrite On
            ColorMask R

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #include "ages_terrain_pass.hlsl"

            AgesVaryings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                AgesVaryings o = (AgesVaryings)0;
                AgesTerrainVertex v = AgesFetchVertex(vertexId, instanceId, o.weightUv);
                o.positionCS = TransformWorldToHClip(AgesToWorld(v.local));
                o.grid = v.grid;
                return o;
            }

            float Frag(AgesVaryings i) : SV_Target
            {
                AgesClipHoles(i.grid);
                return i.positionCS.z;
            }
            ENDHLSL
        }

        Pass
        {
            Name "DepthNormals"
            Tags { "LightMode" = "DepthNormals" }
            ZWrite On

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #include "ages_terrain_pass.hlsl"

            AgesVaryings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                AgesVaryings o = (AgesVaryings)0;
                AgesTerrainVertex v = AgesFetchVertex(vertexId, instanceId, o.weightUv);
                o.positionCS = TransformWorldToHClip(AgesToWorld(v.local));
                o.normalWS = v.normal.xzy;
                o.grid = v.grid;
                return o;
            }

            half4 Frag(AgesVaryings i) : SV_Target
            {
                AgesClipHoles(i.grid);
                return half4(normalize(i.normalWS), 0.0);
            }
            ENDHLSL
        }
    }
}
