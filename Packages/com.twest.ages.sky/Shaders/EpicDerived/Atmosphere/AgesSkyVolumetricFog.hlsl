// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricFog.usf, Engine/Shaders/Private/Froxel/FroxelGrid.ush,
//           Engine/Shaders/Private/HeightFogCommon.ush (history volume UV)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Froxel volumetric fog, three kernels in dispatch order:
//   AgesSkyFogMaterialSetupCS     height fog -> scattering/extinction and emissive
//   AgesSkyFogLightScatteringCS   atmosphere lights + sky light, temporal blend
//   AgesSkyFogFinalIntegrationCS  front-to-back integration into the fog volume
// Dispatch each over view_grid.xyz (integration over view_grid.xy).
//
// Changes: froxels map to pixels through the grid pixel size, so a froxel column
// is registered with the texels the composite samples even when the view is not
// a multiple of it; positions are camera-relative in host units with height
// measured along the up axis; both atmosphere lights are injected; shadows,
// cloud shadows and the sky light come through the sky shader hooks; the
// history fix-up loads texels instead of gathering; a per-froxel random jitter
// (multiplier 0 by default) is not ported; the integration's divide guard is
// smaller because extinction here is per host unit.
//
// Permutation macros:
//   AGES_SKY_VFOG_USE_CONSERVATIVE_DEPTH  skip froxels behind the scene depth
//   AGES_SKY_VFOG_SUPER_SAMPLING          supersample froxels without history
//   AGES_SKY_VFOG_HEIGHT_FOG_COLORS       light colours from the height fog
//                                         (height fog flag AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS)
//   AGES_SKY_VFOG_USE_LOCAL_FOG          local fog volumes in the medium (needs
//                                         the tile culling to have run)
//   AGES_SKY_VFOG_USE_LOCAL_LIGHTS        point and spot lights from the engine hook
//   AGES_SKY_SAMPLE_CLOUD_SHADOW, AGES_SKY_FOG_MATCHES_VFOG

#ifndef AGES_SKY_VOLUMETRIC_FOG_HLSL
#define AGES_SKY_VOLUMETRIC_FOG_HLSL

#ifndef AGES_SKY_VFOG_USE_CONSERVATIVE_DEPTH
#define AGES_SKY_VFOG_USE_CONSERVATIVE_DEPTH 1
#endif
#ifndef AGES_SKY_VFOG_SUPER_SAMPLING
#define AGES_SKY_VFOG_SUPER_SAMPLING 1
#endif
#ifndef AGES_SKY_VFOG_HEIGHT_FOG_COLORS
#define AGES_SKY_VFOG_HEIGHT_FOG_COLORS 0
#endif
#ifndef AGES_SKY_VFOG_USE_LOCAL_FOG
#define AGES_SKY_VFOG_USE_LOCAL_FOG 0
#endif
#ifndef AGES_SKY_VFOG_USE_LOCAL_LIGHTS
#define AGES_SKY_VFOG_USE_LOCAL_LIGHTS 0
#endif
#ifndef AGES_SKY_SAMPLE_CLOUD_SHADOW
#define AGES_SKY_SAMPLE_CLOUD_SHADOW 0
#endif

#include "AgesSkyHeightFogCommon.hlsl"
#include "AgesSkyParticipatingMedia.hlsl"
#if AGES_SKY_VFOG_USE_LOCAL_FOG
#include "AgesSkyLocalFogCommon.hlsl"
#endif

// AGES-VARIANT AGES_SKY_VFOG_HEIGHT_FOG_COLORS=1 AGES_SKY_SAMPLE_CLOUD_SHADOW=1 AGES_SKY_FOG_MATCHES_VFOG=1
// AGES-VARIANT AGES_SKY_VFOG_USE_CONSERVATIVE_DEPTH=0 AGES_SKY_VFOG_SUPER_SAMPLING=0
// AGES-VARIANT AGES_SKY_VFOG_USE_LOCAL_FOG=1 AGES_SKY_VFOG_USE_LOCAL_LIGHTS=1

#define AGES_SKY_VFOG_MAX_VALUE 65504.0 // largest half float

// ---- froxel grid ----------------------------------------------------------------

// Camera-relative position of a point in froxel `cell` (`offset` 0..1 within
// it), without temporal-AA jitter.
// Returns through ages_result so the function has one return.
void AgesSkyFroxelPositionBody(uint3 cell, float3 offset, out float viewDepth, inout float3 ages_result)
{
    float2 uv = (float2(cell.xy) + offset.xy) * float(AgesSky.volumetric_fog.view_grid.w) * AgesSky.view.viewport.zw;
    float slice = max(float(cell.z) + offset.z, 0.0); // AGES-AXIS-OK: froxel depth axis
    viewDepth = AgesSkyDepthFromZSlice(AgesSky.volumetric_fog.grid_z_params.xyz, slice);

    float3 onNearPlane = AgesSkyPositionFromDepth(uv, AgesSkyNearRawDepth(), AgesSky.view.clip_to_cr_unjittered);
    if (AgesSkyIsOrthographic())
    {
        { ages_result = onNearPlane + AgesSky.view.view_forward.xyz * (viewDepth - AgesSkyViewDepth(onNearPlane)); return; }
    }
    { ages_result = onNearPlane * (viewDepth / AgesSkyViewDepth(onNearPlane)); return; }
}

float3 AgesSkyFroxelPosition(uint3 cell, float3 offset, out float viewDepth)
{
    float3 ages_result = (float3)0;
    AgesSkyFroxelPositionBody(cell, offset, viewDepth, ages_result);
    return ages_result;
}

float AgesSkyRawDepthFromClip(float4 clip)
{
    return AgesSkyNdcToRawDepth(clip.z / clip.w); // AGES-AXIS-OK: clip-space depth
}

bool AgesSkyIsCloserRawDepth(float a, float b)
{
    return AgesSkyIsReversedZ() ? a > b : a < b;
}

// Moves a sample in front of the depth buffer when the surface is only a little
// closer than it, so light does not leak through walls.
void AgesSkyFroxelDepthConstraint(uint3 cell, inout float3 offset)
{
    float centreOffset = AgesSky.volumetric_fog.depth_offset.x;
    if (centreOffset < 0.0)
    {
        return;
    }

    float cellDepth;
    float3 positionCR = AgesSkyFroxelPosition(cell, offset, cellDepth);
    float4 clip = mul(AgesSky.view.cr_to_clip, float4(positionCR, 1.0));
    float2 uv = saturate(AgesSkyNdcToUv(clip.xy / clip.w));
    int2 pixel = int2(min(uv * AgesSky.view.viewport.xy, AgesSky.view.viewport.xy - 1.0));
    float raw = AGES_SKY_LOAD_SCENE_DEPTH(pixel);
    if (AgesSkyIsFarDepth(raw))
    {
        return;
    }

    float sceneDepth = AgesSkyViewDepth(AgesSkyPositionFromDepth(uv, raw));
    float surfaceSlice = AgesSkyZSliceFromDepth(AgesSky.volumetric_fog.grid_z_params.xyz, sceneDepth) - centreOffset;
    float toSample = surfaceSlice - (float(cell.z) + offset.z); // AGES-AXIS-OK: froxel depth axis; <0 if the surface is closer
    if (toSample < 0.0 && -toSample < AgesSky.volumetric_fog.depth_offset.y)
    {
        offset.z += toSample; // AGES-AXIS-OK: froxel depth axis
    }
}

// ---- material setup -------------------------------------------------------------

[numthreads(4, 4, 4)]
void AgesSkyFogMaterialSetupCS(uint3 cell : SV_DispatchThreadID)
{
    if (any(cell >= AgesSky.volumetric_fog.resource_grid.xyz))
    {
        return;
    }

    float3 offset = 0.5;
    AgesSkyFroxelDepthConstraint(cell, offset);
    float viewDepth;
    float3 positionCR = AgesSkyFroxelPosition(cell, offset, viewDepth);
    float height = AgesSkyHeight(positionCR);

    float density0 = AgesSky.height_fog.params3.x *
        exp2(-AgesSky.height_fog.params.y * (height - AgesSky.height_fog.params3.y));
    float density1 = AgesSky.height_fog.params2.z * // AGES-AXIS-OK: packed second layer density
        exp2(-AgesSky.height_fog.params2.y * (height - AgesSky.height_fog.params2.w));

    // Exponential height fog reads density differently; match its look.
    float density = (density0 + density1) * 0.5;
    float extinction = clamp(density * AgesSky.volumetric_fog.directional_inscattering.w, 0.0, AGES_SKY_VFOG_MAX_VALUE);
    float3 scattering = AgesSky.volumetric_fog.albedo.rgb * extinction;

    float3 emissive = AgesSky.volumetric_fog.emissive.rgb;
#if AGES_SKY_FOG_MATCHES_VFOG
    // Emissive follows the height fog density, taken per centimetre: the
    // constant already carries the centimetres in one host unit.
    emissive *= density / (AgesSkyWorldToMeters() * 100.0);
#endif

#if AGES_SKY_VFOG_USE_LOCAL_FOG
    if (AgesSky.volumetric_fog.depth_offset.w > 0.0) // local fog goes into volumetric fog
    {
        float faceDepth;
        float3 frontCR = AgesSkyFroxelPosition(cell, float3(offset.xy, 0.0), faceDepth);
        float3 backCR = AgesSkyFroxelPosition(cell, float3(offset.xy, 1.0), faceDepth);
        AgesSkyLocalFogMaterial(positionCR, frontCR, backCR, scattering, extinction, emissive);
    }
#endif

    AgesSkyFogVBufferAUav[cell] = float4(scattering, extinction);
    AgesSkyFogVBufferBUav[cell] = float4(emissive, 0.0);
}

// ---- lighting -------------------------------------------------------------------

// In-scattering of the atmosphere lights toward a viewer looking along `viewDir`.
float3 AgesSkyFogDirectionalLighting(float3 positionCR, float3 viewDir, float phaseG)
{
    float3 lighting = 0.0;
    [unroll] for (uint lightIndex = 0; lightIndex < 2; ++lightIndex)
    {
        if (AgesSky.lights.illuminance_outer_space[lightIndex].w <= 0.0)
        {
            continue;
        }

        // Static shadowing, ray-traced shadows and virtual shadow maps were here;
        // the engine's shadow map arrives through the hook.
        float shadow = ages_sky_sample_light_shadow(positionCR, lightIndex);
#if AGES_SKY_SAMPLE_CLOUD_SHADOW
        shadow *= saturate(ages_sky_sample_cloud_shadow(positionCR, lightIndex));
#endif
        // Light functions and the light-function atlas were here.

        float3 color = AgesSky.lights.illuminance_outer_space[lightIndex].rgb *
                       AgesSky.lights.ground_transmittance[lightIndex].rgb;
#if AGES_SKY_VFOG_HEIGHT_FOG_COLORS
        // The fog's sun takes the height fog's directional colour, keeping the
        // intensity ratio between sky and sun. The colour is zero when there is
        // nothing to override with (no fog sun, or an inscattering cubemap).
        float3 overrideColor = AgesSky.volumetric_fog.directional_inscattering.rgb;
        if (lightIndex == 0 && any(overrideColor > 0.0))
        {
            color = overrideColor * dot(color, float3(0.2126390059, 0.7151686788, 0.0721923154));
        }
#endif
        float cosTheta = dot(AgesSky.lights.direction[lightIndex].xyz, -viewDir);
        lighting += color * (shadow * AgesSkyHenyeyGreensteinPhase(phaseG, cosTheta));
    }
    return lighting;
}

// Sky light scattered toward the viewer. Lumen dynamic GI, distance-field sky
// occlusion and the volumetric lightmap (static lighting and sky bent normal)
// were here.
float3 AgesSkyFogSkyLighting(float3 positionCR, float distanceToCamera, float3 viewDir, float phaseG)
{
#if AGES_SKY_VFOG_HEIGHT_FOG_COLORS
    // The height fog colour as a uniform sky: only the constant SH band is set.
    float constantBand = 1.0 / (2.0 * sqrt(AGES_SKY_PI));
    return max(constantBand * AgesSkyFogInscatteringColor(positionCR, distanceToCamera), 0.0);
#else
    AgesSkyLightSH sh = ages_sky_sky_light_sh();
    // UE evaluates at -g rather than g; kept to match it.
    float3 n = viewDir * -phaseG;
    return max(float3(dot(sh.r.xyz, n) + sh.r.w, dot(sh.g.xyz, n) + sh.g.w, dot(sh.b.xyz, n) + sh.b.w), 0.0);
#endif
}

#if AGES_SKY_VFOG_USE_LOCAL_LIGHTS
// Point and spot lights. Mega lights, the light-function atlas and the separate
// rasterised pass for shadowed lights were here; the engine's hook applies
// shadows.
float3 AgesSkyFogLocalLighting(uint3 cell, float3 offset, float3 positionCR, float3 viewDir, float phaseG)
{
    // Bias the falloff by the froxel size so a light inside the volume does not alias.
    float unused;
    float3 diagonal = AgesSkyFroxelPosition(cell + uint3(1, 1, 1), offset, unused);
    float3 sideways = AgesSkyFroxelPosition(cell + uint3(1, 1, 0), offset, unused);
    float oneCentimetre = 0.01 * AgesSkyMetersToWorld();
    float bias = max(length(positionCR - diagonal) * AgesSky.volumetric_fog.emissive.w, oneCentimetre);

    AgesSkyLocalLightQuery query;
    query.positionCR = positionCR;
    query.pixelPos = (float2(cell.xy) + 0.5) * float(AgesSky.volumetric_fog.view_grid.w);
    query.distanceBiasSqr = bias * bias;
    query.softFadeDistance = AgesSky.volumetric_fog.inscattering.w * length(positionCR - sideways);

    float3 lighting = 0.0;
    uint count = ages_sky_local_light_count(query);
    [loop] for (uint i = 0; i < count; ++i)
    {
        AgesSkyLocalLight light = ages_sky_local_light(query, i);
        float cosTheta = dot(light.directionToLight, -viewDir);
        lighting += light.illuminance * AgesSkyHenyeyGreensteinPhase(phaseG, cosTheta);
    }
    return lighting;
}
#endif

// ---- temporal history -----------------------------------------------------------

// Where a position was in last frame's volume.
// Returns through ages_result so the function has one return.
void AgesSkyFogHistoryUvBody(float3 positionCR, out bool inFront, inout float3 ages_result)
{
    float4 clip = mul(AgesSky.view.prev_cr_to_clip_unjittered, float4(positionCR, 1.0));
    inFront = clip.w > 0.0;
    if (!inFront)
    {
        { ages_result = 0.0; return; }
    }
    float depth = AgesSkyIsOrthographic() ? AgesSkyViewDepth(positionCR) : clip.w;
    float2 uv = AgesSkyNdcToUv(clip.xy / clip.w) * AgesSky.view.viewport.xy * AgesSky.volumetric_fog.sv_pos_to_volume_uv.xy;
    float slice = AgesSkyZSliceFromDepth(AgesSky.volumetric_fog.grid_z_params.xyz, depth);
    float slices = float(AgesSky.volumetric_fog.resource_grid.z); // AGES-AXIS-OK: froxel depth slice count
    { ages_result = float3(uv, slice / slices); return; }
}

float3 AgesSkyFogHistoryUv(float3 positionCR, out bool inFront)
{
    float3 ages_result = (float3)0;
    AgesSkyFogHistoryUvBody(positionCR, inFront, ages_result);
    return ages_result;
}

float AgesSkyFogPrevColumnDepth(int2 column)
{
    int2 last = int2(AgesSky.volumetric_fog.view_grid.xy) - 1;
    return AGES_SKY_LOAD(AgesSkyFogPrevConservativeDepth, int3(clamp(column, 0, last), 0)).x;
}

// Moves the history lookup off columns whose froxel was hidden last frame.
// Returns through ages_result so the function has one return.
void AgesSkyFogFixupHistoryUvBody(float2 uv, float prevCellRawDepth, out bool valid, inout float2 ages_result)
{
    float2 size = float2(AgesSky.volumetric_fog.resource_grid.xy);
    float2 texel = uv * size;
    int2 corner = int2(floor(texel - 0.5));
    float2 offset = texel - float2(corner);

    // A column is usable if its furthest surface was behind the froxel.
    bool s00 = AgesSkyIsCloserRawDepth(prevCellRawDepth, AgesSkyFogPrevColumnDepth(corner));
    bool s10 = AgesSkyIsCloserRawDepth(prevCellRawDepth, AgesSkyFogPrevColumnDepth(corner + int2(1, 0)));
    bool s01 = AgesSkyIsCloserRawDepth(prevCellRawDepth, AgesSkyFogPrevColumnDepth(corner + int2(0, 1)));
    bool s11 = AgesSkyIsCloserRawDepth(prevCellRawDepth, AgesSkyFogPrevColumnDepth(corner + int2(1, 1)));

    valid = true;
    if (s00 && s10 && s01 && s11) { ages_result = uv; return; }
    if (s00 && s10) { ages_result = (float2(corner) + float2(offset.x, 0.5)) / size; return; }
    if (s01 && s11) { ages_result = (float2(corner) + float2(offset.x, 1.5)) / size; return; }
    if (s00 && s01) { ages_result = (float2(corner) + float2(0.5, offset.y)) / size; return; }
    if (s10 && s11) { ages_result = (float2(corner) + float2(1.5, offset.y)) / size; return; }
    if (s01) { ages_result = (float2(corner) + float2(0.5, 1.5)) / size; return; }
    if (s11) { ages_result = (float2(corner) + float2(1.5, 1.5)) / size; return; }
    if (s00) { ages_result = (float2(corner) + float2(0.5, 0.5)) / size; return; }
    if (s10) { ages_result = (float2(corner) + float2(1.5, 0.5)) / size; return; }
    valid = false;
    { ages_result = uv; return; }
}

float2 AgesSkyFogFixupHistoryUv(float2 uv, float prevCellRawDepth, out bool valid)
{
    float2 ages_result = (float2)0;
    AgesSkyFogFixupHistoryUvBody(uv, prevCellRawDepth, valid, ages_result);
    return ages_result;
}

// ---- light scattering -----------------------------------------------------------

[numthreads(4, 4, 4)]
void AgesSkyFogLightScatteringCS(uint3 cell : SV_DispatchThreadID)
{
    if (any(cell >= AgesSky.volumetric_fog.resource_grid.xyz))
    {
        return;
    }

    float phaseG = AgesSky.height_fog.volumetric.z; // AGES-AXIS-OK: packed phase g
    float historyAlpha = AgesSky.volumetric_fog.prev_uv_max.z; // AGES-AXIS-OK: packed history weight
    float3 historyUv = 0.0;
    bool historyValid = false;
    float viewDepth;
    if (historyAlpha > 0.0)
    {
        historyUv = AgesSkyFogHistoryUv(AgesSkyFroxelPosition(cell, 0.5, viewDepth), historyValid);
    }

#if AGES_SKY_VFOG_USE_CONSERVATIVE_DEPTH
    // No lighting for froxels behind the scene. The test point is half a froxel
    // toward the camera so bilinear filtering still has data at surfaces.
    {
        float3 biased = AgesSkyFroxelPosition(cell, float3(0.5, 0.5, -0.5), viewDepth);
        float cellRaw = AgesSkyRawDepthFromClip(mul(AgesSky.view.cr_to_clip_unjittered, float4(biased, 1.0)));
        int2 column = int2(min(cell.xy, AgesSky.volumetric_fog.view_grid.xy - 1));
        float sceneRaw = AGES_SKY_LOAD(AgesSkyFogConservativeDepth, int3(column, 0)).x;
        if (AgesSkyIsCloserRawDepth(sceneRaw, cellRaw))
        {
            AgesSkyFogLightScatteringUav[cell] = 0.0;
            return;
        }

        float4 prevClip = mul(AgesSky.view.prev_cr_to_clip_unjittered, float4(biased, 1.0));
        if (historyAlpha > 0.0 && historyValid && prevClip.w > 0.0)
        {
            historyUv.xy = AgesSkyFogFixupHistoryUv(historyUv.xy, AgesSkyRawDepthFromClip(prevClip), historyValid);
        }
    }
#endif

    float3 uvMax = float3(AgesSky.volumetric_fog.prev_uv_max.xy, 1.0);
    if (!historyValid || any(historyUv < 0.0) || any(historyUv >= uvMax))
    {
        historyAlpha = 0.0;
    }

    uint sampleCount = 1;
#if AGES_SKY_VFOG_SUPER_SAMPLING
    if (historyAlpha < 0.001 && all(cell < AgesSky.volumetric_fog.view_grid.xyz))
    {
        sampleCount = clamp(AgesSky.volumetric_fog.resource_grid.w, 1u, AGES_SKY_FOG_JITTER_COUNT);
    }
#endif

    float3 lighting = 0.0;
    [loop] for (uint sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
    {
        float3 offset = AgesSky.volumetric_fog.jitter[sampleIndex].xyz;
        AgesSkyFroxelDepthConstraint(cell, offset);
        float3 positionCR = AgesSkyFroxelPosition(cell, offset, viewDepth);
        float3 viewDir = AgesSkyIsOrthographic() ? AgesSky.view.view_forward.xyz : normalize(positionCR);
        float distanceToCamera = AgesSkyIsOrthographic() ? viewDepth : length(positionCR);

        lighting += AgesSkyFogDirectionalLighting(positionCR, viewDir, phaseG);
        lighting += AgesSkyFogSkyLighting(positionCR, distanceToCamera, viewDir, phaseG);
#if AGES_SKY_VFOG_USE_LOCAL_LIGHTS
        lighting += AgesSkyFogLocalLighting(cell, offset, positionCR, viewDir, phaseG);
#endif
    }
    lighting /= float(sampleCount);

    float4 material = AGES_SKY_LOAD(AgesSkyFogVBufferA, int4(cell, 0));
    float3 emissive = AGES_SKY_LOAD(AgesSkyFogVBufferB, int4(cell, 0)).rgb;
    float4 result = float4(AgesSkyPreExposure() * (lighting * material.rgb + emissive), material.a);

    if (historyAlpha > 0.0)
    {
        float4 history = AGES_SKY_SAMPLE_LEVEL(AgesSkyFogLightScatteringHistory, AgesSkyLinearClampSampler,
                                               min(historyUv, uvMax), 0.0);
        float historyPreExposure = AgesSky.volumetric_fog.prev_uv_max.w;
        if (historyPreExposure > 0.0)
        {
            history.rgb *= AgesSkyPreExposure() / historyPreExposure; // extinction is not exposed
        }
        result = lerp(result, history, historyAlpha);
    }

    // max() also drops NaNs, which the history would otherwise keep forever.
    AgesSkyFogLightScatteringUav[cell] = min(max(result, 0.0), AGES_SKY_VFOG_MAX_VALUE);
}

// ---- integration ----------------------------------------------------------------

[numthreads(8, 8, 1)]
void AgesSkyFogFinalIntegrationCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= AgesSky.volumetric_fog.resource_grid.xy))
    {
        return;
    }

    float3 accumulatedLighting = 0.0;
    float accumulatedTransmittance = 1.0;
    float accumulatedDistance = 0.0;
    float viewDepth;
    float3 previousPosition = AgesSkyFroxelPosition(uint3(id.xy, 0), float3(0.5, 0.5, 0.0), viewDepth);
    uint slices = AgesSky.volumetric_fog.view_grid.z; // AGES-AXIS-OK: froxel depth slice count

    [loop] for (uint slice = 0; slice < slices; ++slice)
    {
        uint3 cell = uint3(id.xy, slice);
        float4 scattering = AGES_SKY_LOAD(AgesSkyFogLightScattering, int4(cell, 0));

        float3 position = AgesSkyFroxelPosition(cell, 0.5, viewDepth);
        float stepLength = length(position - previousPosition);
        previousPosition = position;
        accumulatedDistance += stepLength;

        float sliceTransmittance = exp(-scattering.a * stepLength);
        float fadeIn = saturate(accumulatedDistance * AgesSky.height_fog.volumetric.y); // near fade-in

        // Energy-conserving integration over the slice (Hillaire, "Physically
        // Based and Unified Volumetric Rendering in Frostbite").
        float3 integrated = fadeIn * (scattering.rgb - scattering.rgb * sliceTransmittance) / max(scattering.a, 1e-8);
        accumulatedLighting += integrated * accumulatedTransmittance;
        accumulatedTransmittance *= lerp(1.0, sliceTransmittance, fadeIn);

        AgesSkyFogVolumeUav[cell] = float4(accumulatedLighting, accumulatedTransmittance);
    }
}

#endif
