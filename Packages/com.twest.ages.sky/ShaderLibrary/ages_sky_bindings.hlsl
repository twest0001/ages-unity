// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Every GPU resource of the sky shaders, by fixed name, plus the hooks an
// engine implements. The sky kernels declare nothing else, so a binding only
// has to know this file.
//
// An engine changes how resources are declared or sampled by defining any of the
// macros below BEFORE including a sky file.
#ifndef AGES_SKY_BINDINGS_HLSL
#define AGES_SKY_BINDINGS_HLSL

#include "Generated/ages_sky_constants.g.hlsl"

// ---- declaration and sampling macros ---------------------------------------

#ifndef AGES_SKY_TEXTURE2D
#define AGES_SKY_TEXTURE2D(name) Texture2D<float4> name
#endif
#ifndef AGES_SKY_TEXTURE2D_T
#define AGES_SKY_TEXTURE2D_T(type, name) Texture2D<type> name
#endif
#ifndef AGES_SKY_TEXTURE2D_ARRAY_T
#define AGES_SKY_TEXTURE2D_ARRAY_T(type, name) Texture2DArray<type> name
#endif
#ifndef AGES_SKY_TEXTURE3D
#define AGES_SKY_TEXTURE3D(name) Texture3D<float4> name
#endif
#ifndef AGES_SKY_TEXTURE3D_T
#define AGES_SKY_TEXTURE3D_T(type, name) Texture3D<type> name
#endif
#ifndef AGES_SKY_TEXTURECUBE
#define AGES_SKY_TEXTURECUBE(name) TextureCube<float4> name
#endif
#ifndef AGES_SKY_RWTEXTURE2D
#define AGES_SKY_RWTEXTURE2D(name) RWTexture2D<float4> name
#endif
#ifndef AGES_SKY_RWTEXTURE2D_T
#define AGES_SKY_RWTEXTURE2D_T(type, name) RWTexture2D<type> name
#endif
#ifndef AGES_SKY_RWTEXTURE2D_ARRAY_T
#define AGES_SKY_RWTEXTURE2D_ARRAY_T(type, name) RWTexture2DArray<type> name
#endif
#ifndef AGES_SKY_RWTEXTURE3D
#define AGES_SKY_RWTEXTURE3D(name) RWTexture3D<float4> name
#endif
#ifndef AGES_SKY_RWTEXTURE3D_T
#define AGES_SKY_RWTEXTURE3D_T(type, name) RWTexture3D<type> name
#endif
#ifndef AGES_SKY_STRUCTURED_BUFFER
#define AGES_SKY_STRUCTURED_BUFFER(type, name) StructuredBuffer<type> name
#endif
#ifndef AGES_SKY_RWSTRUCTURED_BUFFER
#define AGES_SKY_RWSTRUCTURED_BUFFER(type, name) RWStructuredBuffer<type> name
#endif
#ifndef AGES_SKY_RWBYTEADDRESS_BUFFER
#define AGES_SKY_RWBYTEADDRESS_BUFFER(name) RWByteAddressBuffer name
#endif
#ifndef AGES_SKY_SAMPLER
#define AGES_SKY_SAMPLER(name) SamplerState name
#endif
#ifndef AGES_SKY_SAMPLE_LEVEL
#define AGES_SKY_SAMPLE_LEVEL(tex, smp, uv, lod) (tex).SampleLevel(smp, uv, lod)
#endif
#ifndef AGES_SKY_LOAD
#define AGES_SKY_LOAD(tex, coord) (tex).Load(coord)
#endif

// ---- samplers ----------------------------------------------------------------
// Filter and address mode are part of the name, which Unity reads directly.

AGES_SKY_SAMPLER(AgesSkyLinearClampSampler);
AGES_SKY_SAMPLER(AgesSkyPointClampSampler);
AGES_SKY_SAMPLER(AgesSkyLinearRepeatSampler);

// ---- look-up tables and frame textures (read) --------------------------------

AGES_SKY_TEXTURE2D(AgesSkyTransmittanceLut);          // rgb transmittance to space (sqrt-encoded if RGBA8)
AGES_SKY_TEXTURE2D(AgesSkyMultiScatteringLut);        // rgb multi-scattered luminance
AGES_SKY_TEXTURE2D(AgesSkyViewLut);                   // sky-view: rgb luminance
AGES_SKY_TEXTURE3D(AgesSkyApVolume);                  // aerial perspective: rgb in-scatter, a mean transmittance
AGES_SKY_STRUCTURED_BUFFER(float4, AgesSkyDistantSkyLight); // [0].rgb mean sky luminance at altitude
AGES_SKY_TEXTURE3D(AgesSkyFogVolume);                 // integrated volumetric fog: rgb in-scatter, a transmittance
AGES_SKY_TEXTURE2D(AgesSkyCloudShadow0);              // cloud shadow map, light 0
AGES_SKY_TEXTURE2D(AgesSkyCloudShadow1);              // cloud shadow map, light 1
AGES_SKY_TEXTURE2D(AgesSkyCloudSkyAo);                // cloud sky ambient occlusion
AGES_SKY_TEXTURE2D(AgesSkyBlueNoise);                 // tiling blue noise
AGES_SKY_TEXTURECUBE(AgesSkyFogInscatteringCubemap);  // height fog inscattering cubemap (optional)

#ifndef AGES_SKY_CUSTOM_SCENE_DEPTH
AGES_SKY_TEXTURE2D_T(float, AgesSkySceneDepth);       // raw device depth of the opaque pass, buffer-sized
#define AGES_SKY_LOAD_SCENE_DEPTH(pixel) AGES_SKY_LOAD(AgesSkySceneDepth, int3(pixel, 0)).x
#endif

// ---- volumetric fog and local fog volumes ------------------------------------

AGES_SKY_TEXTURE3D(AgesSkyFogVBufferA);               // scattering rgb, extinction a
AGES_SKY_TEXTURE3D(AgesSkyFogVBufferB);               // emissive rgb
AGES_SKY_TEXTURE3D(AgesSkyFogLightScattering);        // this frame's lit froxels
AGES_SKY_TEXTURE3D(AgesSkyFogLightScatteringHistory); // last frame's lit froxels
AGES_SKY_TEXTURE2D_T(float, AgesSkyFogConservativeDepth);     // per froxel column, furthest raw depth
AGES_SKY_TEXTURE2D_T(float, AgesSkyFogPrevConservativeDepth);
AGES_SKY_STRUCTURED_BUFFER(AgesSkyGpuFogVolume, AgesSkyLocalFogInstances);
AGES_SKY_TEXTURE2D_ARRAY_T(uint, AgesSkyLocalFogTiles);       // slice 0 count, 1.. instance indices
AGES_SKY_STRUCTURED_BUFFER(uint, AgesSkyLocalFogTileList);     // occupied tiles, x | y << 16 (splat)

// ---- outputs ------------------------------------------------------------------

AGES_SKY_RWTEXTURE2D(AgesSkyTransmittanceLutUav);
AGES_SKY_RWTEXTURE2D(AgesSkyMultiScatteringLutUav);
AGES_SKY_RWTEXTURE2D(AgesSkyViewLutUav);
AGES_SKY_RWTEXTURE3D(AgesSkyApVolumeUav);
AGES_SKY_RWSTRUCTURED_BUFFER(float4, AgesSkyDistantSkyLightUav);
AGES_SKY_RWTEXTURE3D(AgesSkyFogVBufferAUav);
AGES_SKY_RWTEXTURE3D(AgesSkyFogVBufferBUav);
AGES_SKY_RWTEXTURE3D(AgesSkyFogLightScatteringUav);
AGES_SKY_RWTEXTURE3D(AgesSkyFogVolumeUav);
AGES_SKY_RWTEXTURE2D_T(float, AgesSkyFogConservativeDepthUav);
AGES_SKY_RWTEXTURE2D_ARRAY_T(uint, AgesSkyLocalFogTilesUav);
AGES_SKY_RWSTRUCTURED_BUFFER(uint, AgesSkyLocalFogTileListUav);
AGES_SKY_RWBYTEADDRESS_BUFFER(AgesSkyLocalFogDrawArgsUav);    // 4 uints: indirect draw of the splat

// ---- engine hooks ---------------------------------------------------------------
// To implement one, define its AGES_SKY_CUSTOM_* macro and provide the function
// before including a sky kernel file.

// Visibility of atmosphere light `lightIndex` at a camera-relative position:
// 1 lit, 0 shadowed. Typically the engine's directional-light shadow cascades.
#ifndef AGES_SKY_CUSTOM_LIGHT_SHADOW
float ages_sky_sample_light_shadow(float3 positionCR, uint lightIndex)
{
    return 1.0;
}
#endif

// Transmittance of the cloud layer toward atmosphere light `lightIndex`
// (1 = no cloud). The cloud shader library provides it when clouds are on.
#ifndef AGES_SKY_CUSTOM_CLOUD_SHADOW
float ages_sky_sample_cloud_shadow(float3 positionCR, uint lightIndex)
{
    return 1.0;
}
#endif

// Share of the sky's light that reaches a position under the cloud layer
// (cloud sky ambient occlusion).
#ifndef AGES_SKY_CUSTOM_CLOUD_SKY_AO
float ages_sky_sample_cloud_sky_ao(float3 positionCR)
{
    return 1.0;
}
#endif

// The sky light as linear spherical harmonics per colour channel: the diffuse
// irradiance / pi arriving from unit direction n (host axes) is
// dot(c.xyz, n) + c.w. Same layout as Unity's unity_SHAr/g/b.
struct AgesSkyLightSH
{
    float4 r;
    float4 g;
    float4 b;
};

#ifndef AGES_SKY_CUSTOM_SKY_LIGHT
AgesSkyLightSH ages_sky_sky_light_sh()
{
    AgesSkyLightSH sh;
    sh.r = 0.0;
    sh.g = 0.0;
    sh.b = 0.0;
    return sh;
}
#endif

// Point and spot lights for volumetric fog (permutation
// AGES_SKY_VFOG_USE_LOCAL_LIGHTS). The engine owns the light list, its culling,
// attenuation and shadows.
struct AgesSkyLocalLight
{
    float3 directionToLight; // unit
    float3 illuminance;      // rgb arriving at the point after distance and cone
                             // attenuation, shadow and the light's volumetric
                             // scattering intensity
};

struct AgesSkyLocalLightQuery
{
    float3 positionCR;
    float2 pixelPos;          // the froxel centre on screen
    float distanceBiasSqr;    // clamp inverse-square falloff to 1/max(d^2, this), host units^2
    float softFadeDistance;   // width of the optional spot/rect edge fade, host units; 0 = off
};

#ifndef AGES_SKY_CUSTOM_LOCAL_LIGHTS
uint ages_sky_local_light_count(AgesSkyLocalLightQuery query)
{
    return 0;
}

AgesSkyLocalLight ages_sky_local_light(AgesSkyLocalLightQuery query, uint index)
{
    AgesSkyLocalLight light;
    light.directionToLight = 0.0;
    light.illuminance = 0.0;
    return light;
}
#endif

#endif
