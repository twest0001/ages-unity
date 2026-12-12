// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/CompositionLighting/PostProcessAmbientOcclusion.cpp
//           Engine/Source/Runtime/Renderer/Private/ScreenSpaceRayTracing.cpp
//           Engine/Source/Runtime/Renderer/Private/Shadows/bend_sss_cpu.h (Apache-2.0, notice below)
//           Engine/Source/Runtime/Engine/Private/Rendering/BurleyNormalizedSSS.cpp, SubsurfaceProfile.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_sslight_epic_bend_dispatch is also derived from work that is
// Copyright 2023 Sony Interactive Entertainment, licensed under the Apache License,
// Version 2.0 (http://www.apache.org/licenses/LICENSE-2.0). Modified: converted to
// C and to the AGES output struct.
//
// Internal C declarations of the ported CPU algorithms. Pure functions: no
// allocation, no globals. Callers (src/) pass validated, clamped input.
#ifndef AGES_SSLIGHT_EPIC_H
#define AGES_SSLIGHT_EPIC_H

#include "ages/ages_sslight.h"

AGES_BEGIN_C

/* sslight_defaults.c: UE component defaults and clamps. `out` is zeroed, then
 * every field (including size and version) is written. */
void ages_sslight_epic_default_settings(int32_t preset, ages_sslight_settings* out);
void ages_sslight_epic_default_profile(ages_sslight_profile_desc* out);
void ages_sslight_epic_clamp_settings(ages_sslight_settings* io);
void ages_sslight_epic_clamp_profile(ages_sslight_profile_desc* io);

/* sslight_gtao.c: GetGTAOShaderParameters. Lengths in host units.
 * `frame` drives the 6 rotations and 4 step offsets. */
typedef struct ages_sslight_epic_gtao_input {
    uint32_t frame;
    uint32_t dest_width, dest_height;
    int32_t  num_angles;
    float    thickness_blend;
    float    falloff_end, falloff_start_ratio;
    float    temporal_weight;
} ages_sslight_epic_gtao_input;
void ages_sslight_epic_gtao_params(const ages_sslight_epic_gtao_input* in, ages_sslight_f4 out_gtao[5]);

/* sslight_ssr.c */
void  ages_sslight_epic_ssr_tier(int32_t quality, uint32_t* out_steps, uint32_t* out_rays);
float ages_sslight_epic_ssr_roughness_mask_scale(float max_roughness, int32_t quality);
/* SSRParams.w: (frame_index % 8) * 1551, or the host's jitter index when jittering. */
float ages_sslight_epic_ssr_frame_random(uint32_t frame_index);

/* sslight_shadows_bend.c: Bend::BuildDispatchList, wave size 64, [0,1] depth
 * range unless expanded_z. light_clip is light * view-projection without the
 * divide (w = 0 for a directional light). Writes light_coordinate, dispatch_count
 * and dispatches; sets technique to BEND. */
void ages_sslight_epic_bend_dispatch(const float light_clip[4], const int32_t viewport[2],
                                     const int32_t min_bounds[2], const int32_t max_bounds[2],
                                     int32_t expanded_z, ages_sslight_light_shadow* out);

/* sslight_sss.c */
/* sslight_shadows_bend_extents.c: the pixel one thread of one group writes
 * (ComputeWavefrontExtents). group = SV_GroupID, thread = SV_GroupThreadID.x. */
void ages_sslight_epic_bend_pixel(const float light_coordinate[4], const int32_t wave_offset[2],
                                  int32_t group_x, int32_t group_y, int32_t group_z, int32_t thread,
                                  int32_t out_pixel[2]);

/* ComputeMirroredBSSSKernel: `count` (13, 9 or 6) float4 samples, centre first;
 * rgb weights sum to 1 per channel, a = offset. */
void ages_sslight_epic_mirrored_kernel(float (*out)[4], uint32_t count, const float surface_albedo[3],
                                       const float dmfp_mm[3], float scatter_radius_cm);
/* ComputeTransmissionProfileBurley: 32 samples. */
void ages_sslight_epic_transmission_profile(float (*out)[4], const ages_sslight_profile_desc* profile);
/* One row of the profile table (AGES_SSLIGHT_ROW_* layout), from SubsurfaceProfile.cpp. */
void ages_sslight_epic_profile_row(const ages_sslight_profile_desc* profile,
                                   float (*out_row)[4] /* AGES_SSLIGHT_PROFILE_ROW_TEXELS */);

AGES_END_C

#endif /* AGES_SSLIGHT_EPIC_H */
