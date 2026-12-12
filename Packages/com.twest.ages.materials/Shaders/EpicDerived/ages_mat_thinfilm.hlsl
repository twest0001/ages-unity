// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/ThinFilmBSDF.ush, Engine/Shaders/Private/Substrate/Substrate.ush (SubstrateGetThinFilmF0F90)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: renamed with an AgesMat prefix, dielectric base only (the base F0 is
// used as the second interface), no micro-occlusion handling.
#ifndef AGES_MAT_THINFILM_HLSL
#define AGES_MAT_THINFILM_HLSL

#include "ages_mat_brdf_terms.hlsl"

// Sensitivity curves in Fourier space; opd in micrometres.
float3 AgesMatThinFilmSensitivity(float opd, float shift)
{
    float phase = 2 * AGES_MAT_PI * opd * 1.0e-6;
    float3 val = float3(5.4856e-13, 4.4201e-13, 5.2481e-13);
    float3 pos = float3(1.6810e+06, 1.7953e+06, 2.2084e+06);
    float3 var = float3(4.3278e+09, 9.3046e+09, 6.6121e+09);
    float3 xyz = val * sqrt(2 * AGES_MAT_PI * var) * cos(pos * phase + shift) * exp(-var * phase * phase);
    xyz.x += 9.7470e-14 * sqrt(2 * AGES_MAT_PI * 4.5282e+09) * cos(2.2399e+06 * phase + shift) * exp(-4.5282e+09 * phase * phase);
    return xyz / 1.0685e-7;
}

// thickness01: 0..1 maps to 0..10 micrometres.
float3 AgesMatF_ThinFilm(float NoV, float VoH, float3 F0, float ior, float thickness01)
{
    float dinc = thickness01 * 10;
    const float eta2 = lerp(1.0, ior, smoothstep(0.0, 0.03, dinc));

    float3 I = 0;
    if (NoV > 0)
    {
        float cosTheta1 = VoH;
        float cosTheta2 = sqrt(1.0 - AgesMatPow2(1.0 / eta2) * (1 - AgesMatPow2(cosTheta1)));

        // The first interface is dielectric, so achromatic.
        float R12 = AgesMatF_Schlick(AgesMatDielectricIorToF0(ior).xxx, 1.0f.xxx, VoH).x;
        float T121 = 1 - R12;
        float phi21 = AGES_MAT_PI;

        float3 R23 = F0;
        float opd = dinc * cosTheta2;
        float phi2 = phi21;

        float3 R123 = R12 * R23;
        float3 r123 = sqrt(R123);
        float3 Rs = AgesMatPow2(T121) * R23 / (1 - R123);

        float3 C0 = R12 + Rs;
        I += C0 * AgesMatThinFilmSensitivity(0.0, 0.0);

        float3 Cm = Rs - T121;
        for (int m = 1; m <= 3; ++m)
        {
            Cm *= r123;
            I += Cm * 2.0 * AgesMatThinFilmSensitivity(m * opd, m * phi2);
        }

        const float3x3 xyzToRgb = float3x3(2.3706743, -0.5138850, 0.0052982, -0.9000405, 1.4253036, -0.0146949, -0.4706338, 0.0885814, 1.0093968);
        I = saturate(mul(I, xyzToRgb));
    }
    return I;
}

// Replaces F0 / F90 with a Schlick pair that matches the film at this view angle.
void AgesMatThinFilmF0F90(float NoV, float ior, float thickness01, inout float3 F0, inout float3 F90)
{
    float3 film = AgesMatF_ThinFilm(NoV, NoV, F0, ior, thickness01);
    const float reference = min(0.99f, AgesMatF_Schlick(0.0f.xxx, 1.0f.xxx, NoV).x);
    film = max(film, reference);
    F0 = max(0.0f.xxx, (film - F90 * reference) / (1 - reference));
    F90 = max(F0, F90);
}

#endif
