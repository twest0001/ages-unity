// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HLSL twin of the GPU records in ages_volume.h and the resources the URP feature
// binds (docs/systems/volume/tracks/COMMON.md). Hand-written until
// scripts/gen_volume_hlsl.py exists: keep it in step with the header.
#ifndef AGES_VOLUME_BINDINGS_HLSL
#define AGES_VOLUME_BINDINGS_HLSL

// ages_volume_gpu_view (304 bytes). Flat: Unity compute rejects nested structs.
cbuffer AgesVolumeView
{
    float4x4 _AgesVolumeCrToClip;
    float4x4 _AgesVolumeClipToCr;
    float4x4 _AgesVolumePrevCrToClip;
    float4 _AgesVolumeViewport;
    float4 _AgesVolumeMarchSize;
    float4 _AgesVolumeJitter;
    float4 _AgesVolumeExposure;   // pre-exposure, 1/pre, near, metres per host unit
    float4 _AgesVolumeSteps;      // max march, max shadow, step voxels, shadow step voxels
    float4 _AgesVolumeCacheParams;// atlas dim, divisor, min transmittance, 0
    uint4  _AgesVolumeCounts;     // instances, lights, frame index, clip flags
};

struct AgesVolumeInstance // ages_volume_gpu_instance, 320 bytes
{
    float4 worldToVoxel[3];
    float4 voxelToWorld[3];
    uint4  voxels;
    uint4  pageBaseA[2];
    uint4  pageBaseB[2];
    float4 fallbackA;
    float4 fallbackB;
    uint4  mapping;
    float4 density;               // extinction per host unit, phase g, frame lerp, step scale
    float4 albedoTempScale;
    float4 emissionTempBias;
    float4 emission;              // scale, max density, finest mip, 0
    float4 cacheOrigin;
    float4 cacheSize;
};

struct AgesVolumeLight // ages_volume_gpu_light, 64 bytes
{
    float4 positionInvRange;
    float4 directionType;
    float4 colorSourceRadius;
    float4 cone;
};

StructuredBuffer<AgesVolumeInstance> _AgesVolumeInstances;
StructuredBuffer<AgesVolumeLight> _AgesVolumeLights;
StructuredBuffer<uint> _AgesVolumePages;
Texture3D<float4> _AgesVolumeAtlasA;
Texture3D<float4> _AgesVolumeAtlasB;
SamplerState sampler_linear_clamp;

#endif
