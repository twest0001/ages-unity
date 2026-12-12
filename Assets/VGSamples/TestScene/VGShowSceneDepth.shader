// Validation only: draws _CameraDepthTexture over the screen.
Shader "Hidden/VGSamples/ShowSceneDepth"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Transparent" }
        Pass
        {
            ZTest Always ZWrite Off Cull Off
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
            float4 Vert(float4 p : POSITION) : SV_Position { return TransformObjectToHClip(p.xyz); }
            float4 Frag(float4 p : SV_Position) : SV_Target { return SampleSceneDepth(GetNormalizedScreenSpaceUV(p)).xxxx; }
            ENDHLSL
        }
    }
}
