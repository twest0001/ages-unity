// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Every scene input of the sslight shaders. An engine overrides any macro by
// defining it BEFORE including a sslight file. All pixel coordinates are viewport
// pixels (the viewport starts at 0,0 of each buffer), texture row 0 first.
#ifndef AGES_SSLIGHT_BINDINGS_HLSL
#define AGES_SSLIGHT_BINDINGS_HLSL

#include "ages_sslight_constants.hlsl"

SamplerState sampler_PointClamp;
SamplerState sampler_LinearClamp;

// Device depth of the opaque scene.
#ifndef AGES_SSLIGHT_LOAD_DEPTH
Texture2D<float> AgesSS_DepthTexture;
#define AGES_SSLIGHT_LOAD_DEPTH(p) AgesSS_DepthTexture.Load(int3(p, 0)).r
#endif

// Default surface buffer: xyz view-space normal (x right, y up, z forward),
// w perceptual roughness. A host with another G-buffer overrides both macros.
#if !defined(AGES_SSLIGHT_LOAD_VIEW_NORMAL) || !defined(AGES_SSLIGHT_LOAD_ROUGHNESS)
Texture2D<float4> AgesSS_NormalRoughnessTexture;
#endif
#ifndef AGES_SSLIGHT_LOAD_VIEW_NORMAL
#define AGES_SSLIGHT_LOAD_VIEW_NORMAL(p) normalize(AgesSS_NormalRoughnessTexture.Load(int3(p, 0)).xyz)
#endif
#ifndef AGES_SSLIGHT_LOAD_ROUGHNESS
#define AGES_SSLIGHT_LOAD_ROUGHNESS(p) AgesSS_NormalRoughnessTexture.Load(int3(p, 0)).w
#endif

// Last frame's opaque colour.
#ifndef AGES_SSLIGHT_SAMPLE_PREV_COLOR
Texture2D<float4> AgesSS_PrevColorTexture;
#define AGES_SSLIGHT_SAMPLE_PREV_COLOR(uv) AgesSS_PrevColorTexture.SampleLevel(sampler_LinearClamp, uv, 0)
#endif

// Motion vectors are optional: uv now minus uv last frame. Without them the
// camera motion in clip_to_prev_clip is used.
#if defined(AGES_SSLIGHT_MOTION_VECTORS) && !defined(AGES_SSLIGHT_LOAD_MOTION)
Texture2D<float2> AgesSS_MotionTexture;
#define AGES_SSLIGHT_LOAD_MOTION(p) AgesSS_MotionTexture.Load(int3(p, 0)).xy
#endif

#endif
