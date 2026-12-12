// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Every GPU resource of the cloud shaders that ages_sky_bindings.hlsl does not
// already declare. Same rules: fixed names, declared through the AGES_SKY_*
// macros so an engine can redefine them.
//
// A kernel only references the resources of its own pass; the compiler drops
// the rest.
#ifndef AGES_SKY_CLOUD_BINDINGS_HLSL
#define AGES_SKY_CLOUD_BINDINGS_HLSL

#include "../ages_sky_bindings.hlsl"

// ---- density model inputs (tiling, sampled with AgesSkyLinearRepeatSampler) ----

AGES_SKY_TEXTURE3D(AgesSkyCloudShapeNoise);     // r: Perlin-Worley, 128^3
AGES_SKY_TEXTURE3D(AgesSkyCloudDetailNoise);    // r: Worley, 32^3
AGES_SKY_TEXTURE2D(AgesSkyCloudCoverageMap);    // r: coverage

// ---- noise regeneration --------------------------------------------------------

AGES_SKY_STRUCTURED_BUFFER(uint, AgesSkyCloudNoiseSeed); // [0] ages_sky_cloud_model.seed
AGES_SKY_RWTEXTURE3D_T(float, AgesSkyCloudShapeNoiseUav);
AGES_SKY_RWTEXTURE3D_T(float, AgesSkyCloudDetailNoiseUav);
AGES_SKY_RWTEXTURE2D_T(float, AgesSkyCloudCoverageMapUav);

// ---- empty space skipping (AGES_SKY_CLOUD_SKIP_EMPTY_SPACE) -----------------------
// One texel per screen tile, km from the camera before which the tile is empty.
// An R16F texture, 32 x 32.

AGES_SKY_RWTEXTURE2D_T(float, AgesSkyCloudStartDistanceUav);
AGES_SKY_TEXTURE2D(AgesSkyCloudStartDistance);

// ---- local lights (AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS) ----------------------------
// The clouds use the engine's local light hook (ages_sky_bindings.hlsl) and also
// march toward each light, so an engine that defines AGES_SKY_CUSTOM_LOCAL_LIGHTS
// provides the distance to it (host units) as well.

#ifndef AGES_SKY_CUSTOM_LOCAL_LIGHTS
float ages_sky_local_light_distance(AgesSkyLocalLightQuery query, uint index)
{
    return 0.0;
}
#endif

// ---- ray march outputs (trace resolution) and their reads ------------------------
// Colour: rgb pre-exposed luminance, a transmittance. Depth, km: x cloud front,
// y scene (furthest), z closest scene, w furthest scene.

AGES_SKY_RWTEXTURE2D(AgesSkyCloudTraceUav);
AGES_SKY_RWTEXTURE2D(AgesSkyCloudTraceSecondaryUav); // clouds in front of the closest depth
AGES_SKY_RWTEXTURE2D(AgesSkyCloudTraceDepthUav);
AGES_SKY_TEXTURE2D(AgesSkyCloudTrace);
AGES_SKY_TEXTURE2D(AgesSkyCloudTraceSecondary);
AGES_SKY_TEXTURE2D(AgesSkyCloudTraceDepth);

// ---- reconstruction (reconstruct resolution, ping-ponged per view) --------------

AGES_SKY_TEXTURE2D(AgesSkyCloudHistory);
AGES_SKY_TEXTURE2D(AgesSkyCloudHistorySecondary);
AGES_SKY_TEXTURE2D(AgesSkyCloudHistoryDepth);
AGES_SKY_RWTEXTURE2D(AgesSkyCloudReconstructUav);
AGES_SKY_RWTEXTURE2D(AgesSkyCloudReconstructSecondaryUav);
AGES_SKY_RWTEXTURE2D(AgesSkyCloudReconstructDepthUav);

// ---- composition over the scene --------------------------------------------------
// Render target modes 0 and 2 bind the reconstruction targets here, modes 1 and
// 3 the trace targets.

AGES_SKY_TEXTURE2D(AgesSkyCloudColor);
AGES_SKY_TEXTURE2D(AgesSkyCloudSecondary);
AGES_SKY_TEXTURE2D(AgesSkyCloudDepth);

// ---- cloud shadow maps and sky occlusion ----------------------------------------
// Texels: r front depth km, g mean extinction 1/m, b max optical depth.

AGES_SKY_TEXTURE2D(AgesSkyCloudShadowSource);        // input of the filter and temporal kernels
AGES_SKY_RWTEXTURE2D(AgesSkyCloudShadowUav);         // output of every shadow kernel
AGES_SKY_TEXTURE2D(AgesSkyCloudShadowHistory);       // last frame's temporal result
AGES_SKY_STRUCTURED_BUFFER(float4, AgesSkyCloudShadowState);      // last frame's light frame, 8 float4
AGES_SKY_RWSTRUCTURED_BUFFER(float4, AgesSkyCloudShadowStateUav); // this frame's, written after the temporal pass

#endif
