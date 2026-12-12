// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages_tg_bindings.hlsl - the resources of every texture graph kernel. LEAD-OWNED
// CONTRACT (docs/systems/texgraph/DESIGN.md section 7). Engine-neutral.
//
// The cbuffer is ages_tg_constants (ages_texgraph.h), byte for byte: 432 bytes,
// flat (Unity compute cannot take nested structs in a cbuffer).
//
// A kernel declares nothing else for its inputs. The host binds every texture a
// compiled kernel references: unused slots get a 1x1 black dummy.
#ifndef AGES_TG_BINDINGS_HLSL
#define AGES_TG_BINDINGS_HLSL

cbuffer AgesTg
{
    float4 _TgSize;      // width, height, 1/width, 1/height of the full output
    uint4  _TgTile;      // x, y, width, height of this dispatch
    uint4  _TgInfo;      // seed, input masks, variant, pass index. Masks: bit k = input k
                         // is a constant; bit 8+k = input k is a single-channel texture
    float4 _TgConst[8];  // value of input k when it is a constant
    float4 _TgParam[16]; // parameter pins by slot; INT/BOOL/ENUM: asuint(_TgParam[i].x)
};

Texture2D<float4> _TgIn0;
Texture2D<float4> _TgIn1;
Texture2D<float4> _TgIn2;
Texture2D<float4> _TgIn3;
Texture2D<float4> _TgIn4;
Texture2D<float4> _TgIn5;
Texture2D<float4> _TgIn6;
Texture2D<float4> _TgIn7;
RWTexture2D<float4> _TgOut;

// Inline sampler names (Unity convention). Another host binds samplers with the
// same names: bilinear, with wrap, clamp and mirror addressing.
SamplerState sampler_LinearRepeat;
SamplerState sampler_LinearClamp;
SamplerState sampler_LinearMirror;

#define AGES_TG_THREADS 8
#define AGES_TG_IS_CONSTANT(k) (((_TgInfo.y >> (k)) & 1u) != 0u)

#define AGES_TG_IS_GRAY(k) (((_TgInfo.y >> (8 + (k))) & 1u) != 0u)

// A single-channel texture reads as (r, r, r, 1).
float4 ages_tg_expand(float4 v, bool gray) { return gray ? float4(v.rrr, 1.0f) : v; }

// Input k at uv with the given sampler, or its constant. k must be a literal.
#define AGES_TG_SAMPLE_WITH(k, s, uv) \
    (AGES_TG_IS_CONSTANT(k) ? _TgConst[k] : ages_tg_expand(_TgIn##k.SampleLevel(s, (uv), 0), AGES_TG_IS_GRAY(k)))
#define AGES_TG_SAMPLE(k, uv) AGES_TG_SAMPLE_WITH(k, sampler_LinearRepeat, uv)
#define AGES_TG_SAMPLE_GRAY(k, uv) (AGES_TG_SAMPLE(k, uv).r)

// Pixel coordinate in the full output and its uv, from SV_DispatchThreadID.
// Dispatch ceil(tile / AGES_TG_THREADS) groups; threads outside the tile return.
uint2  ages_tg_pixel(uint3 dtid)   { return _TgTile.xy + dtid.xy; }
bool   ages_tg_in_tile(uint3 dtid) { return dtid.x < _TgTile.z && dtid.y < _TgTile.w; }
float2 ages_tg_uv(uint2 pixel)     { return (float2(pixel) + 0.5f) * _TgSize.zw; }

uint  ages_tg_param_uint(uint slot) { return asuint(_TgParam[slot].x); }

#endif // AGES_TG_BINDINGS_HLSL
