// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/LightCulling.ush, Engine/Shaders/Private/MegaLights/MegaLights.ush, MegaLightsSampling.ush,
//           Engine/Shaders/Private/StochasticLighting/StochasticLightingUpsample.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Packed light samples and sample rays, and the mapping between sample,
// downsampled and screen coordinates. Every pass that reads samples uses this.
#ifndef AGES_ML_SAMPLE_COMMON_HLSL
#define AGES_ML_SAMPLE_COMMON_HLSL

#include "../../../ShaderLibrary/ages_manylight_constants.hlsl"
#include "../../../ShaderLibrary/ages_manylight_lights.hlsl"
#include "../../../ShaderLibrary/ages_manylight_random.hlsl"

#define AGES_ML_NO_LIGHT 0x7FFFu
#define AGES_ML_MAX_SAMPLES 4u
#define AGES_ML_HASH_TILE_SIZE 8u
// Largest half-float used for a stored weight or distance.
#define AGES_ML_MAX_PACKED_FLOAT 65000.0
// Marks pixels the denoiser must not use (R11G11B10 maximum).
#define AGES_ML_INVALID_LIGHTING float3(65024.0, 65024.0, 64512.0)

struct AgesMLSample
{
    uint  lightIndex;
    float weight;
    bool  visible;
    bool  guidedAsVisible;
};

struct AgesMLSampleRay
{
    float  distance_;  // distance travelled by the trace
    float2 uv;         // point on the emitter
    bool   completed;  // no (further) tracing needed
};

AgesMLSample AgesMLInitSample()
{
    AgesMLSample s;
    s.lightIndex = AGES_ML_NO_LIGHT;
    s.weight = 0.0;
    s.visible = false;
    s.guidedAsVisible = false;
    return s;
}

// bits 0..14 light, 15 casts volumetric shadow (always 1 here), 16 guided as visible,
// 17..30 half weight, 31 visible.
uint AgesMLPackSample(AgesMLSample s)
{
    uint packed = (s.lightIndex & 0x7FFFu) | (1u << 15);
    packed |= (f32tof16(min(s.weight, AGES_ML_MAX_PACKED_FLOAT)) & 0x7FFEu) << 16;
    packed |= s.guidedAsVisible ? (1u << 16) : 0u;
    packed |= s.visible ? (1u << 31) : 0u;
    return packed;
}

AgesMLSample AgesMLUnpackSample(uint packed)
{
    AgesMLSample s;
    s.lightIndex = packed & 0x7FFFu;
    s.weight = f16tof32((packed >> 16) & 0x7FFEu);
    s.guidedAsVisible = (packed & (1u << 16)) != 0;
    s.visible = (packed & (1u << 31)) != 0;
    return s;
}

// For trace passes: change only the visibility bit.
uint AgesMLSetSampleVisible(uint packed, bool visible)
{
    return visible ? (packed | (1u << 31)) : (packed & 0x7FFFFFFFu);
}

AgesMLSampleRay AgesMLInitSampleRay()
{
    AgesMLSampleRay r;
    r.distance_ = 0.0;
    r.uv = 0.5;
    r.completed = true;
    return r;
}

// bits 0..14 half distance, 15 completed, 16..21 u, 22..27 v.
uint AgesMLPackSampleRay(AgesMLSampleRay r)
{
    uint packed = f32tof16(min(r.distance_, AGES_ML_MAX_PACKED_FLOAT)) & 0x7FFFu;
    packed |= r.completed ? (1u << 15) : 0u;
    packed |= uint(r.uv.x * 63.0 + 0.5) << 16;
    packed |= uint(r.uv.y * 63.0 + 0.5) << 22;
    return packed;
}

AgesMLSampleRay AgesMLUnpackSampleRay(uint packed)
{
    AgesMLSampleRay r;
    r.distance_ = f16tof32(packed & 0x7FFFu);
    r.completed = (packed & (1u << 15)) != 0;
    r.uv = float2((packed >> 16) & 63u, (packed >> 22) & 63u) / 63.0;
    return r;
}

// Which full-resolution pixel a downsampled pixel samples this frame.
uint2 AgesMLDownsampleJitter(uint2 ds)
{
    uint2 jitter = 0;
    uint frameIndex = AgesMLStateFrameIndex();
    if (AgesML_SampleLayout.x != 1u)
    {
        if (AgesML_SampleLayout.y != 1u)
        {
            // 4-rooks pattern
            uint linearIndex = ds.x % 2u + ds.y * 2u + frameIndex;
            jitter.x = (linearIndex & 2u) ? 1u : 0u;
            jitter.y = (linearIndex & 1u) ? 0u : 1u;
        }
        else
        {
            jitter.x = (ds.y + frameIndex) % 2u; // checkerboard
        }
    }
    return jitter;
}

uint2 AgesMLDownsampledToPixel(uint2 ds)
{
    uint2 pixel = ds * AgesML_SampleLayout.xy + AgesMLDownsampleJitter(ds);
    return min(pixel, uint2(AgesML_ViewSize.xy) - 1u);
}

// 0 at or below `threshold`, close to 1 from a few times above it
// (LightCulling.ush, SmoothFalloffMask).
float AgesMLSmoothFalloffMask(float x, float threshold)
{
    float result = 1.0;
    if (x > 0.0)
    {
        float normalized = threshold / x;
        normalized *= normalized;
        normalized *= normalized;
        float mask = saturate(1.0 - normalized);
        result = mask * mask;
    }
    return result;
}

uint AgesMLSamplesPerPixel() { return min(AgesML_SampleLayout.z * AgesML_SampleLayout.w, AGES_ML_MAX_SAMPLES); }

uint2 AgesMLSampleCoord(uint2 ds, uint sampleIndex)
{
    uint columns = AgesML_SampleLayout.z;
    return ds * AgesML_SampleLayout.zw + uint2(sampleIndex % columns, sampleIndex / columns);
}

#endif
