// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Parameter blocks: presets, version/size handling, finite checks, clamps (the
// engine-component ranges live in epic/sky_defaults.c) and the cloud model,
// which is our own.
#include "sky_internal.hpp"

namespace ages {
namespace sky {
namespace {

// Every public block starts with { uint32_t size; uint32_t version; }.
struct Header {
    uint32_t size, version;
};

// `out` already holds the defaults. Copy what the caller's block knows.
ages_result overlay(const void* in, void* out, uint32_t bytes, uint32_t version)
{
    if (!in) return AGES_ERR_INVALID_ARG;
    Header h;
    memcpy(&h, in, sizeof(h));
    if (h.size < sizeof(Header)) return AGES_ERR_INVALID_ARG;
    if (h.version < 1 || h.version > version) return AGES_ERR_VERSION;
    const uint32_t n = h.size < bytes ? h.size & ~3u : bytes;
    memcpy(out, in, n);
    h.size = bytes;
    h.version = version;
    memcpy(out, &h, sizeof(h));
    return AGES_OK;
}

// Floats of [first, last] inclusive, which the layout keeps contiguous.
bool finite_range(const void* block, size_t first, size_t end)
{
    return finite_all(reinterpret_cast<const float*>(static_cast<const char*>(block) + first), (end - first) / 4);
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void clamp_rgb(ages_sky_rgb* c, float lo, float hi)
{
    c->r = clampf(c->r, lo, hi);
    c->g = clampf(c->g, lo, hi);
    c->b = clampf(c->b, lo, hi);
}

void default_cloud_model(ages_sky_cloud_model* m)
{
    memset(m, 0, sizeof(*m));
    m->coverage = 0.5f;
    m->density_per_m = 0.06f;
    m->shape_noise_tiles_per_km = 0.12f;
    m->detail_noise_tiles_per_km = 1.2f;
    m->detail_erosion = 0.35f;
    m->coverage_map_tiles_per_km = 0.02f;
    m->bottom_softness = 0.1f;
    m->top_softness = 0.35f;
    m->anvil_bias = 0.0f;
    m->wind_velocity_m_per_s = ages_vec3{10.0f, 0.0f, 0.0f};
    m->albedo = ages_sky_rgb{1.0f, 1.0f, 1.0f};
    m->emissive = ages_sky_rgb{0.0f, 0.0f, 0.0f};
    m->phase_g = 0.6f;
    m->phase_g2 = -0.3f;
    m->phase_blend = 0.5f;
    m->ms_scattering_factor = 0.5f;
    m->ms_extinction_factor = 0.5f;
    m->ms_phase_factor = 0.5f;
}

void clamp_cloud_model(ages_sky_cloud_model* m)
{
    m->coverage = clampf(m->coverage, 0.0f, 1.0f);
    m->density_per_m = clampf(m->density_per_m, 0.0f, 10.0f);
    m->shape_noise_tiles_per_km = clampf(m->shape_noise_tiles_per_km, 1e-4f, 1000.0f);
    m->detail_noise_tiles_per_km = clampf(m->detail_noise_tiles_per_km, 1e-4f, 1000.0f);
    m->detail_erosion = clampf(m->detail_erosion, 0.0f, 1.0f);
    m->coverage_map_tiles_per_km = clampf(m->coverage_map_tiles_per_km, 1e-4f, 1000.0f);
    m->bottom_softness = clampf(m->bottom_softness, 0.0f, 1.0f);
    m->top_softness = clampf(m->top_softness, 0.0f, 1.0f);
    m->anvil_bias = clampf(m->anvil_bias, 0.0f, 1.0f);
    m->wind_velocity_m_per_s.x = clampf(m->wind_velocity_m_per_s.x, -1000.0f, 1000.0f); // AGES-AXIS-OK: per component
    m->wind_velocity_m_per_s.y = clampf(m->wind_velocity_m_per_s.y, -1000.0f, 1000.0f); // AGES-AXIS-OK: per component
    m->wind_velocity_m_per_s.z = clampf(m->wind_velocity_m_per_s.z, -1000.0f, 1000.0f); // AGES-AXIS-OK: per component
    clamp_rgb(&m->albedo, 0.0f, 1.0f);
    clamp_rgb(&m->emissive, 0.0f, 1e9f);
    m->phase_g = clampf(m->phase_g, -0.99f, 0.99f);
    m->phase_g2 = clampf(m->phase_g2, -0.99f, 0.99f);
    m->phase_blend = clampf(m->phase_blend, 0.0f, 1.0f);
    m->ms_scattering_factor = clampf(m->ms_scattering_factor, 0.0f, 1.0f);
    m->ms_extinction_factor = clampf(m->ms_extinction_factor, 0.0f, 1.0f);
    m->ms_phase_factor = clampf(m->ms_phase_factor, 0.0f, 1.0f);
    m->_pad0 = 0;
}

// Presets other than DESKTOP are our own trade-offs.
void apply_preset(int32_t preset, ages_sky_quality* q)
{
    switch (preset) {
    case AGES_SKY_PRESET_LOW_END:
        q->features &= ~uint32_t(AGES_SKY_FEATURE_CLOUD_SKY_AO);
        q->atmosphere_flags &= ~uint32_t(AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW);
        q->transmittance_lut_width = 128;
        q->transmittance_lut_height = 32;
        q->sky_view_lut_width = 128;
        q->sky_view_lut_height = 72;
        q->ap_volume_width = 16;
        q->ap_volume_depth_slices = 16;
        q->sample_count_max = 16.0f;
        q->fast_sky_sample_count_max = 16.0f;
        q->fog_flags &= ~uint32_t(AGES_SKY_VFOG_LOCAL_LIGHT_SHADOWS);
        q->fog_grid_pixel_size = 24;
        q->fog_grid_size_z = 48;
        q->cloud_view_ray_sample_max_count = 256.0f;
        q->cloud_shadow_view_ray_sample_max_count = 32.0f;
        q->cloud_shadow_map_max_resolution = 1024;
        q->cloud_shadow_map_ray_sample_max_count = 64.0f;
        q->local_fog_tile_max_instance_count = 16;
        break;
    case AGES_SKY_PRESET_LUT_ONLY:
        q->features = AGES_SKY_FEATURE_ATMOSPHERE | AGES_SKY_FEATURE_HEIGHT_FOG;
        q->atmosphere_flags &= ~uint32_t(AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW | AGES_SKY_ATMO_PER_PIXEL_NOISE);
        break;
    case AGES_SKY_PRESET_CINEMATIC:
        q->atmosphere_flags |= AGES_SKY_ATMO_LUT32 | AGES_SKY_ATMO_MS_HIGH_QUALITY;
        q->transmittance_lut_sample_count = 40.0f;
        q->sample_count_max = 64.0f;
        q->fast_sky_sample_count_max = 64.0f;
        q->fog_grid_pixel_size = 8;
        q->fog_grid_size_z = 128;
        q->cloud_rt_mode = AGES_SKY_CLOUD_RT_FULL_TRACE;
        q->cloud_view_ray_sample_max_count = 1024.0f;
        q->cloud_shadow_view_ray_sample_max_count = 160.0f;
        q->cloud_shadow_map_ray_sample_max_count = 256.0f;
        break;
    default:
        break;
    }
}

bool quality_finite(const ages_sky_quality& q)
{
    return finite_range(&q, offsetof(ages_sky_quality, ap_volume_depth_km), offsetof(ages_sky_quality, fog_flags)) &&
           finite(q.fog_depth_distribution_scale) && finite(q.fog_history_weight) &&
           finite_range(&q, offsetof(ages_sky_quality, fog_inverse_squared_light_distance_bias_scale),
                        offsetof(ages_sky_quality, cloud_flags)) &&
           finite_range(&q, offsetof(ages_sky_quality, cloud_distance_to_sample_max_count_km),
                        offsetof(ages_sky_quality, cloud_shadow_map_max_resolution)) &&
           finite_range(&q, offsetof(ages_sky_quality, cloud_shadow_map_snap_length_km),
                        offsetof(ages_sky_quality, cloud_shadow_map_spatial_filtering)) &&
           finite(q.cloud_shadow_temporal_new_frame_weight) && finite(q.cloud_shadow_temporal_cut_history_rad) &&
           finite(q.cloud_sky_ao_snap_length_km) &&
           finite_range(&q, offsetof(ages_sky_quality, cloud_uv_noise_sample_acceptance_weight),
                        offsetof(ages_sky_quality, local_fog_flags)) &&
           finite(q.local_fog_global_start_distance_m) && finite(q.local_fog_max_density_into_volumetric_fog);
}

// Unit vector in double so that huge and tiny inputs stay finite.
bool normalize_vec3(ages_vec3* v)
{
    const double x = v->x, y = v->y, z = v->z; // AGES-AXIS-OK: component copy
    const double len = __builtin_sqrt(x * x + y * y + z * z);
    if (!(len > 1e-12)) return false;
    *v = ages_vec3{float(x / len), float(y / len), float(z / len)};
    return true;
}

}  // namespace

void default_quality(int32_t preset, ages_sky_quality* out)
{
    ages_sky_epic_default_quality(out);
    apply_preset(preset, out);
}

void default_atmosphere(ages_sky_atmosphere* out) { ages_sky_epic_default_atmosphere(out); }
void default_height_fog(ages_sky_height_fog* out) { ages_sky_epic_default_height_fog(out); }

void default_clouds(ages_sky_clouds* out)
{
    ages_sky_epic_default_clouds(out);
    default_cloud_model(&out->model);
}

void default_light(const ages_space& space, ages_sky_light* out)
{
    ages_sky_epic_default_light(out);
    out->direction_to_light = space.up;
}

void default_fog_volume(ages_sky_fog_volume_desc* out)
{
    ages_sky_epic_default_fog_volume(out);
    out->transform.rot = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    out->transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
}

ages_result accept_quality(const ages_space&, const ages_sky_quality* in, ages_sky_quality* out)
{
    ages_sky_quality q;
    default_quality(AGES_SKY_PRESET_DESKTOP, &q);
    const ages_result r = overlay(in, &q, sizeof(q), AGES_SKY_QUALITY_VERSION);
    if (r != AGES_OK) return r;
    if (!quality_finite(q)) return AGES_ERR_INVALID_ARG;
    ages_sky_epic_clamp_quality(&q);
    *out = q;
    return AGES_OK;
}

ages_result accept_atmosphere(const ages_space&, const ages_sky_atmosphere* in, ages_sky_atmosphere* out)
{
    ages_sky_atmosphere a;
    default_atmosphere(&a);
    const ages_result r = overlay(in, &a, sizeof(a), AGES_SKY_ATMOSPHERE_VERSION);
    if (r != AGES_OK) return r;
    if (!finite_range(&a, offsetof(ages_sky_atmosphere, position), sizeof(a))) return AGES_ERR_INVALID_ARG;
    ages_sky_epic_clamp_atmosphere(&a);
    *out = a;
    return AGES_OK;
}

ages_result accept_height_fog(const ages_space&, const ages_sky_height_fog* in, ages_sky_height_fog* out)
{
    ages_sky_height_fog f;
    default_height_fog(&f);
    const ages_result r = overlay(in, &f, sizeof(f), AGES_SKY_HEIGHT_FOG_VERSION);
    if (r != AGES_OK) return r;
    if (!finite_range(&f, offsetof(ages_sky_height_fog, origin), sizeof(f))) return AGES_ERR_INVALID_ARG;
    ages_sky_epic_clamp_height_fog(&f);
    *out = f;
    return AGES_OK;
}

ages_result accept_clouds(const ages_space&, const ages_sky_clouds* in, ages_sky_clouds* out)
{
    ages_sky_clouds c;
    default_clouds(&c);
    const ages_result r = overlay(in, &c, sizeof(c), AGES_SKY_CLOUDS_VERSION);
    if (r != AGES_OK) return r;
    if (!finite_range(&c, offsetof(ages_sky_clouds, layer_bottom_altitude_km),
                      offsetof(ages_sky_clouds, tracing_max_distance_mode)) ||
        !finite_range(&c, offsetof(ages_sky_clouds, tracing_max_distance_km), offsetof(ages_sky_clouds, model)) ||
        !finite_range(&c.model, 0, offsetof(ages_sky_cloud_model, seed)))
        return AGES_ERR_INVALID_ARG;
    ages_sky_epic_clamp_clouds(&c);
    clamp_cloud_model(&c.model);
    *out = c;
    return AGES_OK;
}

ages_result accept_light(const ages_space& space, const ages_sky_light* in, ages_sky_light* out)
{
    // The light block has no size/version header: it is copied whole.
    (void)space;
    if (!in) return AGES_ERR_INVALID_ARG;
    ages_sky_light l = *in;
    if (!finite_range(&l, 0, offsetof(ages_sky_light, flags))) return AGES_ERR_INVALID_ARG;
    if (!normalize_vec3(&l.direction_to_light)) return AGES_ERR_INVALID_ARG;
    ages_sky_epic_clamp_light(&l);
    *out = l;
    return AGES_OK;
}

ages_result accept_fog_volume(const ages_space&, const ages_sky_fog_volume_desc* in, ages_sky_fog_volume_desc* out)
{
    if (!in) return AGES_ERR_INVALID_ARG;
    ages_sky_fog_volume_desc d = *in;
    if (!finite_range(&d, 0, offsetof(ages_sky_fog_volume_desc, sort_priority))) return AGES_ERR_INVALID_ARG;
    ages_quat& q = d.transform.rot;
    const double x = q.x, y = q.y, z = q.z, w = q.w; // AGES-AXIS-OK: quaternion components
    const double len = __builtin_sqrt(x * x + y * y + z * z + w * w);
    if (!(len > 1e-12)) return AGES_ERR_INVALID_ARG;
    q = ages_quat{float(x / len), float(y / len), float(z / len), float(w / len)};
    float* p = &d.transform.pos.x; // AGES-AXIS-OK: per component
    float* s = &d.transform.scale.x; // AGES-AXIS-OK: per component
    for (int i = 0; i < 3; ++i) {
        p[i] = clampf(p[i], -1e12f, 1e12f);
        s[i] = clampf(s[i], -1e9f, 1e9f);
    }
    d.transform._pad0 = d.transform._pad1 = 0.0f;
    ages_sky_epic_clamp_fog_volume(&d);
    *out = d;
    return AGES_OK;
}

ages_result write_block(void* out, const void* src, uint32_t bytes, uint32_t version)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    Header h;
    memcpy(&h, out, sizeof(h));
    if (h.size < sizeof(Header)) return AGES_ERR_INVALID_ARG;
    if (h.version < 1 || h.version > version) return AGES_ERR_VERSION;
    const uint32_t n = h.size < bytes ? h.size & ~3u : bytes;
    memcpy(static_cast<char*>(out) + sizeof(Header), static_cast<const char*>(src) + sizeof(Header), n - sizeof(Header));
    return AGES_OK;
}

void rebuild_setup(const ages_space& space, Sky* sky)
{
    const double position[3] = {sky->atmosphere.position.x, sky->atmosphere.position.y,
                                sky->atmosphere.position.z}; // AGES-AXIS-OK: component copy
    ages_sky_epic_atmosphere_init(&sky->atmosphere, position, &space, &sky->setup);
}

}  // namespace sky
}  // namespace ages
