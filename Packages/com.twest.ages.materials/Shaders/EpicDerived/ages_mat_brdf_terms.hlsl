// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/BRDF.ush, Engine/Shaders/Private/ShadingCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: only the terms the library uses, renamed with an AgesMat prefix,
// float instead of half, own PI and power helpers, no engine textures or
// samplers, no view state.
#ifndef AGES_MAT_BRDF_TERMS_HLSL
#define AGES_MAT_BRDF_TERMS_HLSL

#include "../../ShaderLibrary/ages_mat_math.hlsl"

float AgesMatDielectricSpecularToF0(float specular)
{
    return 0.08f * specular;
}

float AgesMatDielectricIorToF0(float ior)
{
    const float f0Sqrt = (ior - 1) / (ior + 1);
    return f0Sqrt * f0Sqrt;
}

float AgesMatD_GGX(float a2, float NoH)
{
    float d = (NoH * a2 - NoH) * NoH + 1;
    return a2 / (AGES_MAT_PI * d * d);
}

// Anisotropic GGX [Burley 2012]
float AgesMatD_GGXAniso(float ax, float ay, float NoH, float XoH, float YoH)
{
    float a2 = ax * ay;
    float3 V = float3(ay * XoH, ax * YoH, a2 * NoH);
    float S = dot(V, V);
    return (1.0f / AGES_MAT_PI) * a2 * AgesMatPow2(a2 / S);
}

// Approximation of the joint Smith term for GGX [Heitz 2014]
float AgesMatVis_SmithJointApprox(float a2, float NoV, float NoL)
{
    float a = sqrt(a2);
    float visV = NoL * (NoV * (1 - a) + a);
    float visL = NoV * (NoL * (1 - a) + a);
    return 0.5f * rcp(visV + visL);
}

float AgesMatVis_SmithJointAniso(float ax, float ay, float NoV, float NoL, float XoV, float XoL, float YoV, float YoL)
{
    float visV = NoL * length(float3(ax * XoV, ay * YoV, NoV));
    float visL = NoV * length(float3(ax * XoL, ay * YoL, NoL));
    return 0.5f * rcp(visV + visL);
}

float3 AgesMatF_Schlick(float3 F0, float3 F90, float VoH)
{
    float Fc = AgesMatPow5(1 - VoH);
    return F90 * Fc + (1 - Fc) * F0;
}

// [Kulla 2017] roughness (alpha) along the tangent and bitangent.
void AgesMatAnisotropicRoughness(float alpha, float anisotropy, out float ax, out float ay)
{
    ax = max(alpha * (1.0f + anisotropy), 0.001f);
    ay = max(alpha * (1.0f - anisotropy), 0.001f);
}

// Bends the reflection normal for image based lighting.
float3 AgesMatAnisotropicNormal(float3 tangent, float anisotropy, float roughness, float3 N, float3 V)
{
    if (abs(anisotropy) > 0.0f)
    {
        float3 X = tangent;
        float3 Y = normalize(cross(N, X));
        float3 dir = anisotropy >= 0.0f ? Y : X;
        float3 anisoT = cross(dir, V);
        float3 anisoN = cross(anisoT, dir);
        float stretch = abs(anisotropy) * saturate(5.0f * roughness);
        N = normalize(lerp(N, anisoN, stretch));
    }
    return N;
}

// [Lazarov 2013], adapted to the GGX visibility term above.
float2 AgesMatEnvBRDFApproxLazarov(float roughness, float NoV)
{
    const float4 c0 = float4(-1, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1, 0.0425, 1.04, -0.04);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28f * NoV)) * r.x + r.y;
    return float2(-1.04, 1.04) * a004 + r.zw;
}

float3 AgesMatEnvBRDFApprox(float3 F0, float3 F90, float roughness, float NoV)
{
    float2 AB = AgesMatEnvBRDFApproxLazarov(roughness, NoV);
    return F0 * AB.x + F90 * AB.y;
}

float AgesMatD_Charlie(float roughness, float NoH)
{
    float invR = 1 / roughness;
    float sin2H = 1 - NoH * NoH;
    return (2 + invR) * pow(max(sin2H, 0), invR * 0.5f) / (2 * AGES_MAT_PI);
}

float AgesMatVis_Ashikhmin(float NoV, float NoL)
{
    return rcp(4 * (NoL + NoV - NoL * NoV));
}

#endif
