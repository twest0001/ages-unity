// Validation stand-in for a screen-space shadow projection: "shadow" on every surface in the left half of the screen,
// judged only from _CameraDepthTexture.
Shader "Hidden/VGSamples/TestScreenShadow"
{
    SubShader
    {
        Pass
        {
            ZWrite Off
            ZTest Always
            Cull Off

            HLSLPROGRAM
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"

            float4 Vert(uint id : SV_VertexID) : SV_Position { return GetFullScreenTriangleVertexPosition(id); }

            float4 Frag(float4 positionCS : SV_Position) : SV_Target
            {
                float depth = LoadSceneDepth((uint2)positionCS.xy);
                bool surface = depth != UNITY_RAW_FAR_CLIP_VALUE;
                return surface && positionCS.x < _ScreenParams.x * 0.5 ? 0.0 : 1.0;
            }
            ENDHLSL
        }
    }
}
