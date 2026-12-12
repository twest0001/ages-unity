// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// HLSL twin of ages_manylight_gpu_constants (native/systems/manylight/include/ages/ages_manylight.h).
// Only float4 / uint4 / float4x4, so the C layout is the cbuffer layout. Hand-written: keep the two in step.
#ifndef AGES_MANYLIGHT_CONSTANTS_HLSL
#define AGES_MANYLIGHT_CONSTANTS_HLSL

cbuffer AgesManyLightConstants
{
    float4x4 AgesML_WorldCrToClip;
    float4x4 AgesML_ClipToWorldCr;
    float4x4 AgesML_PrevWorldCrToClip;
    float4 AgesML_CameraForwardNear; // xyz forward, w near plane
    float4 AgesML_ViewSize;          // width, height, 1/width, 1/height
    float4 AgesML_DownsampledSize;   // width, height, 1/width, 1/height
    uint4  AgesML_SampleLayout;      // downsample x, y; samples per pixel x, y
    uint4  AgesML_Grid;              // cells x, y, z; cell stride in words
    float4 AgesML_GridZ;             // pixels per cell, z scale, z bias, max lights per cell
    uint4  AgesML_Counts;            // lights, state frame index, flags | features << 16, 0
    float4 AgesML_Sampling;          // min weight, hidden weight, hidden weight on history miss, pre-exposure
    float4 AgesML_Shading;           // max weight, max weight hidden, previous pre-exposure, 0
    float4 AgesML_Temporal;          // min frames on miss, max frames, clamp scale, history distance
    float4 AgesML_Spatial;           // depth weight scale, radius, samples, max disocclusion frames
    float4 AgesML_Spatial2;          // diffuse scale, specular scale, history stddev threshold, 0
    float4 AgesML_ScreenTrace;       // iterations, max distance, thickness, normal bias
    uint4  AgesML_Hash;              // light-history tiles x, y; previous tiles x, y
};

// AgesML_Counts.z
#define AGES_ML_CLIP_DEPTH_ZERO_TO_ONE (1u << 0)
#define AGES_ML_CLIP_REVERSED_Z        (1u << 1)
#define AGES_ML_CLIP_UV_Y_DOWN         (1u << 2)
#define AGES_ML_HISTORY_VALID          (1u << 9)
#define AGES_ML_FEATURE_SHIFT          16u
#define AGES_ML_FEATURE_GUIDE_BY_HISTORY (1u << 0)
#define AGES_ML_FEATURE_TEMPORAL         (1u << 1)
#define AGES_ML_FEATURE_SPATIAL          (1u << 2)
#define AGES_ML_FEATURE_SCREEN_TRACES    (1u << 3)
#define AGES_ML_FEATURE_HARDWARE_RAYS    (1u << 4)
#define AGES_ML_FEATURE_SOFT_SHADOWS     (1u << 5)

bool AgesMLHasFeature(uint feature) { return (AgesML_Counts.z & (feature << AGES_ML_FEATURE_SHIFT)) != 0; }
uint AgesMLStateFrameIndex()        { return AgesML_Counts.y; }

#endif
