// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/Rendering/SkyAtmosphereCommonData.h and SkyAtmosphereCommonData.cpp
//             (FAtmosphereSetup: InternalInit, ComputeViewData, GetTransmittanceAtGroundLevel);
//           Engine/Source/Runtime/Engine/Private/Components/SkyAtmosphereComponent.cpp,
//             ExponentialHeightFogComponent.cpp, VolumetricCloudComponent.cpp, LocalFogVolumeComponent.cpp (defaults, clamps);
//           Engine/Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp (internal common parameters, sample counts, LUT sizes);
//           Engine/Source/Runtime/Renderer/Private/FogRendering.cpp and SceneCore.cpp (FExponentialHeightFogSceneInfo, InitFogConstants);
//           Engine/Source/Runtime/Renderer/Private/VolumetricFog.cpp (grid size, grid Z params, temporal jitter);
//           Engine/Source/Runtime/Renderer/Private/VolumetricCloudRendering.cpp (InitVolumetricCloudsForViews:
//             layer constants, cloud shadow map and sky AO matrices);
//           Engine/Source/Runtime/Renderer/Private/VolumetricRenderTarget.cpp (FVolumetricRenderTargetViewStateData);
//           Engine/Source/Runtime/Renderer/Private/LocalFogVolumeRendering.cpp (instance packing and sort key)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Internal interface between the sky plugin (our code in native/systems/sky/)
 * and the ported CPU algorithms (C files in native/systems/sky/epic/). Not part of the
 * public ABI and not parsed by gen_bindings.py; it only has to compile as C11
 * and C++17.
 *
 * Changes from UE, applied everywhere below:
 *   - No UObject, FVector, FMatrix or console variables: plain floats/doubles,
 *     ages_space for every place UE used Z-up / X-forward literals, and the
 *     quality block (ages_sky_quality) for every cvar.
 *   - Planet-scale lengths are kilometres (UE's "sky units"); everything that UE
 *     kept in centimetres is in host units here, converted with
 *     space->meters_per_unit (UE's CM_TO_SKY_UNIT becomes world_to_km).
 *   - Matrices are column-major column-vector float[16] in the host's clip
 *     convention (UE uses row-vector FMatrix with reversed-Z D3D clip space). */
#ifndef AGES_EPIC_SKY_EPIC_H
#define AGES_EPIC_SKY_EPIC_H

#include "ages/ages_sky.h"

AGES_BEGIN_C

/* ---- atmosphere (FAtmosphereSetup) ---------------------------------------- */

/* Derived physical constants, all per km / km (FAtmosphereSetup fields). */
typedef struct ages_sky_epic_atmosphere_setup {
    float bottom_radius_km;
    float top_radius_km;                      /* bottom + max(0.1, height) */
    float multi_scattering_factor;            /* clamped 0..100 */
    float rayleigh_density_exp_scale;         /* -1 / scale height */
    float rayleigh_scattering[3];
    float mie_density_exp_scale;
    float mie_scattering[3];
    float mie_extinction[3];
    float mie_absorption[3];
    float mie_phase_g;
    float absorption_extinction[3];
    float absorption_density0_layer_width;    /* tent: TipAltitude */
    float absorption_density0_constant;
    float absorption_density0_linear;
    float absorption_density1_constant;
    float absorption_density1_linear;
    float ground_albedo[3];
    float transmittance_min_light_elevation_rad;
    double planet_center[3];                  /* host world position, host units */
    uint32_t lut_version;                     /* CRC32 over the LUT inputs (UE: FAtmosphereSetup hash) */
    uint32_t _pad0;
} ages_sky_epic_atmosphere_setup;

/* InternalInit: validated component values -> setup. `position_double` is the
 * placement position (double for large worlds). */
void ages_sky_epic_atmosphere_init(const ages_sky_atmosphere* a, const double position_double[3],
                                   const ages_space* space, ages_sky_epic_atmosphere_setup* out);

/* GetTransmittanceAtGroundLevel: 15-sample optical depth integration from
 * 0.5 km above the ground; elevation clamped to transmittance_min_light_elevation. */
void ages_sky_epic_transmittance_at_ground(const ages_sky_epic_atmosphere_setup* s, const ages_space* space,
                                           const float direction_to_light[3], float out_rgb[3]);

/* ComputeViewData: camera position relative to the planet (km, snapped above
 * the ground by PLANET_RADIUS_OFFSET), view height, and the sky-view LUT
 * referential (Forward, Left, Up; Duff et al. 2017 basis when forward ~ up). */
typedef struct ages_sky_epic_view_data {
    float planet_center_cr_km[3];             /* planet centre relative to the camera, km */
    float view_height_km;
    float sky_camera_km[3];                   /* sky camera relative to the planet centre, km */
    float _pad0;
    float referential[16];                    /* column-major; rows = forward, left, up */
} ages_sky_epic_view_data;
void ages_sky_epic_compute_view_data(const ages_sky_epic_atmosphere_setup* s, const ages_space* space,
                                     const double camera_position[3], const float camera_forward[3],
                                     ages_sky_epic_view_data* out);

/* SkyAtmosphereRendering.cpp SetupSkyAtmosphereInternalCommonParameters:
 * sample counts and LUT sizes from the quality block and trace scale. */
void ages_sky_epic_atmosphere_gpu(const ages_sky_epic_atmosphere_setup* s, const ages_sky_atmosphere* a,
                                  const ages_sky_quality* q, const ages_sky_epic_view_data* v,
                                  ages_sky_gpu_atmosphere* out, ages_sky_resource_sizes* sizes);

/* Sun disc luminance: SunDiskColorScale * outer-space illuminance / (2 pi (1 - cos(half apex))). */
void ages_sky_epic_light_gpu(const ages_sky_light* lights, uint32_t count, const ages_sky_epic_atmosphere_setup* s,
                             const ages_space* space, ages_sky_gpu_lights* out, ages_sky_light_result* results);

/* ---- exponential height fog (FExponentialHeightFogSceneInfo, InitFogConstants) */

void ages_sky_epic_height_fog_gpu(const ages_sky_height_fog* f, const ages_space* space, const double camera_position[3],
                                  const ages_sky_gpu_lights* lights, ages_sky_gpu_height_fog* out);

/* ---- volumetric fog --------------------------------------------------------- */

/* GetVolumetricFogGridSize: froxel grid = ceil(pixels / grid pixel size). */
void ages_sky_epic_fog_grid_size(uint32_t width, uint32_t height, const ages_sky_quality* q, uint32_t out_xyz[3]);

/* CalculateGridZParams: slice(z) = log2(z * B + O) * S. NOTE for the port: the
 * definition was not in the files the lead fetched (it is not in
 * SceneRendering.cpp, LightGridInjection.cpp or VolumetricFog.cpp at 5.9.0);
 * the track must locate and port it from the 5.9.0 tree. Ported from
 * RenderUtils.h; near_plane and far_plane are in centimetres. */
void ages_sky_epic_fog_grid_z_params(float near_plane, float far_plane, float depth_distribution_scale,
                                     uint32_t grid_size_z, float out_bos[3]);

/* VolumetricFogTemporalRandom: Halton (2, 3, 5) of (frame & 1023), plus the
 * history-miss supersample offsets. */
void ages_sky_epic_fog_jitter(uint32_t frame_index, uint32_t miss_count, ages_sky_f4 out_jitter[AGES_SKY_FOG_JITTER_COUNT]);

void ages_sky_epic_volumetric_fog_gpu(const ages_sky_height_fog* f, const ages_sky_quality* q, const ages_space* space,
                                      const ages_sky_frame_input* in, uint32_t history_valid,
                                      ages_sky_gpu_volumetric_fog* out, ages_sky_resource_sizes* sizes);

/* ---- volumetric clouds -------------------------------------------------------- */

/* FVolumetricRenderTargetViewStateData: per-view ping-pong and pixel-offset state. */
typedef struct ages_sky_epic_vrt_state {
    uint32_t current_rt;                      /* 0/1 */
    uint32_t frame_id;                        /* mod downsample^2 */
    uint32_t noise_frame_index;
    uint32_t history_valid;
    uint32_t mode;                            /* AGES_SKY_CLOUD_RT_* the history was made with */
    uint32_t trace_downsample;
    uint32_t reconstruct_downsample;
    uint32_t current_pixel_offset[2];
    uint32_t full_width, full_height;
    uint32_t _pad0;
} ages_sky_epic_vrt_state;

/* Initialise (UE Initialise) and advance one frame. Dithering 2x2 {0,2,3,1}
 * and 4x4 {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5}; no offset for modes 1 and 3. */
void ages_sky_epic_vrt_step(ages_sky_epic_vrt_state* st, const ages_sky_quality* q, uint32_t full_width,
                            uint32_t full_height, uint32_t camera_cut);

/* Cloud shadow map / sky AO orthographic matrices: anchor on the planet surface
 * under the camera, snapped to the snap length, optional texel snapping, light
 * at twice the extent; look-at up from space->up (UE literal Z) with
 * space->forward fallback when |dot| > 0.99. Outputs camera-relative matrices. */
void ages_sky_epic_cloud_shadow_matrices(const ages_sky_epic_atmosphere_setup* s, const ages_sky_clouds* c,
                                         const ages_sky_light* light, const ages_sky_quality* q,
                                         const ages_space* space, const double camera_position[3],
                                         uint32_t resolution, float out_cr_to_clip[16], float out_clip_to_cr[16],
                                         float out_light_pos_cr[3], float out_anchor_cr[3], float* out_far_depth_km);

void ages_sky_epic_clouds_gpu(const ages_sky_clouds* c, const ages_sky_epic_atmosphere_setup* s,
                              const ages_sky_light* lights, uint32_t light_count, const ages_sky_quality* q,
                              const ages_space* space, const ages_sky_frame_input* in, int32_t view_kind,
                              const ages_sky_epic_vrt_state* vrt, ages_sky_gpu_clouds* out,
                              ages_sky_resource_sizes* sizes);

/* ---- local fog volumes --------------------------------------------------------- */

/* Pack one volume into the 48-byte GPU record (fp32 position and scale, fp16
 * inverse-rotation rows, float 11-11-10 and unorm8 params). The volume's
 * height axis is its local up (space->up), remapped to UE's local Z. */
void ages_sky_epic_fog_volume_pack(const ages_sky_fog_volume_desc* d, const ages_space* space,
                                   const double camera_position[3], ages_sky_gpu_fog_volume* out);

/* 64-bit sort key: priority (127 - p) : 16, distance bits : 32, index : 16.
 * The `max_count` smallest keys are kept (high priority, then near) and drawn
 * from the largest key down (low priority and far first). */
uint64_t ages_sky_epic_fog_volume_sort_key(int32_t sort_priority, float distance, uint32_t index);

AGES_END_C

#endif /* AGES_EPIC_SKY_EPIC_H */
