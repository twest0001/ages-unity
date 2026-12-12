// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SHCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Spherical harmonics, three bands, RGB. Kept: the basis (constants and signs),
// the diffuse transfer function and the add/scale/dot operations.
#ifndef AGES_GI_SH_HLSL
#define AGES_GI_SH_HLSL

#define AGES_GI_SH_PI 3.14159265358979f

struct AgesGiSh9
{
    float4 V0;
    float4 V1;
    float V2;
};

struct AgesGiShRgb
{
    AgesGiSh9 R;
    AgesGiSh9 G;
    AgesGiSh9 B;
};

AgesGiSh9 AgesGiShBasis(float3 v)
{
    AgesGiSh9 r;
    r.V0.x = 0.282095f;
    r.V0.y = -0.488603f * v.y;
    r.V0.z = 0.488603f * v.z;
    r.V0.w = -0.488603f * v.x;
    float3 sq = v * v;
    r.V1.x = 1.092548f * v.x * v.y;
    r.V1.y = -1.092548f * v.y * v.z;
    r.V1.z = 0.315392f * (3.0f * sq.z - 1.0f);
    r.V1.w = -1.092548f * v.x * v.z;
    r.V2 = 0.546274f * (sq.x - sq.y);
    return r;
}

// Basis at n convolved with max(0, cos): dot with a radiance projection gives irradiance.
AgesGiSh9 AgesGiShDiffuseTransfer(float3 n)
{
    AgesGiSh9 r = AgesGiShBasis(n);
    r.V0.x *= AGES_GI_SH_PI;
    r.V0.yzw *= 2.0f * AGES_GI_SH_PI / 3.0f;
    r.V1 *= AGES_GI_SH_PI / 4.0f;
    r.V2 *= AGES_GI_SH_PI / 4.0f;
    return r;
}

void AgesGiShAccumulate(inout AgesGiSh9 a, AgesGiSh9 basis, float value)
{
    a.V0 += basis.V0 * value;
    a.V1 += basis.V1 * value;
    a.V2 += basis.V2 * value;
}

void AgesGiShAccumulateRgb(inout AgesGiShRgb a, float3 dir, float3 radiance, float weight)
{
    AgesGiSh9 basis = AgesGiShBasis(dir);
    AgesGiShAccumulate(a.R, basis, radiance.r * weight);
    AgesGiShAccumulate(a.G, basis, radiance.g * weight);
    AgesGiShAccumulate(a.B, basis, radiance.b * weight);
}

float AgesGiShDot(AgesGiSh9 a, AgesGiSh9 b)
{
    return dot(a.V0, b.V0) + dot(a.V1, b.V1) + a.V2 * b.V2;
}

float3 AgesGiShIrradiance(AgesGiShRgb radiance, float3 n)
{
    AgesGiSh9 t = AgesGiShDiffuseTransfer(n);
    return max(0.0f, float3(AgesGiShDot(radiance.R, t), AgesGiShDot(radiance.G, t), AgesGiShDot(radiance.B, t)));
}

// 28 floats in 7 float4, the layout of the screen probe SH buffer.
#define AGES_GI_SH_FLOAT4S 7

void AgesGiShPack(AgesGiShRgb s, out float4 p[AGES_GI_SH_FLOAT4S])
{
    p[0] = s.R.V0;
    p[1] = s.R.V1;
    p[2] = s.G.V0;
    p[3] = s.G.V1;
    p[4] = s.B.V0;
    p[5] = s.B.V1;
    p[6] = float4(s.R.V2, s.G.V2, s.B.V2, 0.0f);
}

AgesGiShRgb AgesGiShUnpack(float4 p[AGES_GI_SH_FLOAT4S])
{
    AgesGiShRgb s;
    s.R.V0 = p[0];
    s.R.V1 = p[1];
    s.G.V0 = p[2];
    s.G.V1 = p[3];
    s.B.V0 = p[4];
    s.B.V1 = p[5];
    s.R.V2 = p[6].x;
    s.G.V2 = p[6].y;
    s.B.V2 = p[6].z;
    return s;
}

#endif // AGES_GI_SH_HLSL
