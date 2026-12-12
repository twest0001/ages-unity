// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The surface the kernels shade, and our own BRDF (GGX with Smith-correlated
// visibility and Schlick Fresnel, Lambert diffuse). The engine adapter provides
//
//     AgesMLSurface AgesMLLoadSurface(uint2 pixel);
//
// before it includes a kernel file.
#ifndef AGES_MANYLIGHT_SURFACE_HLSL
#define AGES_MANYLIGHT_SURFACE_HLSL

#include "ages_manylight_constants.hlsl"
#include "ages_manylight_lights.hlsl"

#define AGES_ML_PI 3.14159265359

struct AgesMLSurface
{
    float3 positionCr;
    float  viewDepth;
    float3 normal;
    float  roughness;     // perceptual
    float3 diffuseColor;
    float3 f0;
    uint   layerMask;
    bool   valid;
};

// Camera-relative position of a pixel from its device depth.
float3 AgesMLPositionFromDepth(uint2 pixel, float deviceDepth)
{
    float2 ndc = (float2(pixel) + 0.5) * AgesML_ViewSize.zw * 2.0 - 1.0;
    if (AgesML_Counts.z & AGES_ML_CLIP_UV_Y_DOWN) ndc.y = -ndc.y;
    float z = (AgesML_Counts.z & AGES_ML_CLIP_DEPTH_ZERO_TO_ONE) ? deviceDepth : deviceDepth * 2.0 - 1.0;
    float4 p = mul(AgesML_ClipToWorldCr, float4(ndc, z, 1.0));
    return p.xyz / p.w;
}

float AgesMLLuminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

// Unshadowed contribution of one light. Colour is already colour x intensity / metres-per-unit^2.
void AgesMLEvaluateLight(AgesMLSurface s, AgesMLLight light, out float3 diffuse, out float3 specular)
{
    diffuse = 0.0;
    specular = 0.0;
    float3 toLight = light.positionCr - s.positionCr;
    float d2 = dot(toLight, toLight);
    float falloff = saturate(1.0 - pow(d2 * light.invRange * light.invRange, 2.0));
    if (falloff <= 0.0) return;

    float3 L = toLight * rsqrt(max(d2, 1e-12));
    uint type = AgesMLLightType(light);
    float emitter = max(light.sourceRadius, 1e-4);
    float attenuation = falloff * falloff;
    if (type == AGES_ML_TYPE_RECT)
    {
        emitter = max(light.sourceRadius * light.sourceLength * 4.0 / AGES_ML_PI, 1e-8);
        attenuation *= saturate(dot(light.direction, -L)) / max(d2 + emitter, 1e-8);
        emitter = sqrt(emitter);
    }
    else
    {
        attenuation /= max(d2, emitter * emitter);
        if (type == AGES_ML_TYPE_SPOT)
        {
            float cone = saturate((dot(light.direction, -L) - light.spotCosOuter) * light.spotScale);
            attenuation *= cone * cone;
        }
    }

    float NoL = saturate(dot(s.normal, L));
    if (NoL <= 0.0 || attenuation <= 0.0) return;

    float3 V = -s.positionCr * rsqrt(max(dot(s.positionCr, s.positionCr), 1e-12));
    float3 H = normalize(V + L);
    float NoV = abs(dot(s.normal, V)) + 1e-5;
    float NoH = saturate(dot(s.normal, H));
    float VoH = saturate(dot(V, H));

    float perceptual = max(s.roughness, 0.045);
    float a = perceptual * perceptual;
    // Widen the lobe for large emitters so the highlight does not collapse to a point.
    float aWide = saturate(a + emitter * sqrt(1.0 / max(d2, 1e-8)) / 3.0);
    float a2 = aWide * aWide;
    float denom = NoH * NoH * (a2 - 1.0) + 1.0;
    float D = a2 / max(AGES_ML_PI * denom * denom, 1e-7);
    D *= (a * a) / max(a2, 1e-7); // energy normalisation for the widened lobe
    float visV = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float visL = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    float Vis = 0.5 / max(visV + visL, 1e-5);
    float3 F = s.f0 + (1.0 - s.f0) * pow(1.0 - VoH, 5.0);

    float3 radiance = light.color * (attenuation * NoL);
    diffuse = s.diffuseColor * radiance * (light.diffuseScale / AGES_ML_PI);
    specular = (D * Vis) * F * radiance * light.specularScale;
}

// The denoiser filters lighting divided by these factors; the composite multiplies them back.
void AgesMLModulationFactors(AgesMLSurface s, float NoV, out float3 diffuse, out float3 specular)
{
    diffuse = max(s.diffuseColor, 0.05);
    float3 grazing = max(1.0 - s.roughness, s.f0);
    specular = max(s.f0 + (grazing - s.f0) * pow(1.0 - saturate(NoV), 5.0), 0.05);
}

#endif
