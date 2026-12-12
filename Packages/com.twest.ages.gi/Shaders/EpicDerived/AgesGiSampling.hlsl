// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MonteCarlo.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Equal-area octahedral sphere mapping (Clarberg 2008), orthonormal basis
// (Duff et al. 2017), cosine hemisphere sampling, visible GGX normals with
// spherical caps (Dupuy and Benyoub 2023; isotropic, without the bounded
// variant).
#ifndef AGES_GI_SAMPLING_HLSL
#define AGES_GI_SAMPLING_HLSL

#define AGES_GI_PI 3.14159265358979f

float2 AgesGiHammersley16(uint index, uint count, uint2 seed)
{
    float e1 = frac((float)index / count + float(seed.x) * (1.0 / 65536.0));
    float e2 = float((reversebits(index) >> 16) ^ seed.y) * (1.0 / 65536.0);
    return float2(e1, e2);
}

float3x3 AgesGiTangentBasis(float3 n)
{
    const float s = n.z >= 0 ? 1 : -1;
    const float a = -rcp(s + n.z);
    const float b = n.x * n.y * a;
    float3 x = float3(1 + s * a * n.x * n.x, s * b, -s * n.x);
    float3 y = float3(b, s + a * n.y * n.y, -n.y);
    return float3x3(x, y, n);
}

float3 AgesGiSquareToSphere(float2 uv)
{
    uv = 2 * uv - 1;
    float d = 1 - (abs(uv.x) + abs(uv.y));
    float r = 1 - abs(d);
    float phi = r == 0 ? 0 : (AGES_GI_PI / 4) * ((abs(uv.y) - abs(uv.x)) / r + 1);
    float f = r * sqrt(2 - r * r);
    return float3(f * sign(uv.x) * abs(cos(phi)), f * sign(uv.y) * abs(sin(phi)), sign(d) * (1 - r * r));
}

float2 AgesGiSphereToSquare(float3 dir)
{
    dir = normalize(dir);
    float3 a = abs(dir);
    float r = sqrt(1 - a.z);
    float x = min(a.x, a.y) / (max(a.x, a.y) + 5.42101086243e-20);

    // 6th degree minimax approximation of atan(x) * 2 / pi on [0, 1].
    const float t1 = 0.406758566246788489601959989e-5f;
    const float t2 = 0.636226545274016134946890922156f;
    const float t3 = 0.61572017898280213493197203466e-2f;
    const float t4 = -0.247333733281268944196501420480f;
    const float t5 = 0.881770664775316294736387951347e-1f;
    const float t6 = 0.419038818029165735901852432784e-1f;
    const float t7 = -0.251390972343483509333252996350e-1f;
    float phi = t6 + t7 * x;
    phi = t5 + phi * x;
    phi = t4 + phi * x;
    phi = t3 + phi * x;
    phi = t2 + phi * x;
    phi = t1 + phi * x;
    phi = (a.x < a.y) ? 1 - phi : phi;

    float2 uv = float2(r - phi * r, phi * r);
    uv = (dir.z < 0) ? 1 - uv.yx : uv;
    uv = asfloat(asuint(uv) ^ (asuint(dir.xy) & 0x80000000u));
    return uv * 0.5 + 0.5;
}

// xyz: direction around +Z, w: pdf.
float4 AgesGiCosineSampleHemisphere(float2 e)
{
    float phi = 2 * AGES_GI_PI * e.x;
    float cosTheta = sqrt(e.y);
    float sinTheta = sqrt(1 - cosTheta * cosTheta);
    return float4(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta, cosTheta / AGES_GI_PI);
}

// Micro normal in tangent space for the view direction v (tangent space).
float3 AgesGiSampleVisibleGGX(float2 e, float alpha, float3 v)
{
    float3 vh = normalize(float3(alpha * v.xy, v.z));
    float phi = (2 * AGES_GI_PI) * e.x;
    float z = lerp(1.0, -vh.z, e.y);
    float sinTheta = sqrt(saturate(1 - z * z));
    float3 h = float3(sinTheta * cos(phi), sinTheta * sin(phi), z) + vh;
    return normalize(float3(alpha * h.xy, max(0.0, h.z)));
}

#endif // AGES_GI_SAMPLING_HLSL
