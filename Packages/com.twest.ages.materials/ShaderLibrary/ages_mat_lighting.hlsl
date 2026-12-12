// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages_mat_lighting.hlsl - AgesMatEvaluateDirect / Indirect: the sum over the
// closures of weight * throughput * BSDF. Specular is GGX with joint Smith
// visibility and Schlick Fresnel; diffuse is Lambert, reduced by what the
// specular reflects. Units: see ages_mat_contract.hlsl (BRDF times pi).
#ifndef AGES_MAT_LIGHTING_HLSL
#define AGES_MAT_LIGHTING_HLSL

#include "ages_mat_contract.hlsl"
#include "ages_mat_math.hlsl"
#include "../Shaders/EpicDerived/ages_mat_brdf_terms.hlsl"
#include "../Shaders/EpicDerived/ages_mat_thinfilm.hlsl"

// Interface reflectance of a closure at this view angle (thin film applied).
void AgesMatInterface(AgesMatClosure c, float NoV, out float3 F0, out float3 F90)
{
    F0 = c.f0;
    F90 = c.f90;
    if ((c.features & 16u) != 0u && c.filmThickness > 0.0f)   // AGES_MAT_LAYER_THIN_FILM
        AgesMatThinFilmF0F90(NoV, c.filmIor, c.filmThickness * 0.0001f, F0, F90);
}

// Directional albedo of the fuzz: an estimate, there is no lookup table.
float AgesMatFuzzAlbedo(AgesMatClosure c)
{
    return 0.25f * saturate(max(c.fuzzColor.r, max(c.fuzzColor.g, c.fuzzColor.b)));
}

float3 AgesMatSpecularEnergy(float3 F0, float3 F90, float roughness, float NoV)
{
    return saturate(AgesMatEnvBRDFApprox(F0, F90, roughness, NoV));
}

float3 AgesMatSpecularLobe(AgesMatClosure c, float roughness, float3 F0, float3 F90,
                           float3 V, float3 L, float NoV, float NoL)
{
    const float3 H = normalize(V + L);
    const float NoH = saturate(dot(c.normalWS, H));
    const float VoH = saturate(dot(V, H));
    const float alpha = max(roughness * roughness, 0.002f);
    const float3 F = AgesMatF_Schlick(F0, F90, VoH);

    if (c.anisotropy != 0.0f)
    {
        const float3 X = c.tangentWS;
        const float3 Y = normalize(cross(c.normalWS, X));
        float ax, ay;
        AgesMatAnisotropicRoughness(alpha, c.anisotropy, ax, ay);
        const float D = AgesMatD_GGXAniso(ax, ay, NoH, dot(X, H), dot(Y, H));
        const float Vis = AgesMatVis_SmithJointAniso(ax, ay, NoV, NoL, dot(X, V), dot(X, L), dot(Y, V), dot(Y, L));
        return D * Vis * F;
    }
    const float a2 = alpha * alpha;
    return AgesMatD_GGX(a2, NoH) * AgesMatVis_SmithJointApprox(a2, NoV, NoL) * F;
}

float3 AgesMatClosureDirect(AgesMatClosure c, float3 V, float3 L)
{
    const float rawNoL = dot(c.normalWS, L);
    const float NoL = saturate(rawNoL);
    const float NoV = saturate(abs(dot(c.normalWS, V)) + 0.00001f);

    float3 F0, F90;
    AgesMatInterface(c, NoV, F0, F90);

    // Light that scatters inside the slab wraps past the terminator.
    const float3 wrap = 0.5f * saturate(c.meanFreePath / (c.meanFreePath + max(c.thickness, 0.000001f)));
    const float3 diffuseNoL = saturate((rawNoL + wrap) / ((1.0f + wrap) * (1.0f + wrap)));
    float3 result = c.diffuseAlbedo * (1.0f - AgesMatSpecularEnergy(F0, F90, c.roughness, NoV)) * diffuseNoL;

    if (NoL > 0.0f)
    {
        float3 specular = AgesMatSpecularLobe(c, c.roughness, F0, F90, V, L, NoV, NoL);
        if (c.roughness2Weight > 0.0f)
            specular = lerp(specular, AgesMatSpecularLobe(c, c.roughness2, F0, F90, V, L, NoV, NoL), c.roughness2Weight);
        result += specular * (AGES_MAT_PI * NoL);
    }

    if (c.fuzzAmount > 0.0f)
    {
        result *= lerp(1.0f, 1.0f - AgesMatFuzzAlbedo(c), c.fuzzAmount);
        if (NoL > 0.0f)
        {
            const float3 H = normalize(V + L);
            const float roughness = clamp(c.fuzzRoughness, 0.07f, 1.0f);
            const float3 F = AgesMatF_Schlick(c.fuzzColor, saturate(50.0f * c.fuzzColor.g).xxx, saturate(dot(V, H)));
            const float D = AgesMatD_Charlie(roughness, saturate(dot(c.normalWS, H)));
            result += F * (D * AgesMatVis_Ashikhmin(NoV, NoL) * AGES_MAT_PI * NoL * c.fuzzAmount);
        }
    }
    return result;
}

float3 AgesMatClosureIndirect(AgesMatClosure c, float3 V, float3 positionWS)
{
    const float NoV = saturate(abs(dot(c.normalWS, V)) + 0.00001f);
    float3 F0, F90;
    AgesMatInterface(c, NoV, F0, F90);

    const float3 irradiance = AGES_MAT_IRRADIANCE(c.normalWS);
    const float3 energy = AgesMatSpecularEnergy(F0, F90, c.roughness, NoV);
    float3 result = c.diffuseAlbedo * (1.0f - energy) * irradiance;

    const float3 N = AgesMatAnisotropicNormal(c.tangentWS, c.anisotropy, c.roughness, c.normalWS, V);
    const float3 R = reflect(-V, N);
    float3 specular = AGES_MAT_RADIANCE(R, c.roughness, positionWS) * energy;
    if (c.roughness2Weight > 0.0f)
    {
        const float3 second = AGES_MAT_RADIANCE(R, c.roughness2, positionWS)
                              * AgesMatSpecularEnergy(F0, F90, c.roughness2, NoV);
        specular = lerp(specular, second, c.roughness2Weight);
    }
    result += specular;

    if (c.fuzzAmount > 0.0f)
    {
        const float albedo = AgesMatFuzzAlbedo(c);
        result = result * lerp(1.0f, 1.0f - albedo, c.fuzzAmount) + irradiance * c.fuzzColor * (albedo * c.fuzzAmount);
    }
    return result * c.occlusion;
}

float3 AgesMatEvaluateDirect(AgesMatSurface surface, AgesMatInputs input, float3 L, float3 lightColor)
{
    float3 sum = 0;
    for (uint i = 0; i < surface.closureCount; ++i)
    {
        const AgesMatClosure c = surface.closures[i];
        sum += c.throughput * c.weight * AgesMatClosureDirect(c, input.viewDirWS, L);
    }
    return sum * lightColor;
}

float3 AgesMatEvaluateIndirect(AgesMatSurface surface, AgesMatInputs input)
{
    float3 sum = 0;
    for (uint i = 0; i < surface.closureCount; ++i)
    {
        const AgesMatClosure c = surface.closures[i];
        sum += c.throughput * c.weight * AgesMatClosureIndirect(c, input.viewDirWS, input.positionWS);
    }
    return sum;
}

#endif // AGES_MAT_LIGHTING_HLSL
