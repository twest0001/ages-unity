// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/StochasticLighting/StochasticLightingCommon.ush
// Original: Engine/Shaders/Private/StochasticLighting/StochasticLightingUpsample.ush
// Original: Engine/Shaders/Private/MegaLights/MegaLightsDenoiser.ush
// Original: Engine/Shaders/Private/MegaLights/MegaLightsTileClassification.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-pixel history record, history coordinate encoding, downsample jitter,
// tile bits and the small colour helpers the classification and denoise
// kernels share.
#ifndef AGES_ML_DENOISE_COMMON_HLSL
#define AGES_ML_DENOISE_COMMON_HLSL

#define AGES_ML_TILE_SIZE 8
#define AGES_ML_INVALID_PIXEL_DATA 0x30u
// Largest value an R11G11B10 float target holds: marks "no lighting here".
#define AGES_ML_INVALID_LIGHTING float3(65024.0, 65024.0, 64512.0)

#define AGES_ML_TILE_BIT_LIT 0x01u
#define AGES_ML_TILE_BIT_RECT 0x10u

// Set by the frame; the same value the sampling kernel jitters with.
uint _AgesMLStateFrameIndex;
// 1 or 2 per axis: full resolution, checkerboard (2,1) or half (2,2).
uint2 _AgesMLDownsample;

bool AgesMLIsLightingValid(float3 v)
{
    return !all(v == AGES_ML_INVALID_LIGHTING);
}

uint AgesMLPackTile(uint2 tile) { return tile.x | (tile.y << 16); }
uint2 AgesMLUnpackTile(uint packed) { return uint2(packed & 0xFFFFu, packed >> 16); }

uint2 AgesMLJitter2x1(uint2 downsampled)
{
    return uint2((downsampled.y + _AgesMLStateFrameIndex) % 2u, 0u);
}

uint2 AgesMLJitter2x2(uint2 downsampled)
{
    uint index = downsampled.x % 2u + downsampled.y * 2u + _AgesMLStateFrameIndex;
    // 4-rooks pattern
    return uint2((index & 0x02u) != 0u ? 1u : 0u, (index & 0x01u) != 0u ? 0u : 1u);
}

uint2 AgesMLSampleJitter(uint2 downsampled, uint2 factor)
{
    uint2 jitter = uint2(0u, 0u);
    if (factor.x != 1u)
        jitter = factor.y == 1u ? AgesMLJitter2x1(downsampled) : AgesMLJitter2x2(downsampled);
    return jitter;
}

// Weighted pick of one of four taps.
uint2 AgesMLStochasticBilinearOffset(float random, float4 weights)
{
    float4 sum;
    sum.x = weights.x;
    sum.y = sum.x + weights.y;
    sum.z = sum.y + weights.z;
    sum.w = sum.z + weights.w;
    random *= sum.w;
    uint2 offset = uint2(1u, 1u);
    if (random <= sum.x && weights.x > 0.0)
        offset = uint2(0u, 0u);
    else if (random <= sum.y && weights.y > 0.0)
        offset = uint2(1u, 0u);
    else if (random <= sum.z && weights.z > 0.0)
        offset = uint2(0u, 1u);
    return offset;
}

uint2 AgesMLEncodeHistoryCoord(float2 historyCoord, float2 subPixelGridSize)
{
    return (uint2)clamp(historyCoord * subPixelGridSize + 0.5, 0.0, 65535.0);
}

// xy: whole texel, zw: bilinear weights.
float4 AgesMLDecodeHistoryCoord(uint2 encoded, uint2 shift, float2 invSubPixelGridSize)
{
    uint2 whole = encoded >> shift;
    uint2 sub = encoded - (whole << shift);
    return float4(float2(whole), float2(sub) * invSubPixelGridSize);
}

// Packed pixel record: bits 0..3 valid history taps, 4..5 stochastic upsample
// offset, 6 offset valid, 7 whole bicubic footprint valid, 8 fallback offset
// (not stored: the target is 8 bits).
bool4 AgesMLHistoryTapValidity(uint packed)
{
    return bool4((packed & 1u) != 0u, (packed & 2u) != 0u, (packed & 4u) != 0u, (packed & 8u) != 0u);
}

uint AgesMLSetHistoryTapValidity(uint packed, bool4 valid)
{
    packed |= valid.x ? 1u : 0u;
    packed |= valid.y ? 2u : 0u;
    packed |= valid.z ? 4u : 0u;
    packed |= valid.w ? 8u : 0u;
    // The fallback offset is only used when there is no history at all.
    if ((packed & 0xFu) != 0u && (packed & 0x100u) != 0u)
        packed &= ~0x70u;
    return packed;
}

bool AgesMLAnyHistoryValid(uint packed) { return (packed & 0xFu) != 0u; }
bool AgesMLBicubicValid(uint packed) { return (packed & 0x80u) != 0u; }
bool AgesMLPixelDataValid(uint packed) { return packed != AGES_ML_INVALID_PIXEL_DATA; }
bool AgesMLHasStochasticSample(uint packed) { return (packed & 0x40u) != 0u; }
uint2 AgesMLStochasticSampleOffset(uint packed) { return uint2((packed >> 4) & 1u, (packed >> 5) & 1u); }

uint AgesMLSetStochasticSample(uint packed, uint2 offset, bool valid, bool fallback)
{
    if (valid)
    {
        packed |= offset.x << 4;
        packed |= offset.y << 5;
        packed |= 1u << 6;
        packed |= fallback ? 1u << 8 : 0u;
    }
    return packed;
}

float3 AgesMLRgbToYCoCg(float3 rgb)
{
    return float3(dot(rgb, float3(0.25, 0.5, 0.25)),
                  dot(rgb, float3(0.5, 0.0, -0.5)),
                  dot(rgb, float3(-0.25, 0.5, -0.25)));
}

float3 AgesMLYCoCgToRgb(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float AgesMLDenoiseLuma(float3 rgb) { return dot(rgb, float3(0.2126390059, 0.7151686788, 0.0721923154)); }

float AgesMLMaxFramesFromConfidence(float shadingConfidence, float temporalMaxFrames)
{
    return shadingConfidence > 0.0 ? 1.0 / (shadingConfidence * 0.5) : temporalMaxFrames;
}

// Frame count in an R8_UInt, in eighths.
uint AgesMLPackNumFrames(float x) { return (uint)(x * 8.0 + 0.5); }
float AgesMLUnpackNumFrames(float x) { return x / 8.0; }

#endif // AGES_ML_DENOISE_COMMON_HLSL
