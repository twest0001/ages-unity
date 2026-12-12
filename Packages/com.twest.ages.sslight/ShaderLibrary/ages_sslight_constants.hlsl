// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages_sslight_gpu_constants (native/systems/sslight/include/ages/ages_sslight.h),
// 768 bytes, field for field. HAND-WRITTEN: scripts/gen_sslight_hlsl.py (track C)
// is to generate this from the header; until then a layout change is made twice.
// Flat on purpose (no structs inside the cbuffer); every field is 16-byte aligned.
#ifndef AGES_SSLIGHT_CONSTANTS_HLSL
#define AGES_SSLIGHT_CONSTANTS_HLSL

#define AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE (1u << 0)
#define AGES_SSLIGHT_CLIP_REVERSED_Z        (1u << 1)
#define AGES_SSLIGHT_CLIP_UV_Y_DOWN         (1u << 2)
#define AGES_SSLIGHT_CLIP_ORTHOGRAPHIC      (1u << 3)
#define AGES_SSLIGHT_SHADOW_INTENSITY_BY_DEPTH 1
#define AGES_SSLIGHT_SHADOW_LENGTH_IN_WORLD (1u << 1)

cbuffer AgesSslight
{
    column_major float4x4 AgesSS_CrToView;
    column_major float4x4 AgesSS_ViewToClip;     // jittered
    column_major float4x4 AgesSS_ClipToView;
    column_major float4x4 AgesSS_ViewToCr;
    column_major float4x4 AgesSS_ClipToPrevClip; // unjittered
    float4 AgesSS_Viewport;   // w, h, 1/w, 1/h
    float4 AgesSS_Buffer;
    float4 AgesSS_Depth;      // view_z = 1/(x*d + y); ortho x*d + y. z ortho, w far device depth
    float4 AgesSS_Unproject;
    float4 AgesSS_Jitter;     // xy this frame, zw previous (pixels)
    float4 AgesSS_Scales;     // x pre-exposure, y 1/x, z previous, w metres to world
    uint4  AgesSS_Frame;      // x index, y index mod 8, z clip flags, w passes

    float4 AgesSS_HzbScale;   // xy viewport uv -> hzb uv, zw 1/hzb size
    uint4  AgesSS_HzbInfo;    // x width, y height, z mips

    float4 AgesSS_GtaoParams[5];
    float4 AgesSS_AoParams;
    float4 AgesSS_AoFade;
    uint4  AgesSS_AoInfo;

    float4 AgesSS_ShadowParams;    // x thickness, y bilinear threshold, z contrast, w steps
    float4 AgesSS_ShadowIntensity; // x casting, y non casting, z fade start, w 1/fade length
    float4 AgesSS_ShadowLights[4]; // view space direction or position, w length (<0 positional)
    uint4  AgesSS_ShadowInfo;      // x light count, y intensity mode, z flags

    float4 AgesSS_SsrParams;  // x intensity, y roughness mask scale, z frame random, w temporal
    uint4  AgesSS_SsrInfo;    // x quality, y steps, z rays, w flags

    float4 AgesSS_SssParams;  // x scale, y pixels per unit at depth 1, z world units per cm
    uint4  AgesSS_SssInfo;    // x kernel row offset, y kernel size, z flags, w profile rows
};

#endif
