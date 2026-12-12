// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Water/Shaders/Private/GerstnerWaveFunctions.ush (GetSingleGerstnerWaveNew,
//           GetAllGerstnerWavesNew, FinalizeNormalNew, ComputeWaveDepthAttenuationFactorNew)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: waves come from the ages_water gpu_data buffers (same layout as
// ages_water_gpu_wave and ages_water_gpu_body); lengths are metres and the phase
// of each wave is reduced modulo 2 pi on the CPU in double precision and stored in
// the padding slot, so large times stay stable; wave X is the forward axis (world Z)
// and wave Y the right axis (world X); no large-world tile blending; the wave
// attenuation is applied to the whole sum, as the CPU query does. Written out in
// C++ in native/systems/water/tests/gpu_parity.cpp: keep the two in step.
#ifndef AGES_WATER_GERSTNER_INCLUDED
#define AGES_WATER_GERSTNER_INCLUDED

struct AgesWaterWave
{
    float2 direction;
    float wavelength;
    float amplitude;
    float steepness;
    float angularSpeed;
    float phase;   // angularSpeed * time, modulo 2 pi (the CPU fills the padding slot)
    float pad;
};

struct AgesWaterBodyGpu
{
    uint waveFirst;
    uint waveCount;
    float targetWaveMaskDepth;
    float maxWaveHeight;
    float surfaceHeight;
    int type;
    float fixedDepth;
    uint pad;
};

StructuredBuffer<AgesWaterWave> _AgesWaterWaves;
StructuredBuffer<AgesWaterBodyGpu> _AgesWaterBodies;

#define AGES_WATER_SteepnessThreshold 50.0

struct AgesWaveOutput
{
    float3 offset;  // x, z: horizontal displacement in world axes, y: height
    float3 normal;  // world space, unit
};

// GetSingleGerstnerWaveNew summed over a body's waves, scaled by `attenuation`.
// `xy` is (forward, right) = (world z, world x) in metres.
AgesWaveOutput AgesWaterGerstnerSum(AgesWaterBodyGpu body, float2 xy, float attenuation)
{
    float3 offset = 0;
    float2 slope = 0;
    float normalZ = 0;
    for (uint i = 0; i < body.waveCount; ++i)
    {
        AgesWaterWave w = _AgesWaterWaves[body.waveFirst + i];
        float k = 6.28318530718 / w.wavelength;
        float pos = dot(xy, w.direction) * k - w.phase;
        float s, c;
        sincos(pos, s, c);
        float wKA = w.amplitude * k;
        float q = w.steepness / k;                       // Q * Amplitude, in metres
        float2 horizontal = -q * s * w.direction;        // (forward, right)
        offset += float3(horizontal.y, c * w.amplitude, horizontal.x);
        slope += s * wKA * w.direction;
        normalZ += c * w.steepness * saturate((w.amplitude * AGES_WATER_SteepnessThreshold) / w.wavelength);
    }
    AgesWaveOutput o;
    o.offset = offset * attenuation;
    // FinalizeNormalNew: the vertical term is inverted after summing.
    float3 n = normalize(float3(slope * attenuation, 1.0 - normalZ * attenuation)); // (forward, right, up)
    o.normal = float3(n.y, n.z, n.x);
    return o;
}

// ComputeWaveDepthAttenuationFactorNew: matches the CPU's wave_attenuation.
float AgesWaterWaveAttenuation(AgesWaterBodyGpu body, float waterDepth)
{
    float total = saturate((float)body.waveCount);
    float strength = exp(-max(waterDepth, 0.0) / (body.targetWaveMaskDepth * 0.5));
    return saturate(1.0 - strength) * total;
}

#endif
