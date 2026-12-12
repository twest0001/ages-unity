// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Rendering/SkyAtmosphereCommonData.cpp
//             (FAtmosphereSetup: InternalInit, ComputeAtmosphereVersion, UpdateTransform,
//             GetTransmittanceAtGroundLevel, ComputeViewData);
//           Engine/Source/Runtime/Engine/Public/Rendering/SkyAtmosphereCommonData.h;
//           Engine/Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp
//             (SetupSkyAtmosphereInternalCommonParameters, GetLightDiskLuminance, PrepareSunLightProxy, LUT sizes)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes from the original: plain C, no UObject/FVector/cvars; the working
 * colour space conversion is dropped (Rec.709 only); world positions are host
 * units and host axes (UE Z-up literals run in UE coordinates converted with
 * the host basis); the Duff basis and the referential are built in those
 * coordinates so every host gets the same physical frame. */
#include <math.h>
#include <string.h>

#include "epic/sky_epic_private.h"

#define AGES_SKY_PI 3.14159265358979323846f
#define AGES_SKY_PLANET_RADIUS_OFFSET_KM 0.005 /* PlanetRadiusOffset: 5 m above the ground */

/* CRC-32 (IEEE, reflected), bitwise: no tables, no static initialisation. */
static uint32_t crc32_update(uint32_t crc, const void* data, size_t size)
{
    const unsigned char* p = (const unsigned char*)data;
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ComputeAtmosphereVersion: the LUT inputs, in UE's order (UE colours carry a
 * constant alpha, left out). */
static uint32_t atmosphere_version(const ages_sky_epic_atmosphere_setup* s)
{
    uint32_t crc = 0;
#define AGES_CRC(field) crc = crc32_update(crc, &s->field, sizeof(s->field))
    AGES_CRC(bottom_radius_km);
    AGES_CRC(top_radius_km);
    AGES_CRC(multi_scattering_factor);
    AGES_CRC(rayleigh_scattering);
    AGES_CRC(rayleigh_density_exp_scale);
    AGES_CRC(mie_scattering);
    AGES_CRC(mie_extinction);
    AGES_CRC(mie_absorption);
    AGES_CRC(mie_density_exp_scale);
    AGES_CRC(mie_phase_g);
    AGES_CRC(absorption_extinction);
    AGES_CRC(absorption_density0_layer_width);
    AGES_CRC(absorption_density0_constant);
    AGES_CRC(absorption_density0_linear);
    AGES_CRC(absorption_density1_constant);
    AGES_CRC(absorption_density1_linear);
    AGES_CRC(ground_albedo);
#undef AGES_CRC
    return crc;
}

static void scaled(const ages_sky_rgb* c, float scale, float out[3])
{
    /* (Color * Scale).GetClamped(0, 1e38) */
    out[0] = ages_sky_epic_clampf(c->r * scale, 0.0f, 1e38f);
    out[1] = ages_sky_epic_clampf(c->g * scale, 0.0f, 1e38f);
    out[2] = ages_sky_epic_clampf(c->b * scale, 0.0f, 1e38f);
}

void ages_sky_epic_atmosphere_init(const ages_sky_atmosphere* a, const double position_double[3],
                                   const ages_space* space, ages_sky_epic_atmosphere_setup* out)
{
    memset(out, 0, sizeof(*out));
    out->bottom_radius_km = a->ground_radius_km;
    out->top_radius_km = a->ground_radius_km + (a->atmosphere_height_km > 0.1f ? a->atmosphere_height_km : 0.1f);
    out->ground_albedo[0] = a->ground_albedo.r;
    out->ground_albedo[1] = a->ground_albedo.g;
    out->ground_albedo[2] = a->ground_albedo.b;
    out->multi_scattering_factor = ages_sky_epic_clampf(a->multi_scattering_factor, 0.0f, 100.0f);

    scaled(&a->rayleigh_scattering, a->rayleigh_scattering_scale_per_km, out->rayleigh_scattering);
    out->rayleigh_density_exp_scale = -1.0f / a->rayleigh_exponential_distribution_km;

    scaled(&a->mie_scattering, a->mie_scattering_scale_per_km, out->mie_scattering);
    scaled(&a->mie_absorption, a->mie_absorption_scale_per_km, out->mie_absorption);
    for (int i = 0; i < 3; ++i) out->mie_extinction[i] = out->mie_scattering[i] + out->mie_absorption[i];
    out->mie_phase_g = a->mie_anisotropy;
    out->mie_density_exp_scale = -1.0f / a->mie_exponential_distribution_km;

    scaled(&a->absorption, a->absorption_scale_per_km, out->absorption_extinction);

    /* Tent distribution to two linear layers. */
    if (a->absorption_width_km > 0.0f && a->absorption_tip_value > 0.0f) {
        const float px = a->absorption_tip_altitude_km;
        const float py = a->absorption_tip_value;
        const float slope = a->absorption_tip_value / a->absorption_width_km;
        out->absorption_density0_layer_width = px;
        out->absorption_density0_linear = slope;
        out->absorption_density1_linear = -slope;
        out->absorption_density0_constant = py - px * out->absorption_density0_linear;
        out->absorption_density1_constant = py - px * out->absorption_density1_linear;
    }

    out->transmittance_min_light_elevation_rad = a->transmittance_min_light_elevation_rad;

    /* UpdateTransform. UE: centre = (0,0,-R) km along its up axis. */
    {
        const double km_to_units = 1000.0 / (double)space->meters_per_unit;
        const double radius = (double)out->bottom_radius_km * km_to_units;
        const double up[3] = {space->up.x, space->up.y, space->up.z}; /* AGES-AXIS-OK: space->up copy */
        for (int i = 0; i < 3; ++i) {
            if (a->placement == AGES_SKY_PLANET_TOP_AT_POSITION)
                out->planet_center[i] = position_double[i] - up[i] * radius;
            else if (a->placement == AGES_SKY_PLANET_CENTER_AT_POSITION)
                out->planet_center[i] = position_double[i];
            else
                out->planet_center[i] = -up[i] * radius;
        }
    }

    out->lut_version = atmosphere_version(out);
}

/* RayIntersectSphere + raySphereIntersectNearest from the origin sphere. */
static float ray_sphere_nearest(const float origin[3], const float dir[3], float radius)
{
    const float a = ages_sky_epic_dot3(dir, dir);
    const float b = 2.0f * ages_sky_epic_dot3(dir, origin);
    const float c = ages_sky_epic_dot3(origin, origin) - radius * radius;
    const float discriminant = b * b - 4.0f * a * c;
    float sol0 = -1.0f, sol1 = -1.0f;
    if (discriminant >= 0.0f) {
        const float root = sqrtf(discriminant);
        sol0 = (-b - root) / (2.0f * a);
        sol1 = (-b + root) / (2.0f * a);
    }
    if (sol0 < 0.0f && sol1 < 0.0f) return -1.0f;
    if (sol0 < 0.0f) return sol1 > 0.0f ? sol1 : 0.0f;
    if (sol1 < 0.0f) return sol0 > 0.0f ? sol0 : 0.0f;
    const float m = sol0 < sol1 ? sol0 : sol1;
    return m > 0.0f ? m : 0.0f;
}

void ages_sky_epic_transmittance_at_ground(const ages_sky_epic_atmosphere_setup* s, const ages_space* space,
                                           const float direction_to_light[3], float out_rgb[3])
{
    /* Azimuth does not matter: transmittance is symmetrical around the zenith
     * axis, so only the elevation against the world up is used. */
    float up[3];
    ages_sky_epic_vec3(space->up, up);
    float sun[3] = {direction_to_light[0], direction_to_light[1], direction_to_light[2]}; /* AGES-AXIS-OK: copy */
    ages_sky_epic_normalize3(sun);
    float elevation = asinf(ages_sky_epic_clampf(ages_sky_epic_dot3(sun, up), -1.0f, 1.0f));
    if (elevation < s->transmittance_min_light_elevation_rad) elevation = s->transmittance_min_light_elevation_rad;

    /* The planet-centred frame with component 2 as the zenith. */
    const float origin[3] = {0.0f, 0.0f, (float)(s->bottom_radius_km + 0.5)};
    const float dir[3] = {cosf(elevation), 0.0f, sinf(elevation)};

    float optical_depth[3] = {0.0f, 0.0f, 0.0f};
    const float t_max = ray_sphere_nearest(origin, dir, s->top_radius_km);
    if (t_max > 0.0f) {
        const float sample_step = 1.0f / 15.0f;
        const float sample_length = sample_step * t_max;
        for (float sample_t = 0.0f; sample_t < 1.0f; sample_t += sample_step) {
            const float pos[3] = {origin[0] + dir[0] * (t_max * sample_t), origin[1] + dir[1] * (t_max * sample_t),
                                  origin[2] + dir[2] * (t_max * sample_t)};
            const float view_height = sqrtf(ages_sky_epic_dot3(pos, pos)) - s->bottom_radius_km;

            const float density_mie = fmaxf(0.0f, expf(s->mie_density_exp_scale * view_height));
            const float density_ray = fmaxf(0.0f, expf(s->rayleigh_density_exp_scale * view_height));
            const float density_ozo = ages_sky_epic_clampf(
                view_height < s->absorption_density0_layer_width
                    ? s->absorption_density0_linear * view_height + s->absorption_density0_constant
                    : s->absorption_density1_linear * view_height + s->absorption_density1_constant,
                0.0f, 1.0f);

            for (int i = 0; i < 3; ++i) {
                const float extinction = density_mie * s->mie_extinction[i] + density_ray * s->rayleigh_scattering[i] +
                                         density_ozo * s->absorption_extinction[i];
                optical_depth[i] += sample_length * extinction;
            }
        }
    }
    for (int i = 0; i < 3; ++i) out_rgb[i] = expf(-optical_depth[i]);
}

void ages_sky_epic_compute_view_data(const ages_sky_epic_atmosphere_setup* s, const ages_space* space,
                                     const double camera_position[3], const float camera_forward[3],
                                     ages_sky_epic_view_data* out)
{
    memset(out, 0, sizeof(*out));
    const double world_to_km = (double)space->meters_per_unit / 1000.0;
    double center_km[3], camera_km[3], to_camera[3];
    for (int i = 0; i < 3; ++i) {
        center_km[i] = s->planet_center[i] * world_to_km;
        camera_km[i] = camera_position[i] * world_to_km;
        to_camera[i] = camera_km[i] - center_km[i];
    }
    const double distance = sqrt(to_camera[0] * to_camera[0] + to_camera[1] * to_camera[1] + to_camera[2] * to_camera[2]);

    /* Below the surface the sky camera snaps back onto it. */
    const double min_distance = (double)s->bottom_radius_km + AGES_SKY_PLANET_RADIUS_OFFSET_KM;
    double sky_camera[3] = {to_camera[0], to_camera[1], to_camera[2]};
    if (distance < min_distance) {
        if (distance > 1e-9) {
            for (int i = 0; i < 3; ++i) sky_camera[i] = min_distance * (to_camera[i] / distance);
        } else { /* camera at the planet centre */
            const double up[3] = {space->up.x, space->up.y, space->up.z}; /* AGES-AXIS-OK: space->up copy */
            for (int i = 0; i < 3; ++i) sky_camera[i] = min_distance * up[i];
        }
    }

    for (int i = 0; i < 3; ++i) {
        out->planet_center_cr_km[i] = (float)(center_km[i] - camera_km[i]);
        out->sky_camera_km[i] = (float)sky_camera[i];
    }
    out->view_height_km =
        (float)sqrt(sky_camera[0] * sky_camera[0] + sky_camera[1] * sky_camera[1] + sky_camera[2] * sky_camera[2]);

    /* The sky-view LUT referential, in UE coordinates. */
    float up_host[3] = {(float)sky_camera[0], (float)sky_camera[1], (float)sky_camera[2]}; /* AGES-AXIS-OK: copy */
    ages_sky_epic_normalize3(up_host);
    float up[3], forward[3], left[3];
    ages_sky_epic_to_ue(space, up_host, up);
    ages_sky_epic_to_ue(space, camera_forward, forward);
    ages_sky_epic_normalize3(up);
    ages_sky_epic_normalize3(forward);
    ages_sky_epic_cross3(forward, up, left);
    ages_sky_epic_normalize3(left);
    if (fabsf(ages_sky_epic_dot3(up, forward)) > 0.999f) {
        /* Duff et al. 2017, "Building an Orthonormal Basis, Revisited". */
        const float sign = up[2] >= 0.0f ? 1.0f : -1.0f;
        const float a = -1.0f / (sign + up[2]);
        const float b = up[0] * up[1] * a;
        forward[0] = 1.0f + sign * a * up[0] * up[0];
        forward[1] = sign * b;
        forward[2] = -sign * up[0];
        left[0] = b;
        left[1] = sign + a * up[1] * up[1];
        left[2] = -up[1];
    } else {
        ages_sky_epic_cross3(up, left, forward);
        ages_sky_epic_normalize3(forward);
    }

    float rows[3][3];
    ages_sky_epic_from_ue(space, forward, rows[0]);
    ages_sky_epic_from_ue(space, left, rows[1]);
    ages_sky_epic_from_ue(space, up, rows[2]);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) out->referential[col * 4 + row] = rows[row][col];
    out->referential[15] = 1.0f;
}

static void size_inv(ages_sky_f4* f, uint32_t w, uint32_t h)
{
    f->x = (float)w;
    f->y = (float)h;
    f->z = 1.0f / (float)w;
    f->w = 1.0f / (float)h;
}

static float at_least(float v, float lo)
{
    return v < lo ? lo : v;
}

void ages_sky_epic_atmosphere_gpu(const ages_sky_epic_atmosphere_setup* s, const ages_sky_atmosphere* a,
                                  const ages_sky_quality* q, const ages_sky_epic_view_data* v,
                                  ages_sky_gpu_atmosphere* out, ages_sky_resource_sizes* sizes)
{
    memset(out, 0, sizeof(*out));
    const int enabled = a->enabled && (q->features & AGES_SKY_FEATURE_ATMOSPHERE);

    out->radii = ages_sky_epic_f4(s->bottom_radius_km, s->top_radius_km, s->multi_scattering_factor, enabled ? 1.0f : 0.0f);
    out->rayleigh = ages_sky_epic_f4(s->rayleigh_scattering[0], s->rayleigh_scattering[1], s->rayleigh_scattering[2],
                                     s->rayleigh_density_exp_scale);
    out->mie_scattering = ages_sky_epic_f4(s->mie_scattering[0], s->mie_scattering[1], s->mie_scattering[2],
                                           s->mie_density_exp_scale);
    out->mie_extinction =
        ages_sky_epic_f4(s->mie_extinction[0], s->mie_extinction[1], s->mie_extinction[2], s->mie_phase_g);
    out->mie_absorption = ages_sky_epic_f4(s->mie_absorption[0], s->mie_absorption[1], s->mie_absorption[2], 0.0f);
    out->absorption = ages_sky_epic_f4(s->absorption_extinction[0], s->absorption_extinction[1],
                                       s->absorption_extinction[2], s->absorption_density0_layer_width);
    out->absorption_density = ages_sky_epic_f4(s->absorption_density0_constant, s->absorption_density0_linear,
                                               s->absorption_density1_constant, s->absorption_density1_linear);
    out->ground_albedo =
        ages_sky_epic_f4(s->ground_albedo[0], s->ground_albedo[1], s->ground_albedo[2], a->height_fog_contribution);
    out->sky_luminance_factor = ages_sky_epic_f4(a->sky_luminance_factor.r, a->sky_luminance_factor.g,
                                                 a->sky_luminance_factor.b, a->aerial_perspective_view_distance_scale);
    out->sky_ap_luminance_factor = ages_sky_epic_f4(a->sky_and_ap_luminance_factor.r, a->sky_and_ap_luminance_factor.g,
                                                    a->sky_and_ap_luminance_factor.b, 1.0f /* fog show flag */);
    out->planet = ages_sky_epic_f4(v->planet_center_cr_km[0], v->planet_center_cr_km[1], v->planet_center_cr_km[2],
                                   v->view_height_km);
    out->sky_camera = ages_sky_epic_f4(v->sky_camera_km[0], v->sky_camera_km[1], v->sky_camera_km[2], 0.0f);

    /* SetupSkyAtmosphereInternalCommonParameters. */
    {
        const float base_sample_count = 32.0f;
        const float ap_base_sample_count_per_slice = 1.0f;
        const float scale = a->trace_sample_count_scale;
        float min_count = at_least(q->sample_count_min, 1.0f);
        float max_count = at_least(fminf(base_sample_count * scale, q->sample_count_max), min_count);
        float fast_min = at_least(q->fast_sky_sample_count_min, 1.0f);
        float fast_max = at_least(fminf(base_sample_count * scale, q->fast_sky_sample_count_max), fast_min);
        const float distance = at_least(q->distance_to_sample_count_max_km, 1e-4f);
        const float fast_distance = at_least(q->fast_sky_distance_to_sample_count_max_km, 1e-4f);
        const float per_slice = at_least(
            fmaxf(ap_base_sample_count_per_slice, fminf(2.0f * scale, q->ap_sample_count_max_per_slice)), 1.0f);
        out->sample_counts = ages_sky_epic_f4(min_count, max_count, 1.0f / distance,
                                              at_least(q->transmittance_lut_sample_count, 1.0f));
        out->fast_sky_sample_counts = ages_sky_epic_f4(fast_min, fast_max, 1.0f / fast_distance,
                                                       at_least(q->multi_scattering_lut_sample_count, 1.0f));
        out->ap_misc.x = per_slice;
    }

    const float slice_length = q->ap_volume_depth_km / (float)q->ap_volume_depth_slices;
    size_inv(&out->transmittance_lut_size, q->transmittance_lut_width, q->transmittance_lut_height);
    size_inv(&out->multi_scattering_lut_size, q->multi_scattering_lut_width, q->multi_scattering_lut_height);
    size_inv(&out->sky_view_lut_size, q->sky_view_lut_width, q->sky_view_lut_height);
    size_inv(&out->ap_volume_size, q->ap_volume_width, q->ap_volume_width);
    out->ap_volume_depth = ages_sky_epic_f4((float)q->ap_volume_depth_slices, 1.0f / (float)q->ap_volume_depth_slices,
                                            slice_length, 1.0f / slice_length);
    out->ap_misc.y = a->aerial_perspective_start_depth_km < 0.0f ? 0.0f : a->aerial_perspective_start_depth_km;
    out->ap_misc.z = (q->atmosphere_flags & AGES_SKY_ATMO_FAST_AP_ON_OPAQUE) ? 1.0f : 0.0f; /* AGES-AXIS-OK: packed flag lane, not an axis */
    out->ap_misc.w = q->distant_sky_light_altitude_km;

    if (enabled) {
        sizes->transmittance_lut[0] = q->transmittance_lut_width;
        sizes->transmittance_lut[1] = q->transmittance_lut_height;
        sizes->multi_scattering_lut[0] = q->multi_scattering_lut_width;
        sizes->multi_scattering_lut[1] = q->multi_scattering_lut_height;
        sizes->sky_view_lut[0] = q->sky_view_lut_width;
        sizes->sky_view_lut[1] = q->sky_view_lut_height;
        sizes->ap_volume[0] = q->ap_volume_width;
        sizes->ap_volume[1] = q->ap_volume_width;
        sizes->ap_volume[2] = q->ap_volume_depth_slices;
        sizes->transmittance_format = (q->atmosphere_flags & AGES_SKY_ATMO_TRANSMITTANCE_SMALL) ? 2u
                                      : (q->atmosphere_flags & AGES_SKY_ATMO_LUT32)            ? 1u
                                                                                               : 0u;
        sizes->lut_format = (q->atmosphere_flags & AGES_SKY_ATMO_LUT32) ? 1u : 0u;
    }
}

void ages_sky_epic_light_gpu(const ages_sky_light* lights, uint32_t count, const ages_sky_epic_atmosphere_setup* s,
                             const ages_space* space, ages_sky_gpu_lights* out, ages_sky_light_result* results)
{
    memset(out, 0, sizeof(*out));
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
        const int present = i < count && (lights[i].flags & AGES_SKY_LIGHT_ENABLED);
        ages_sky_light_result result;
        memset(&result, 0, sizeof(result));
        result.transmittance.r = result.transmittance.g = result.transmittance.b = 1.0f;
        if (i < count) result.flags = lights[i].flags;

        if (!present) {
            out->direction[i] = ages_sky_epic_f4(space->up.x, space->up.y, space->up.z, 1.0f); /* AGES-AXIS-OK: space->up */
            if (results) results[i] = result;
            continue;
        }
        const ages_sky_light* l = &lights[i];
        const float direction[3] = {l->direction_to_light.x, l->direction_to_light.y,
                                    l->direction_to_light.z}; /* AGES-AXIS-OK: component copy */
        float transmittance[3] = {1.0f, 1.0f, 1.0f};
        if (s) ages_sky_epic_transmittance_at_ground(s, space, direction, transmittance);

        const float cos_half_apex = cosf(l->disc_half_apex_angle_rad);
        const float solid_angle = 2.0f * AGES_SKY_PI * (1.0f - cos_half_apex);
        const float illuminance[3] = {l->color.r * l->illuminance_lux, l->color.g * l->illuminance_lux,
                                      l->color.b * l->illuminance_lux};
        out->direction[i] = ages_sky_epic_f4(direction[0], direction[1], direction[2], cos_half_apex);
        out->illuminance_outer_space[i] = ages_sky_epic_f4(illuminance[0], illuminance[1], illuminance[2], 1.0f);
        out->disc_luminance[i] = ages_sky_epic_f4(
            l->disc_color_scale.r * illuminance[0] / solid_angle, l->disc_color_scale.g * illuminance[1] / solid_angle,
            l->disc_color_scale.b * illuminance[2] / solid_angle,
            (l->flags & AGES_SKY_LIGHT_PER_PIXEL_TRANSMITTANCE) ? 1.0f : 0.0f);
        out->ground_transmittance[i] = ages_sky_epic_f4(transmittance[0], transmittance[1], transmittance[2],
                                                        l->cloud_shadow_on_surface_strength);

        result.transmittance.r = transmittance[0];
        result.transmittance.g = transmittance[1];
        result.transmittance.b = transmittance[2];
        result.disc_luminance_scalar = l->illuminance_lux / solid_angle;
        result.ground_illuminance_lux.r = illuminance[0] * transmittance[0];
        result.ground_illuminance_lux.g = illuminance[1] * transmittance[1];
        result.ground_illuminance_lux.b = illuminance[2] * transmittance[2];
        if (results) results[i] = result;
    }
}
