// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/LocalFogVolumeRendering.cpp (GetLocalFogVolumeViewSortingData);
//           Engine/Source/Runtime/Renderer/Private/LocalFogVolumeRendering.h (FLocalFogVolumeSortKey);
//           Engine/Source/Runtime/Engine/Private/LocalFogVolumeSceneProxy.cpp (scale and priority);
//           Engine/Source/Runtime/Engine/Classes/Components/LocalFogVolumeComponent.h (base volume size);
//           Engine/Source/Runtime/Core/Public/GenericPlatform/GenericPlatformMath.h (StoreHalf)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes from the original: plain C; the volume's local frame is built from
 * the host basis, with its third axis the volume's up (the original's local Z)
 * and the horizontal pair chosen so the shader can recover the third column as
 * cross(first, second); the matrix inverse of a rotation is its transpose. */
#include <math.h>
#include <string.h>

#include "ages/epic/ages_sky_epic.h"
#include "sky_epic_private.h"

#define AGES_SKY_FOG_VOLUME_BASE_RADIUS_M 5.0 /* 500 cm */

float ages_sky_epic_fog_volume_radius(const ages_sky_fog_volume_desc* d, const ages_space* space)
{
    /* The largest axis scale, applied uniformly. */
    float scale = fabsf(d->transform.scale.x);
    const float y = fabsf(d->transform.scale.y);
    const float third = fabsf(d->transform.scale.z); /* AGES-AXIS-OK: maximum over all three */
    if (y > scale) scale = y;
    if (third > scale) scale = third;
    return (float)(scale * AGES_SKY_FOG_VOLUME_BASE_RADIUS_M / (double)space->meters_per_unit);
}

/* Round-to-nearest-even half float. */
static uint32_t half_bits(float value)
{
    uint32_t u;
    memcpy(&u, &value, sizeof(u));
    const uint32_t sign = u & 0x80000000u;
    u ^= sign;
    uint32_t half;
    if (u >= (uint32_t)(127 + 16) << 23) {
        half = u > (uint32_t)255 << 23 ? 0x7e00u : 0x7c00u;
    } else if (u < (uint32_t)113 << 23) {
        /* Subnormal or zero: align the mantissa with a float addition. */
        const uint32_t magic_bits = (uint32_t)((127 - 15) + (23 - 10) + 1) << 23;
        float magic, f;
        memcpy(&magic, &magic_bits, sizeof(magic));
        memcpy(&f, &u, sizeof(f));
        f += magic;
        memcpy(&u, &f, sizeof(u));
        half = u - magic_bits;
    } else {
        const uint32_t odd = (u >> 13) & 1u;
        u += (uint32_t)(15 - 127) << 23;
        u += 0xfffu + odd;
        half = u >> 13;
    }
    return (half | (sign >> 16)) & 0xffffu;
}

static uint32_t half2(float x, float y)
{
    return half_bits(x) | (half_bits(y) << 16);
}

/* Unsigned 11, 11 and 10 bit floats, the first value in the high bits. */
static uint32_t float_11_11_10(float x, float y, float z)
{
    return ((half_bits(x) << 17) & 0xFFE00000u) | ((half_bits(y) << 6) & 0x001FFC00u) |
           ((half_bits(z) >> 5) & 0x000003FFu); /* AGES-AXIS-OK: third packed value */
}

static uint32_t unorm8(float v)
{
    return (uint32_t)ages_sky_epic_clampf(v * 255.0f, 0.0f, 255.0f) & 0xFFu;
}

static uint32_t float_bits(float v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return u;
}

static void rotate(ages_quat q, ages_vec3 v, float out[3])
{
    const float qv[3] = {q.x, q.y, q.z}; /* AGES-AXIS-OK: quaternion components */
    const float in[3] = {v.x, v.y, v.z}; /* AGES-AXIS-OK: vec3 copy */
    float t[3], c[3];
    ages_sky_epic_cross3(qv, in, t);
    for (int i = 0; i < 3; ++i) t[i] += q.w * in[i];
    ages_sky_epic_cross3(qv, t, c);
    for (int i = 0; i < 3; ++i) out[i] = in[i] + 2.0f * c[i];
}

void ages_sky_epic_fog_volume_pack(const ages_sky_fog_volume_desc* d, const ages_space* space,
                                   const double camera_position[3], ages_sky_gpu_fog_volume* out)
{
    const float center[3] = {(float)((double)d->transform.pos.x - camera_position[0]),
                             (float)((double)d->transform.pos.y - camera_position[1]),
                             (float)((double)d->transform.pos.z - camera_position[2])}; /* AGES-AXIS-OK: per component */

    /* Local frame in host components: e0 and e1 horizontal, e2 up. */
    float e0[3], e1[3], e2[3];
    rotate(d->transform.rot, space->forward, e0);
    rotate(d->transform.rot, space->up, e2);
    ages_sky_epic_cross3(e2, e0, e1);
    /* Local coordinates of the host's first and second axes. */
    float first[3] = {e0[0], e1[0], e2[0]};
    float second[3] = {e0[1], e1[1], e2[1]};
    ages_sky_epic_normalize3(first);
    ages_sky_epic_normalize3(second);

    out->data0[0] = float_bits(center[0]);
    out->data0[1] = float_bits(center[1]);
    out->data0[2] = float_bits(center[2]);
    out->data0[3] = float_bits(ages_sky_epic_fog_volume_radius(d, space));

    out->data1[0] = half2(first[0], first[1]);
    out->data1[1] = half2(first[2], second[0]);
    out->data1[2] = half2(second[1], second[2]);
    out->data1[3] = float_bits((float)(d->start_distance_m / (double)space->meters_per_unit));

    /* A falloff under 1 (UI units) shows artefacts at the horizon. */
    const float falloff = (d->height_falloff > 1.0f ? d->height_falloff : 1.0f) * 0.01f;
    out->data2[0] = float_11_11_10(d->radial_density, d->height_density, falloff);
    out->data2[1] = float_11_11_10(d->emissive.r, d->emissive.g, d->emissive.b);
    out->data2[2] = unorm8(d->albedo.r) | (unorm8(d->albedo.g) << 8) | (unorm8(d->albedo.b) << 16) |
                    (unorm8(d->phase_g) << 24);
    out->data2[3] = float_bits(d->height_offset);
}

uint64_t ages_sky_epic_fog_volume_sort_key(int32_t sort_priority, float distance, uint32_t index)
{
    /* Components order their priority the other way round from the key. */
    const int32_t p = sort_priority < -127 ? -127 : (sort_priority > 127 ? 127 : sort_priority);
    return ((uint64_t)(127 - p) << 48) | ((uint64_t)float_bits(distance) << 16) | (uint64_t)(index & 0xFFFFu);
}
