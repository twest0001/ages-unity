// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Vertex and fragment functions of the generated shaders. Included after the
// generated text, so AgesMatBuildSurface and AGES_MAT_CLOSURES exist.
#ifndef AGES_MAT_URP_PASSES_HLSL
#define AGES_MAT_URP_PASSES_HLSL

#include "Packages/com.twest.ages.materials/ShaderLibrary/ages_mat_lighting.hlsl"

struct AgesAttributes
{
    float4 positionOS : POSITION;
    float3 normalOS   : NORMAL;
    float4 tangentOS  : TANGENT;
    float2 uv0        : TEXCOORD0;
    float2 uv1        : TEXCOORD1;
    float4 color      : COLOR;
    UNITY_VERTEX_INPUT_INSTANCE_ID
};

struct AgesVaryings
{
    float4 positionCS : SV_POSITION;
    float3 positionWS : TEXCOORD0;
    float3 normalWS   : TEXCOORD1;
    float4 tangentWS  : TEXCOORD2;
    float4 uv         : TEXCOORD3;
    float4 color      : TEXCOORD4;
    UNITY_VERTEX_INPUT_INSTANCE_ID
    UNITY_VERTEX_OUTPUT_STEREO
};

AgesVaryings AgesVert(AgesAttributes v)
{
    AgesVaryings o = (AgesVaryings)0;
    UNITY_SETUP_INSTANCE_ID(v);
    UNITY_TRANSFER_INSTANCE_ID(v, o);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    o.positionWS = TransformObjectToWorld(v.positionOS.xyz);
    o.positionCS = TransformWorldToHClip(o.positionWS);
    o.normalWS = TransformObjectToWorldNormal(v.normalOS);
    o.tangentWS = float4(TransformObjectToWorldDir(v.tangentOS.xyz), v.tangentOS.w * GetOddNegativeScale());
    o.uv = float4(v.uv0, v.uv1);
    o.color = v.color;
    return o;
}

#ifdef _CASTING_PUNCTUAL_LIGHT_SHADOW
float3 _LightPosition;
#else
float3 _LightDirection;
#endif

AgesVaryings AgesShadowVert(AgesAttributes v)
{
    AgesVaryings o = AgesVert(v);
#ifdef _CASTING_PUNCTUAL_LIGHT_SHADOW
    float3 lightDirectionWS = normalize(_LightPosition - o.positionWS);
#else
    float3 lightDirectionWS = _LightDirection;
#endif
    o.positionCS = TransformWorldToHClip(ApplyShadowBias(o.positionWS, normalize(o.normalWS), lightDirectionWS));
    o.positionCS = ApplyShadowClamping(o.positionCS);
    return o;
}

AgesMatSurface AgesBuild(AgesVaryings i, float face, out AgesMatInputs input)
{
    input.positionWS = i.positionWS;
    input.normalWS = normalize(i.normalWS) * face;
    input.tangentWS = float4(normalize(i.tangentWS.xyz), i.tangentWS.w);
    input.viewDirWS = GetWorldSpaceNormalizeViewDir(i.positionWS);
    input.uv0 = i.uv.xy;
    input.uv1 = i.uv.zw;
    input.vertexColor = i.color;
#ifdef AGES_MAT_META
    input.viewDirWS = input.normalWS; // baked light cannot depend on a camera
#endif
    AgesMatSurface surface;
    AgesMatBuildSurface(input, (uint)_AgesMatParamBase, surface);
#ifdef AGES_MAT_MASKED
    clip(surface.opacity - surface.alphaCutoff);
#endif
    return surface;
}

half4 AgesForwardFrag(AgesVaryings i, FRONT_FACE_TYPE cullFace : FRONT_FACE_SEMANTIC) : SV_Target
{
    UNITY_SETUP_INSTANCE_ID(i);
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    AgesMatInputs input;
    AgesMatSurface surface = AgesBuild(i, IS_FRONT_VFACE(cullFace, 1.0, -1.0), input);

    float3 color = surface.emissive + AgesMatEvaluateIndirect(surface, input);
    Light mainLight = GetMainLight(TransformWorldToShadowCoord(i.positionWS), i.positionWS, half4(1, 1, 1, 1));
    color += AgesMatEvaluateDirect(surface, input, mainLight.direction,
                                   mainLight.color * (mainLight.distanceAttenuation * mainLight.shadowAttenuation));

#ifdef _ADDITIONAL_LIGHTS
    InputData inputData = (InputData)0; // read by the light loop macros
    inputData.positionWS = i.positionWS;
    inputData.normalizedScreenSpaceUV = GetNormalizedScreenSpaceUV(i.positionCS);
#if USE_CLUSTER_LIGHT_LOOP
    for (uint lightIndex = 0; lightIndex < min(URP_FP_DIRECTIONAL_LIGHTS_COUNT, MAX_VISIBLE_LIGHTS); lightIndex++)
    {
        Light light = GetAdditionalLight(lightIndex, i.positionWS, half4(1, 1, 1, 1));
        color += AgesMatEvaluateDirect(surface, input, light.direction,
                                       light.color * (light.distanceAttenuation * light.shadowAttenuation));
    }
#endif
    uint pixelLightCount = GetAdditionalLightsCount();
    LIGHT_LOOP_BEGIN(pixelLightCount)
        Light light = GetAdditionalLight(lightIndex, i.positionWS, half4(1, 1, 1, 1));
        color += AgesMatEvaluateDirect(surface, input, light.direction,
                                       light.color * (light.distanceAttenuation * light.shadowAttenuation));
    LIGHT_LOOP_END
#endif

    // Every closure is already weighted by its coverage.
#if defined(AGES_MAT_TRANSLUCENT)
    // Premultiplied output (blend One OneMinusSrcAlpha), fog weighted the same way.
    color = BlendDistanceFogColor(color, i.positionCS, float3(unity_FogColor.rgb) * surface.opacity);
    return half4(color, surface.opacity);
#else
#ifdef AGES_MAT_MASKED
    color /= max(surface.opacity, 0.001); // a pixel that survives the clip is covered
#endif
    color = BlendDistanceFog(color, i.positionCS);
    return half4(color, 1);
#endif
}

half4 AgesDepthFrag(AgesVaryings i, FRONT_FACE_TYPE cullFace : FRONT_FACE_SEMANTIC) : SV_Target
{
#ifdef AGES_MAT_MASKED
    AgesMatInputs input;
    AgesBuild(i, IS_FRONT_VFACE(cullFace, 1.0, -1.0), input);
#endif
    return i.positionCS.z;
}

half4 AgesDepthNormalsFrag(AgesVaryings i, FRONT_FACE_TYPE cullFace : FRONT_FACE_SEMANTIC) : SV_Target
{
    AgesMatInputs input;
    AgesMatSurface surface = AgesBuild(i, IS_FRONT_VFACE(cullFace, 1.0, -1.0), input);
    return half4(NormalizeNormalPerPixel(surface.normalWS), surface.smoothness);
}

#ifdef AGES_MAT_META
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/MetaInput.hlsl"

AgesVaryings AgesMetaVert(AgesAttributes v, float2 uv2 : TEXCOORD2)
{
    AgesVaryings o = AgesVert(v);
    o.positionCS = UnityMetaVertexPosition(v.positionOS.xyz, v.uv1, uv2);
    return o;
}

// What the lightmapper bounces: diffuse albedo plus part of the specular, as URP
// Lit does, summed over the closures.
float4 AgesMetaFrag(AgesVaryings i) : SV_Target
{
    AgesMatInputs input;
    AgesMatSurface surface = AgesBuild(i, 1.0, input);

    MetaInput meta = (MetaInput)0;
    float3 albedo = 0;
    for (uint k = 0; k < surface.closureCount; ++k)
    {
        const AgesMatClosure c = surface.closures[k];
        albedo += c.throughput * c.weight * (c.diffuseAlbedo + c.f0 * (c.roughness * c.roughness * 0.5));
    }
    meta.Albedo = albedo;
    meta.Emission = surface.emissive;
    return UnityMetaFragment(meta);
}
#endif

#endif
