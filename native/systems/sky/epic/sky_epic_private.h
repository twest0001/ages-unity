// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Components/SkyAtmosphereComponent.cpp,
//             ExponentialHeightFogComponent.cpp, VolumetricCloudComponent.cpp, LocalFogVolumeComponent.cpp,
//             DirectionalLightComponent.cpp (defaults, clamps);
//           Engine/Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp (aerial-perspective start depth),
//             VolumetricFog.cpp, VolumetricCloudRendering.cpp, VolumetricRenderTarget.cpp,
//             LocalFogVolumeRendering.cpp (console variable defaults and clamps)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Helpers shared by the files in epic/ and used by the plugin in src/, beyond
 * the lead's contract header (ages_sky_epic.h). */
#ifndef AGES_EPIC_SKY_PRIVATE_H
#define AGES_EPIC_SKY_PRIVATE_H

#include "ages/epic/ages_sky_epic.h"

AGES_BEGIN_C

/* ---- component and console-variable defaults (sky_defaults.c) --------------
 * `size` and `version` are written too. The cloud model and the light direction
 * are the plugin's own and are not set here. */
void ages_sky_epic_default_quality(ages_sky_quality* out);   /* UE console-variable defaults (desktop) */
void ages_sky_epic_default_atmosphere(ages_sky_atmosphere* out);
void ages_sky_epic_default_height_fog(ages_sky_height_fog* out);
void ages_sky_epic_default_clouds(ages_sky_clouds* out);     /* leaves `model` zeroed */
void ages_sky_epic_default_light(ages_sky_light* out);       /* leaves `direction_to_light` zeroed */
void ages_sky_epic_default_fog_volume(ages_sky_fog_volume_desc* out); /* leaves `transform` zeroed */

/* Clamp ranges as UE's ClampMin/ClampMax and console-variable checks. The
 * input must already be finite. */
void ages_sky_epic_clamp_quality(ages_sky_quality* q);
void ages_sky_epic_clamp_atmosphere(ages_sky_atmosphere* a);
void ages_sky_epic_clamp_height_fog(ages_sky_height_fog* f);
void ages_sky_epic_clamp_clouds(ages_sky_clouds* c);         /* not the model */
void ages_sky_epic_clamp_light(ages_sky_light* l);           /* not the direction */
void ages_sky_epic_clamp_fog_volume(ages_sky_fog_volume_desc* d);

/* GetValidAerialPerspectiveStartDepthInCm, in km: max(start, near plane). */
/* Bounding sphere radius of a local fog volume, host units. */
float ages_sky_epic_fog_volume_radius(const ages_sky_fog_volume_desc* d, const ages_space* space);
float ages_sky_epic_ap_start_depth_km(float start_depth_km, float near_plane, float meters_per_unit);

/* ---- UE axes <-> host space ------------------------------------------------
 * UE code is written for X forward, Y right, Z up. Ports run in those
 * coordinates, held in plain arrays, and convert at the boundaries with the
 * host's basis, so no host axis is assumed anywhere. */
static inline void ages_sky_epic_to_ue(const ages_space* s, const float v[3], float ue[3])
{
    ue[0] = v[0] * s->forward.x + v[1] * s->forward.y + v[2] * s->forward.z; /* AGES-AXIS-OK: dot with space->forward */
    ue[1] = v[0] * s->right.x + v[1] * s->right.y + v[2] * s->right.z;       /* AGES-AXIS-OK: dot with space->right */
    ue[2] = v[0] * s->up.x + v[1] * s->up.y + v[2] * s->up.z;                /* AGES-AXIS-OK: dot with space->up */
}

static inline void ages_sky_epic_from_ue(const ages_space* s, const float ue[3], float v[3])
{
    v[0] = ue[0] * s->forward.x + ue[1] * s->right.x + ue[2] * s->up.x; /* AGES-AXIS-OK: basis change */
    v[1] = ue[0] * s->forward.y + ue[1] * s->right.y + ue[2] * s->up.y; /* AGES-AXIS-OK: basis change */
    v[2] = ue[0] * s->forward.z + ue[1] * s->right.z + ue[2] * s->up.z; /* AGES-AXIS-OK: basis change */
}

static inline void ages_sky_epic_to_ue_d(const ages_space* s, const double v[3], double ue[3])
{
    ue[0] = v[0] * s->forward.x + v[1] * s->forward.y + v[2] * s->forward.z; /* AGES-AXIS-OK: dot with space->forward */
    ue[1] = v[0] * s->right.x + v[1] * s->right.y + v[2] * s->right.z;       /* AGES-AXIS-OK: dot with space->right */
    ue[2] = v[0] * s->up.x + v[1] * s->up.y + v[2] * s->up.z;                /* AGES-AXIS-OK: dot with space->up */
}

static inline void ages_sky_epic_from_ue_d(const ages_space* s, const double ue[3], double v[3])
{
    v[0] = ue[0] * s->forward.x + ue[1] * s->right.x + ue[2] * s->up.x; /* AGES-AXIS-OK: basis change */
    v[1] = ue[0] * s->forward.y + ue[1] * s->right.y + ue[2] * s->up.y; /* AGES-AXIS-OK: basis change */
    v[2] = ue[0] * s->forward.z + ue[1] * s->right.z + ue[2] * s->up.z; /* AGES-AXIS-OK: basis change */
}

static inline void ages_sky_epic_vec3(ages_vec3 a, float out[3])
{
    out[0] = a.x;
    out[1] = a.y;
    out[2] = a.z; /* AGES-AXIS-OK: component copy, no axis meaning */
}

static inline float ages_sky_epic_dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void ages_sky_epic_cross3(const float a[3], const float b[3], float out[3])
{
    const float x = a[1] * b[2] - a[2] * b[1];
    const float y = a[2] * b[0] - a[0] * b[2];
    const float z = a[0] * b[1] - a[1] * b[0];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

/* UE FVector::Normalize: leaves vectors shorter than 1e-4 unchanged. */
static inline void ages_sky_epic_normalize3(float v[3])
{
    const float sq = ages_sky_epic_dot3(v, v);
    if (sq > 1e-8f) {
        const float inv = 1.0f / __builtin_sqrtf(sq);
        v[0] *= inv;
        v[1] *= inv;
        v[2] *= inv;
    }
}

static inline ages_sky_f4 ages_sky_epic_f4(float x, float y, float z, float w)
{
    const ages_sky_f4 r = {x, y, z, w};
    return r;
}

static inline float ages_sky_epic_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint32_t ages_sky_epic_clampu(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

AGES_END_C

#endif /* AGES_EPIC_SKY_PRIVATE_H */
