// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/TransmissionCommon.ush, SubsurfaceProfileCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Modified by AGES: reads the library's float table without a sampler.
//
// For material shaders: how much light crosses a thin part of a scattering object.
// Needs no AgesSslight constant block. The profile table must be bound.
#ifndef AGES_SSLIGHT_TRANSMISSION_HLSL
#define AGES_SSLIGHT_TRANSMISSION_HLSL

#define AGES_SS_ROW_TRANSMISSION 3
#define AGES_SS_ROW_TRANSMISSION_PROFILE 34
#define AGES_SS_TRANSMISSION_SAMPLES 32
#define AGES_SS_MAX_OPTICAL_DEPTH 5.0

#ifndef AGES_SSLIGHT_PROFILE_TABLE_DECLARED
#define AGES_SSLIGHT_PROFILE_TABLE_DECLARED
Texture2D<float4> AgesSS_ProfileTable;
#endif

struct AgesSSTransmissionParams
{
    float extinction_scale;
    float normal_scale;
    float scattering_distribution; // -1..1
    float one_over_ior;
};

AgesSSTransmissionParams AgesSSGetTransmissionParams(uint profile)
{
    float4 data = AgesSS_ProfileTable.Load(int3(AGES_SS_ROW_TRANSMISSION, profile, 0));
    AgesSSTransmissionParams p;
    p.extinction_scale = data.x * 100.0;  // AGES-AXIS-OK: table decode, no units
    p.normal_scale = data.y;
    p.scattering_distribution = data.z * 2.0 - 1.0;
    p.one_over_ior = data.w;
    return p;
}

// rgb transmitted fraction, a shadow falloff, at an optical depth of 0..5.
float4 AgesSSTransmissionProfile(uint profile, float optical_depth)
{
    float x = saturate(optical_depth / AGES_SS_MAX_OPTICAL_DEPTH) * (AGES_SS_TRANSMISSION_SAMPLES - 1);
    int i = min((int)x, AGES_SS_TRANSMISSION_SAMPLES - 2);
    float4 a = AgesSS_ProfileTable.Load(int3(AGES_SS_ROW_TRANSMISSION_PROFILE + i, profile, 0));
    float4 b = AgesSS_ProfileTable.Load(int3(AGES_SS_ROW_TRANSMISSION_PROFILE + i + 1, profile, 0));
    return lerp(a, b, x - (float)i);
}

#endif
