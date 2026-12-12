// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The resources the virtual-texture shaders read. Plain HLSL: an engine either
// uses these declarations as they are or defines the macros first.
#ifndef AGES_VT_BINDINGS_HLSL
#define AGES_VT_BINDINGS_HLSL

#include "Generated/ages_vt_constants.g.hlsl"

#ifndef AGES_VT_DECLARE_RESOURCES
#define AGES_VT_DECLARE_RESOURCES 1
// One block per texture, indexed by its table id.
StructuredBuffer<AgesVtGpuTexture> _AgesVtConstants;
// The texture bound for sampling: its table id, whether it is usable, its contents.
uint _AgesVtTextureIndex;
uint _AgesVtValid;
uint _AgesVtContents;
// What the constants are relative to.
float3 _AgesVtRenderOrigin;
// For a feedback target smaller than the screen: -log2 of the ratio.
float _AgesVtFeedbackMipBias;
// 1: tint surfaces by the level of the page they show.
uint _AgesVtShowLevels;
Texture2D<uint> _AgesVtPageTable;
Texture2D _AgesVtAtlas0;
Texture2D _AgesVtAtlas1;
SamplerState sampler_linear_clamp_aniso8;
#endif

#endif
