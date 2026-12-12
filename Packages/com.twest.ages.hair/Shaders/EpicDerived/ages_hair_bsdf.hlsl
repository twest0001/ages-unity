// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HairBsdf.ush (HairShading, Hair_g, Hair_F, KajiyaKayDiffuseAttenuation, EvaluateHairMultipleScattering), HairShadingCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The R, TT and TRT lobes with their approximate fits, for our own inputs.
#ifndef AGES_HAIR_BSDF_HLSL
#define AGES_HAIR_BSDF_HLSL

#define AGES_HAIR_PI 3.14159265358979323846

struct AgesHairSurface
{
    float3 baseColor;
    float  roughness;
    float  specular;     // 0.5 is neutral
    float  scatter;      // weight of the diffuse approximation (the original's Metallic input)
    float  backlit;      // 0..1
    float  area;         // light source size added to the lobe widths
};

float AgesHairGaussian(float B, float theta)
{
    // The clamp keeps very low roughness from over-normalising.
    float denominator = max(B, 0.01);
    return exp(-0.5 * theta * theta / (B * B)) / (sqrt(2 * AGES_HAIR_PI) * denominator);
}

float AgesHairFresnel(float cosTheta)
{
    const float n = 1.55;
    const float f0 = ((1 - n) / (1 + n)) * ((1 - n) / (1 + n));
    float m = 1 - cosTheta;
    return f0 + (1 - f0) * m * m * m * m * m;
}

float3 AgesHairColorToAbsorption(float3 color, float B = 0.3)
{
    float b2 = B * B, b3 = B * b2, b4 = b2 * b2, b5 = B * b4;
    float D = 5.969 - 0.215 * B + 2.532 * b2 - 10.73 * b3 + 5.574 * b4 + 0.245 * b5;
    float3 v = log(max(color, 1e-4)) / D;
    return v * v;
}

float3 AgesHairDiffuse(AgesHairSurface s, float3 L, float3 V, float3 N, float shadow)
{
    // Soft Kajiya-Kay attenuation around a fake normal facing the view.
    float kajiya = 1 - abs(dot(N, L));
    float3 fake = normalize(V - N * dot(V, N));
    float wrappedNoL = saturate((dot(fake, L) + 1) / 4);
    float amount = (1 / AGES_HAIR_PI) * lerp(wrappedNoL, kajiya, 0.33) * s.scatter;
    float luma = dot(s.baseColor, float3(0.3, 0.59, 0.11));
    float3 tint = shadow < 1 ? pow(abs(s.baseColor / max(luma, 0.0001)), 1 - shadow) : 1;
    return sqrt(abs(s.baseColor)) * amount * tint;
}

// N: unit tangent pointing toward the root. L toward the light, V toward the eye.
// Returns the response to unit light intensity (the lobes carry the cosine).
float3 AgesHairShading(AgesHairSurface s, float3 L, float3 V, float3 N, float shadow, bool multipleScattering)
{
    float roughness = clamp(s.roughness, 1 / 255.0, 1.0);
    float VoL = dot(V, L);
    float sinThetaL = clamp(dot(N, L), -1.0, 1.0);
    float sinThetaV = clamp(dot(N, V), -1.0, 1.0);
    float cosThetaD = cos(0.5 * abs(asin(sinThetaV) - asin(sinThetaL)));
    float3 Lp = L - sinThetaL * N;
    float3 Vp = V - sinThetaV * N;
    float cosPhi = dot(Lp, Vp) * rsqrt(dot(Lp, Lp) * dot(Vp, Vp) + 1e-4);
    float cosHalfPhi = sqrt(saturate(0.5 + 0.5 * cosPhi));
    float nPrime = 1.19 / cosThetaD + 0.36 * cosThetaD;

    const float shift = 0.035;
    float alphaR = -shift * 2, alphaTT = shift, alphaTRT = shift * 4;
    float r2 = roughness * roughness;
    float bR = s.area + r2, bTT = s.area + r2 / 2, bTRT = s.area + r2 * 2;

    float3 result = 0;
    // R
    {
        float sa = sin(alphaR), ca = cos(alphaR);
        float shiftR = 2 * sa * (ca * cosHalfPhi * sqrt(1 - sinThetaV * sinThetaV) + sa * sinThetaV);
        float Mp = AgesHairGaussian(bR * sqrt(2.0) * cosHalfPhi, sinThetaL + sinThetaV - shiftR);
        float Np = 0.25 * cosHalfPhi;
        float Fp = AgesHairFresnel(sqrt(saturate(0.5 + 0.5 * VoL)));
        result += Mp * Np * Fp * (s.specular * 2) * lerp(1, s.backlit, saturate(-VoL));
    }
    // TT
    {
        float Mp = AgesHairGaussian(bTT, sinThetaL + sinThetaV - alphaTT);
        float a = 1 / nPrime;
        float h = cosHalfPhi * (1 + a * (0.6 - 0.8 * cosPhi));
        float f = AgesHairFresnel(cosThetaD * sqrt(saturate(1 - h * h)));
        float Fp = (1 - f) * (1 - f);
        float3 absorption = AgesHairColorToAbsorption(s.baseColor);
        float3 Tp = exp(-absorption * 2 * abs(1 - (h * a) * (h * a) / cosThetaD));
        float Np = exp(-3.65 * cosPhi - 3.98);
        result += Mp * Np * Fp * Tp * s.backlit;
    }
    // TRT
    {
        float Mp = AgesHairGaussian(bTRT, sinThetaL + sinThetaV - alphaTRT);
        float f = AgesHairFresnel(cosThetaD * 0.5);
        float Fp = (1 - f) * (1 - f) * f;
        float3 Tp = pow(abs(s.baseColor), 0.8 / cosThetaD);
        float Np = exp(17 * cosPhi - 16.78);
        result += Mp * Np * Fp * Tp;
    }
    if (multipleScattering)
        result += AgesHairDiffuse(s, L, V, N, shadow);
    return max(result, 0);
}

#endif
