// Full-screen shading of the visibility buffer into URP's colour and depth.
Shader "Hidden/VirtualGeometry/Resolve"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            Name "VGResolve"
            ZWrite On
            ZTest LEqual
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHTS
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHT_SHADOWS
            #pragma multi_compile_fragment _ _SHADOWS_SOFT
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BLENDING
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BOX_PROJECTION
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_ATLAS
            #pragma multi_compile_fog

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            // A full-screen draw has no per-object light data: unity_LightData would read 0, and without the cluster light
            // loop (Deferred and Forward renderers) GetMainLight() scales the sun by its z ("not culled"), so VG surfaces
            // got no sunlight at all. The main light always reaches them; per-object additional lights do not exist here.
            #define unity_LightData float4(0.0, 0.0, 1.0, 0.0)
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #define VG_DECLARE_SCENE_BUFFERS
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGResolveSurface.hlsl"

            void Frag(float4 positionCS : SV_Position, out half4 outColor : SV_Target, out float outDepth : SV_Depth)
            {
                InputData input; SurfaceData surface; half4 debugColor;
                if (!VGResolvePixel(positionCS, outDepth, input, surface, debugColor)) discard;
                if (debugColor.a > 0.0) { outColor = half4(debugColor.rgb, 1); return; }
                half4 color = UniversalFragmentPBR(input, surface);
                color.rgb = MixFog(color.rgb, InitializeInputDataFog(float4(input.positionWS, 1.0), 0));
                outColor = half4(color.rgb, 1);
            }
            ENDHLSL
        }

        // Pass 1: vis-buffer depth only (VGGpuRaster.RecordDepthExport, into URP's prepass depth texture).
        Pass
        {
            Name "VGDepth"
            ColorMask 0
            ZWrite On
            ZTest LEqual
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Depth
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }

        // Pass 2: the same depth written as colour into a colour-format depth texture (URP makes one when a depth-normals
        // prepass or MSAA is in play), keeping the nearer of the existing value and VG's.
        Pass
        {
            Name "VGDepthColorMax"
            ColorMask R
            ZWrite Off
            ZTest Always
            Cull Off
            BlendOp Max
            Blend One One

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Target
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }

        // Pass 3: the same depth written as colour into a colour-format depth texture (URP makes one when a depth-normals
        // prepass or MSAA is in play), keeping the nearer of the existing value and VG's.
        Pass
        {
            Name "VGDepthColorMin"
            ColorMask R
            ZWrite Off
            ZTest Always
            Cull Off
            BlendOp Min
            Blend One One

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Target
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }
    

        // Pass 4: the vis buffer into URP's GBuffer (Deferred and Deferred+ renderers, VGGpuRaster.RecordResolveGBuffer), after
        // the GBuffer pass and before deferred lighting, so VG surfaces get every light, light layers and screen-space effects
        // like the other opaques. The depth is already in the depth buffer (depth export before the GBuffer), so the pass only
        // keeps the pixels where VG is in front; the stencil marks them as Lit for the deferred lights.
        Pass
        {
            Name "VGGBuffer"
            ZWrite Off
            ZTest LEqual
            Cull Off
            Stencil
            {
                Ref 32          // StencilUsage.MaterialLit
                WriteMask 96    // StencilUsage.MaterialMask
                Comp Always
                Pass Replace
            }

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment FragGBuffer
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BLENDING
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BOX_PROJECTION
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_ATLAS
            // The GBuffer layout, from the bound targets (VGGpuRaster.GBufferLayout): normals encoding and the optional slices.
            #pragma multi_compile_local_fragment _ _VG_GBUFFER_NORMALS_OCT
            #pragma multi_compile_local_fragment _ _VG_GBUFFER_LAYERS
            #pragma multi_compile_local_fragment _ _VG_GBUFFER_SHADOWMASK
            #if defined(_VG_GBUFFER_NORMALS_OCT)
                #define _GBUFFER_NORMALS_OCT
            #endif

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #define unity_LightData float4(0.0, 0.0, 1.0, 0.0)
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/GBufferOutput.hlsl"
            #define VG_DECLARE_SCENE_BUFFERS
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGResolveSurface.hlsl"

            uint _VGRenderingLayer; // rendering layer mask VG surfaces report to light and decal layers

            // URP's GBuffer slices in binding order: albedo, specular/metallic, normals, lighting (camera colour), depth as
            // colour, then rendering layers and shadow mask when the renderer uses them (DeferredLights.GBufferSliceCount).
            struct VGGBufferOutput
            {
                half4 gBuffer0 : SV_Target0;
                half4 gBuffer1 : SV_Target1;
                half4 gBuffer2 : SV_Target2;
                half4 color    : SV_Target3;
                float depthAsColor : SV_Target4;
            #if defined(_VG_GBUFFER_LAYERS)
                uint renderingLayers : SV_Target5;
                #if defined(_VG_GBUFFER_SHADOWMASK)
                half4 shadowMask : SV_Target6;
                #endif
            #elif defined(_VG_GBUFFER_SHADOWMASK)
                half4 shadowMask : SV_Target5;
            #endif
                float depth : SV_Depth;
            };

            VGGBufferOutput FragGBuffer(float4 positionCS : SV_Position)
            {
                InputData input; SurfaceData surface; half4 debugColor; float depth;
                if (!VGResolvePixel(positionCS, depth, input, surface, debugColor)) discard;
                if (debugColor.a > 0.0)
                {
                    // Debug views show flat: albedo black, the colour as the lighting buffer's emission.
                    surface.albedo = 0; surface.smoothness = 0; surface.occlusion = 1;
                    input.normalWS = float3(0, 1, 0);
                }

                // As URP Lit's GBuffer pass: the BRDF, and global illumination plus emission into the lighting buffer.
                BRDFData brdfData = InitializeBRDFData(surface, false, false);
                Light mainLight = GetMainLight(input.shadowCoord, input.positionWS, input.shadowMask, true, false);
                MixRealtimeAndBakedGI(mainLight, input.normalWS, input.bakedGI);
                half3 gi = debugColor.a > 0.0 ? debugColor.rgb
                         : GlobalIllumination(brdfData, (BRDFData)0, 0, input.bakedGI, surface.occlusion, input.positionWS,
                                              input.normalWS, input.viewDirectionWS, input.normalizedScreenSpaceUV, false, true);
                GBufferFragOutput g = PackGBuffersBRDFData(brdfData, input, surface.smoothness, gi, surface.occlusion, true, false, true);

                VGGBufferOutput o;
                o.gBuffer0 = g.gBuffer0;
                o.gBuffer1 = g.gBuffer1;
                o.gBuffer2 = g.gBuffer2;
                o.color = g.color;
                o.depthAsColor = depth;
            #if defined(_VG_GBUFFER_LAYERS)
                o.renderingLayers = _VGRenderingLayer;
            #endif
            #if defined(_VG_GBUFFER_SHADOWMASK)
                o.shadowMask = half4(1, 1, 1, 1);
            #endif
                o.depth = depth;
                return o;
            }
            ENDHLSL
        }
    }
}
