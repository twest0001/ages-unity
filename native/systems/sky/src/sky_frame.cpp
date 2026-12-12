// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// build_frame and the light queries: view state, re-basing in double, pass and
// dirty bits, resource sizes. The physics and the engine-derived constant
// layouts come from epic/.
#include <algorithm>

#include "sky_internal.hpp"
#include "sky_math.hpp"

namespace ages {
namespace sky {
namespace {

constexpr float kAmbientCos = 0.999961923f; // 0.5 degrees

// FNV-1a 32 over explicit fields: used to detect changed inputs between frames.
struct Key {
    uint32_t h = 2166136261u;
    void add(const void* p, size_t n)
    {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
    }
    template <class T>
    void add(const T& v)
    {
        add(&v, sizeof(v));
    }
    uint32_t value() const { return h ? h : 1u; } // 0 means "never"
};

struct Passes {
    bool atmosphere = false;     // constants are live
    bool atmosphere_main = false; // the sky is drawn in this view
    bool fog = false;
    bool volumetric_fog = false;
    bool clouds = false;
    bool cloud_shadow[AGES_SKY_MAX_LIGHTS] = {false, false};
    bool sky_ao = false;
    bool local_fog = false;
};

Passes select_passes(const Sky& s, const View& v, const ages_sky_frame_input& in)
{
    Passes p;
    const uint32_t features = s.quality.features;
    const int32_t kind = v.desc.kind;
    const bool fog_show = (in.flags & AGES_SKY_FRAME_FOG_SHOW) != 0;

    p.atmosphere = s.atmosphere.enabled && (features & AGES_SKY_FEATURE_ATMOSPHERE);
    p.atmosphere_main = p.atmosphere && (kind != AGES_SKY_VIEW_MAIN || (s.atmosphere.flags & AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN));

    const ages_sky_height_fog& f = s.height_fog;
    p.fog = fog_show && f.enabled && (features & AGES_SKY_FEATURE_HEIGHT_FOG) &&
            (kind != AGES_SKY_VIEW_MAIN || (f.flags & AGES_SKY_FOG_RENDER_IN_MAIN)) &&
            (kind != AGES_SKY_VIEW_REFLECTION || (f.flags & AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS)) &&
            (kind != AGES_SKY_VIEW_SKY_CAPTURE || (f.flags & AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE));
    p.volumetric_fog = p.fog && kind == AGES_SKY_VIEW_MAIN && (f.flags & AGES_SKY_FOG_VOLUMETRIC) &&
                       (features & AGES_SKY_FEATURE_VOLUMETRIC_FOG) && f.volumetric_distance_m > 0.0f;

    const ages_sky_clouds& c = s.clouds;
    const bool clouds_on = c.enabled && (features & AGES_SKY_FEATURE_CLOUDS);
    p.clouds = clouds_on && (kind != AGES_SKY_VIEW_MAIN || (c.flags & AGES_SKY_CLOUDS_RENDER_IN_MAIN)) &&
               (kind != AGES_SKY_VIEW_SKY_CAPTURE || (c.flags & AGES_SKY_CLOUDS_VISIBLE_IN_SKY_CAPTURE));
    if (clouds_on && (features & AGES_SKY_FEATURE_CLOUD_SHADOWS)) {
        for (uint32_t i = 0; i < s.light_count; ++i) {
            const uint32_t need = AGES_SKY_LIGHT_ENABLED | AGES_SKY_LIGHT_CAST_CLOUD_SHADOWS;
            p.cloud_shadow[i] = (s.lights[i].flags & need) == need;
        }
    }
    p.sky_ao = clouds_on && (features & AGES_SKY_FEATURE_CLOUD_SKY_AO);
    p.local_fog = fog_show && (features & AGES_SKY_FEATURE_LOCAL_FOG) && s.volume_count > 0;
    return p;
}

// Volumes of this sky that the view can see, as sort keys. ctx->sort_keys holds
// two halves: the keys, then the pool slot of each candidate. Returns the number
// of candidates and the nearest distance at which any of their fog starts.
uint32_t cull_fog_volumes(ages_plugin_ctx& ctx, uint64_t sky, const ages_sky_frame_input& in, const ages_space& space,
                          float* depth_bound_start)
{
    // Frustum planes of the unjittered matrix (column-major, m[col * 4 + row]).
    const float* m = in.camera_relative_to_clip;
    const bool zero_to_one = (in.clip_flags & AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE) != 0;
    float planes[6][4];
    uint32_t plane_count = 0;
    for (int axis = 0; axis < 3; ++axis) {
        for (int side = 0; side < 2; ++side) {
            const float sign = side ? -1.0f : 1.0f;
            float p[4];
            for (int c = 0; c < 4; ++c) {
                const float w = (axis == 2 && side == 0 && zero_to_one) ? 0.0f : m[c * 4 + 3];
                p[c] = w + sign * m[c * 4 + axis];
            }
            const float length = __builtin_sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            if (!(length > 1e-12f) || !finite(length)) continue; // e.g. an infinite far plane
            for (int c = 0; c < 4; ++c) planes[plane_count][c] = p[c] / length;
            ++plane_count;
        }
    }

    const uint32_t total = ctx.volumes.size();
    uint64_t* keys = ctx.sort_keys.data();
    uint64_t* slots = keys + total;
    uint32_t count = 0;
    float nearest = __FLT_MAX__;
    for (uint32_t i = 0; i < total; ++i) {
        const uint32_t slot = ctx.volumes.index_at(i);
        const Volume& v = ctx.volume_data[slot];
        const ages_sky_fog_volume_desc& d = v.desc;
        if (v.sky != sky || !d.enabled || !(d.radial_density > 0.0f || d.height_density > 0.0f)) continue;
        const float center[3] = {float(double(d.transform.pos.x) - in.camera_position[0]),
                                 float(double(d.transform.pos.y) - in.camera_position[1]),
                                 float(double(d.transform.pos.z) - in.camera_position[2])}; // AGES-AXIS-OK: per component
        const float radius = ages_sky_epic_fog_volume_radius(&d, &space);
        if (!(radius > 0.0f) || !finite(radius)) continue;
        bool visible = true;
        for (uint32_t p = 0; p < plane_count && visible; ++p)
            visible = planes[p][0] * center[0] + planes[p][1] * center[1] + planes[p][2] * center[2] + planes[p][3] >=
                      -radius;
        if (!visible) continue;
        const float distance = __builtin_sqrtf(ages_sky_epic_dot3(center, center));
        if (!finite(distance)) continue;
        const float start = float(d.start_distance_m / double(space.meters_per_unit));
        const float edge = distance - radius;
        const float from = start > edge ? start : edge;
        if (from < nearest) nearest = from;
        keys[count] = ages_sky_epic_fog_volume_sort_key(d.sort_priority, distance, count);
        slots[count] = slot;
        ++count;
    }
    *depth_bound_start = nearest;
    return count;
}

uint32_t pass_bits(const Sky& s, const View& v, const Passes& p)
{
    uint32_t bits = 0;
    const int32_t kind = v.desc.kind;
    if (p.atmosphere) {
        if (s.quality.atmosphere_flags & AGES_SKY_ATMO_FAST_SKY_LUT) bits |= AGES_SKY_PASS_SKY_VIEW_LUT;
        bits |= AGES_SKY_PASS_AP_VOLUME;
        if (p.atmosphere_main) {
            bits |= AGES_SKY_PASS_SKY;
            if (kind != AGES_SKY_VIEW_SKY_CAPTURE) bits |= AGES_SKY_PASS_AERIAL_PERSPECTIVE;
        }
    }
    if (p.fog) bits |= AGES_SKY_PASS_HEIGHT_FOG;
    if (p.volumetric_fog) bits |= AGES_SKY_PASS_VOLUMETRIC_FOG;
    if (p.cloud_shadow[0]) bits |= AGES_SKY_PASS_CLOUD_SHADOW_0;
    if (p.cloud_shadow[1]) bits |= AGES_SKY_PASS_CLOUD_SHADOW_1;
    if (p.sky_ao) bits |= AGES_SKY_PASS_CLOUD_SKY_AO;
    if (p.clouds) bits |= AGES_SKY_PASS_CLOUDS;
    if (p.local_fog) bits |= AGES_SKY_PASS_LOCAL_FOG;
    if (s.light_count > 1 && (s.lights[1].flags & AGES_SKY_LIGHT_ENABLED)) bits |= AGES_SKY_PASS_SECOND_LIGHT;
    return bits;
}

// LUT inputs: the atmosphere version plus the quality knobs that change texels.
uint32_t lut_key(const Sky& s)
{
    const ages_sky_quality& q = s.quality;
    Key k;
    k.add(s.setup.lut_version);
    k.add(q.transmittance_lut_width);
    k.add(q.transmittance_lut_height);
    k.add(q.multi_scattering_lut_width);
    k.add(q.multi_scattering_lut_height);
    k.add(q.transmittance_lut_sample_count);
    k.add(q.multi_scattering_lut_sample_count);
    k.add(q.atmosphere_flags & (AGES_SKY_ATMO_LUT32 | AGES_SKY_ATMO_TRANSMITTANCE_SMALL | AGES_SKY_ATMO_MS_HIGH_QUALITY));
    return k.value();
}

// The distant sky light also depends on the lights.
uint32_t distant_key(const Sky& s, uint32_t lut)
{
    Key k;
    k.add(lut);
    k.add(s.quality.distant_sky_light_altitude_km);
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
        const ages_sky_light& l = s.lights[i];
        const bool on = i < s.light_count && (l.flags & AGES_SKY_LIGHT_ENABLED);
        k.add(uint32_t(on));
        if (!on) continue;
        k.add(l.direction_to_light);
        k.add(l.illuminance_lux);
        k.add(l.color);
    }
    return k.value();
}

// Ambient SH / reflection capture: parameters exactly, light directions with a
// tolerance (checked separately).
uint32_t ambient_key(const Sky& s, uint32_t lut, bool clouds)
{
    Key k;
    k.add(lut);
    k.add(s.atmosphere.sky_luminance_factor);
    k.add(s.atmosphere.sky_and_ap_luminance_factor);
    k.add(uint32_t(clouds));
    if (clouds) k.add(&s.clouds.layer_bottom_altitude_km, sizeof(ages_sky_clouds) - offsetof(ages_sky_clouds, layer_bottom_altitude_km));
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
        const ages_sky_light& l = s.lights[i];
        const bool on = i < s.light_count && (l.flags & AGES_SKY_LIGHT_ENABLED);
        k.add(uint32_t(on));
        if (!on) continue;
        k.add(l.illuminance_lux);
        k.add(l.color);
    }
    return k.value();
}

bool light_moved(const Sky& s, const View& v)
{
    for (uint32_t i = 0; i < s.light_count; ++i) {
        const ages_vec3 d = s.lights[i].direction_to_light;
        const float* last = v.ambient_light_dir[i];
        if (d.x * last[0] + d.y * last[1] + d.z * last[2] < kAmbientCos) return true; // AGES-AXIS-OK: dot product
    }
    return false;
}

ages_result check_input(const ages_sky_frame_input* in)
{
    if (!in) return AGES_ERR_INVALID_ARG;
    if (in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_SKY_FRAME_INPUT_VERSION) return AGES_ERR_VERSION;
    for (int i = 0; i < 3; ++i)
        if (!(in->camera_position[i] > -1e15 && in->camera_position[i] < 1e15)) return AGES_ERR_INVALID_ARG;
    const float* f = &in->camera_forward.x; // AGES-AXIS-OK: per component
    if (!finite_all(f, 3) || !finite_all(in->camera_relative_to_clip, 16) ||
        !finite_all(&in->jitter_pixels.x, 3)) // AGES-AXIS-OK: per component
        return AGES_ERR_INVALID_ARG;
    if (!(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] > 1e-12f)) return AGES_ERR_INVALID_ARG;
    if (!(in->near_plane > 0.0f) || !finite(in->near_plane)) return AGES_ERR_INVALID_ARG;
    const uint32_t max_size = 16384;
    if (!in->viewport_width || !in->viewport_height || in->viewport_width > max_size || in->viewport_height > max_size ||
        in->buffer_width < in->viewport_width || in->buffer_height < in->viewport_height || in->buffer_width > max_size ||
        in->buffer_height > max_size)
        return AGES_ERR_INVALID_ARG;
    if (!(in->delta_time >= 0.0f) || !finite(in->delta_time)) return AGES_ERR_INVALID_ARG;
    if (!(in->pre_exposure > 0.0f) || !finite(in->pre_exposure)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

// Wind offset period: a whole number of noise tiles for any tile frequency
// given to three decimals per kilometre, so wrapping never shows.
constexpr double kWindPeriodMetres = 1.0e6;

// Simulation clock and cloud wind, advanced once per host frame by a main view.
void advance_clock(Sky& s, const View& v, const ages_sky_frame_input& in, double mpu)
{
    if (v.desc.kind != AGES_SKY_VIEW_MAIN) return;
    if (s.has_frame && s.last_frame_index == in.frame_index) return;
    s.has_frame = 1;
    s.last_frame_index = in.frame_index;
    const double delta = in.delta_time > 10.0f ? 10.0 : double(in.delta_time);
    s.time += delta;
    const ages_vec3 wind = s.clouds.model.wind_velocity_m_per_s;
    const float velocity[3] = {wind.x, wind.y, wind.z}; // AGES-AXIS-OK: vec3 copy
    for (int i = 0; i < 3; ++i)
        s.wind_offset[i] = __builtin_fmod(s.wind_offset[i] + double(velocity[i]) * delta / mpu, kWindPeriodMetres / mpu);
}

// The constants of our own cloud density model.
void fill_cloud_model(const Sky& s, double mpu, ages_sky_gpu_clouds* out)
{
    const ages_sky_cloud_model& m = s.clouds.model;
    const double per_km = mpu / 1000.0; // tiles per km -> tiles per host unit
    out->model_shape = ages_sky_epic_f4(m.coverage, float(m.density_per_m * mpu),
                                        float(m.shape_noise_tiles_per_km * per_km),
                                        float(m.detail_noise_tiles_per_km * per_km));
    out->model_profile = ages_sky_epic_f4(m.detail_erosion, m.bottom_softness, m.top_softness, m.anvil_bias);
    out->model_wind_offset = ages_sky_epic_f4(float(s.wind_offset[0]), float(s.wind_offset[1]), float(s.wind_offset[2]),
                                              float(m.coverage_map_tiles_per_km * per_km));
    out->model_albedo = ages_sky_epic_f4(m.albedo.r, m.albedo.g, m.albedo.b, m.phase_blend);
    out->model_phase = ages_sky_epic_f4(m.phase_g, m.phase_g2, m.ms_scattering_factor, m.ms_extinction_factor);
    out->model_emissive = ages_sky_epic_f4(m.emissive.r, m.emissive.g, m.emissive.b, m.ms_phase_factor);
}

void fill_view(const Sky& s, const View& v, const ages_space& space, const ages_sky_frame_input& in,
               const float referential[16], const float jittered[16], const float jittered_inv[16],
               const float unjittered_inv[16], const float prev[16], ages_sky_gpu_view* out)
{
    memcpy(out->cr_to_clip.m, jittered, sizeof(out->cr_to_clip.m));
    memcpy(out->clip_to_cr.m, jittered_inv, sizeof(out->clip_to_cr.m));
    memcpy(out->cr_to_clip_unjittered.m, in.camera_relative_to_clip, sizeof(out->cr_to_clip_unjittered.m));
    memcpy(out->clip_to_cr_unjittered.m, unjittered_inv, sizeof(out->clip_to_cr_unjittered.m));
    memcpy(out->prev_cr_to_clip_unjittered.m, prev, sizeof(out->prev_cr_to_clip_unjittered.m));
    memcpy(out->sky_view_lut_referential.m, referential, sizeof(out->sky_view_lut_referential.m));

    const float mpu = space.meters_per_unit;
    out->camera_position = ages_sky_epic_f4(float(in.camera_position[0]), float(in.camera_position[1]),
                                            float(in.camera_position[2]), in.near_plane);
    float forward[3];
    ages_sky_epic_vec3(in.camera_forward, forward);
    ages_sky_epic_normalize3(forward);
    out->view_forward = ages_sky_epic_f4(forward[0], forward[1], forward[2],
                                         (in.clip_flags & AGES_SKY_CLIP_ORTHOGRAPHIC) ? 1.0f : 0.0f);
    out->up = ages_sky_epic_f4(space.up.x, space.up.y, space.up.z, mpu / 1000.0f); // AGES-AXIS-OK: space->up
    out->units = ages_sky_epic_f4(1000.0f / mpu, mpu, 1.0f / mpu, mpu);
    const float vw = float(in.viewport_width), vh = float(in.viewport_height);
    const float bw = float(in.buffer_width), bh = float(in.buffer_height);
    out->viewport = ages_sky_epic_f4(vw, vh, 1.0f / vw, 1.0f / vh);
    out->buffer = ages_sky_epic_f4(bw, bh, 1.0f / bw, 1.0f / bh);
    const bool has_prev = v.frames_built != 0;
    out->jitter = ages_sky_epic_f4(in.jitter_pixels.x, in.jitter_pixels.y, // AGES-AXIS-OK: pixel offsets
                                   has_prev ? v.prev_jitter[0] : in.jitter_pixels.x,
                                   has_prev ? v.prev_jitter[1] : in.jitter_pixels.y);
    const bool reversed = (in.clip_flags & AGES_SKY_CLIP_REVERSED_Z) != 0;
    const float uv_y_sign = (in.clip_flags & AGES_SKY_CLIP_UV_Y_DOWN) ? -1.0f : 1.0f;
    out->exposure = ages_sky_epic_f4(in.pre_exposure, 1.0f / in.pre_exposure, reversed ? 0.0f : 1.0f, uv_y_sign);
    out->time = ages_sky_epic_f4(float(__builtin_fmod(s.time, 4096.0)), in.delta_time, 0.0f, 0.0f);
    out->frame = ages_sky_u4{in.frame_index, in.frame_index % 8u, in.clip_flags, uint32_t(v.desc.kind)};
}

}  // namespace

ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_view view,
                                  const ages_sky_frame_input* input, ages_sky_frame_output* out,
                                  ages_sky_gpu_constants* out_constants, const ages_view* out_fog_volumes)
{
    if (!ctx || !out || !out_constants) return AGES_ERR_INVALID_ARG;
    Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    View* v = ctx->view(sky.id, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    ages_result r = check_input(input);
    if (r != AGES_OK) return r;
    if (out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_SKY_FRAME_OUTPUT_VERSION) return AGES_ERR_VERSION;
    if (out_fog_volumes && out_fog_volumes->count &&
        (!out_fog_volumes->data || out_fog_volumes->stride < sizeof(ages_sky_gpu_fog_volume)))
        return AGES_ERR_INVALID_ARG;
    const ages_sky_frame_input in = *input;
    const ages_space& space = ctx->host.space();

    // Everything that can fail comes before any state change.
    float jittered[16], jittered_inv[16], unjittered_inv[16];
    const float uv_y_sign = (in.clip_flags & AGES_SKY_CLIP_UV_Y_DOWN) ? -1.0f : 1.0f;
    jitter_clip(in.camera_relative_to_clip, 2.0f * in.jitter_pixels.x / float(in.viewport_width), // AGES-AXIS-OK: pixels
                uv_y_sign * 2.0f * in.jitter_pixels.y / float(in.viewport_height), jittered);     // AGES-AXIS-OK: pixels
    if (!invert4(jittered, jittered_inv) || !invert4(in.camera_relative_to_clip, unjittered_inv))
        return AGES_ERR_INVALID_ARG;

    // The sort scratch grows here, so a frame cannot fail halfway.
    if (s->volume_count && !ctx->sort_keys.resize(2 * ctx->volumes.size())) return AGES_ERR_OUT_OF_MEMORY;

    const bool camera_cut = (in.flags & AGES_SKY_FRAME_CAMERA_CUT) != 0 || v->frames_built == 0;
    advance_clock(*s, *v, in, space.meters_per_unit);
    Passes p = select_passes(*s, *v, in);

    // Local fog: cull, then keep the highest priority, nearest volumes, drawn
    // from the lowest priority and farthest.
    const bool local_fog_active = p.local_fog; // tile resources exist while the sky has volumes
    uint32_t fog_volumes = 0;
    float depth_bound_start = __FLT_MAX__;
    if (local_fog_active) {
        const uint32_t candidates = cull_fog_volumes(*ctx, sky.id, in, space, &depth_bound_start);
        uint32_t capacity = out_fog_volumes ? uint32_t(out_fog_volumes->count > AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW
                                                           ? AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW
                                                           : out_fog_volumes->count)
                                            : 0;
        if (capacity > s->quality.local_fog_tile_max_instance_count)
            capacity = s->quality.local_fog_tile_max_instance_count;
        fog_volumes = candidates < capacity ? candidates : capacity;
        uint64_t* keys = ctx->sort_keys.data();
        const uint64_t* slots = keys + ctx->volumes.size();
        if (fog_volumes && fog_volumes < candidates) std::nth_element(keys, keys + fog_volumes, keys + candidates);
        std::sort(keys, keys + fog_volumes, [](uint64_t a, uint64_t b) { return a > b; });
        uint8_t* records = static_cast<uint8_t*>(const_cast<void*>(out_fog_volumes ? out_fog_volumes->data : nullptr));
        for (uint32_t i = 0; i < fog_volumes; ++i) {
            ages_sky_gpu_fog_volume record;
            ages_sky_epic_fog_volume_pack(&ctx->volume_data[uint32_t(slots[keys[i] & 0xFFFFu])].desc, &space,
                                          in.camera_position, &record);
            memcpy(records + size_t(i) * out_fog_volumes->stride, &record, sizeof(record));
        }
        p.local_fog = fog_volumes > 0;
    }

    ages_sky_epic_view_data view_data;
    ages_sky_epic_compute_view_data(&s->setup, &space, in.camera_position, &in.camera_forward.x, // AGES-AXIS-OK: vec3
                                    &view_data);

    float prev[16];
    if (camera_cut) {
        memcpy(prev, in.camera_relative_to_clip, sizeof(prev));
    } else {
        const double move[3] = {in.camera_position[0] - v->prev_camera[0], in.camera_position[1] - v->prev_camera[1],
                                in.camera_position[2] - v->prev_camera[2]};
        translate_rhs(v->prev_cr_to_clip, move, prev);
    }

    ages_sky_gpu_constants& gc = *out_constants;
    memset(&gc, 0, sizeof(gc));
    ages_sky_resource_sizes sizes = {};

    fill_view(*s, *v, space, in, view_data.referential, jittered, jittered_inv, unjittered_inv, prev, &gc.view);

    ages_sky_light_result results[AGES_SKY_MAX_LIGHTS];
    ages_sky_epic_light_gpu(s->lights, s->light_count, p.atmosphere ? &s->setup : nullptr, &space, &gc.lights, results);

    ages_sky_epic_atmosphere_gpu(&s->setup, &s->atmosphere, &s->quality, &view_data, &gc.atmosphere, &sizes);
    gc.atmosphere.sky_ap_luminance_factor.w = (in.flags & AGES_SKY_FRAME_FOG_SHOW) ? 1.0f : 0.0f;
    gc.atmosphere.ap_misc.y = ages_sky_epic_ap_start_depth_km(s->atmosphere.aerial_perspective_start_depth_km,
                                                              in.near_plane, space.meters_per_unit);

    // Height fog. Only a light marked as the fog's sun drives its lobe.
    if (p.fog) {
        ages_sky_gpu_lights fog_lights = gc.lights;
        if (!(s->light_count && (s->lights[0].flags & AGES_SKY_LIGHT_FOG_SUN)))
            fog_lights.illuminance_outer_space[0].w = 0.0f;
        ages_sky_epic_height_fog_gpu(&s->height_fog, &space, in.camera_position, &fog_lights, &gc.height_fog);
    } else {
        gc.height_fog.directional_light.w = -1.0f;
    }

    // Volumetric fog. The history survives only while the pass runs every
    // frame into the same froxel grid.
    bool fog_history = false;
    float fog_uv_max[2] = {1.0f, 1.0f};
    if (p.volumetric_fog) {
        uint32_t grid[3];
        ages_sky_epic_fog_grid_size(in.buffer_width, in.buffer_height, &s->quality, grid);
        fog_history = !camera_cut && v->fog_history_valid &&
                      (s->quality.fog_flags & AGES_SKY_VFOG_TEMPORAL_REPROJECTION) &&
                      memcmp(grid, v->sizes.fog_grid_resource, sizeof(grid)) == 0;
        ages_sky_gpu_volumetric_fog& vf = gc.volumetric_fog;
        ages_sky_epic_volumetric_fog_gpu(&s->height_fog, &s->quality, &space, &in, fog_history, &vf, &sizes);
        gc.height_fog.volumetric.w = 1.0f;
        if (fog_history) {
            vf.prev_uv_max.x = v->prev_fog_uv_max[0]; // AGES-AXIS-OK: uv
            vf.prev_uv_max.y = v->prev_fog_uv_max[1]; // AGES-AXIS-OK: uv
            vf.prev_uv_max.w = v->fog_pre_exposure;
        }
        const uint32_t pixel = vf.view_grid.w;
        fog_uv_max[0] = float((in.viewport_width + pixel - 1) / pixel) / float(vf.resource_grid.x); // AGES-AXIS-OK: uv
        fog_uv_max[1] = float((in.viewport_height + pixel - 1) / pixel) / float(vf.resource_grid.y); // AGES-AXIS-OK: uv
        if ((s->height_fog.flags & AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS) &&
            !(s->height_fog.flags & AGES_SKY_FOG_INSCATTERING_TEXTURE)) {
            vf.directional_inscattering.x = gc.height_fog.directional_color.x; // AGES-AXIS-OK: rgb
            vf.directional_inscattering.y = gc.height_fog.directional_color.y; // AGES-AXIS-OK: rgb
            vf.directional_inscattering.z = gc.height_fog.directional_color.z; // AGES-AXIS-OK: rgb
        }
        if (!p.local_fog) vf.depth_offset.w = 0.0f;
    }

    // Clouds, their shadow maps and sky occlusion. The reconstruction history
    // lives only while the clouds are drawn every frame.
    const bool temporal_clouds = p.clouds && v->desc.kind == AGES_SKY_VIEW_MAIN &&
                                 !(in.clip_flags & AGES_SKY_CLIP_ORTHOGRAPHIC);
    if (temporal_clouds)
        ages_sky_epic_vrt_step(&v->vrt, &s->quality, in.buffer_width, in.buffer_height, camera_cut);
    else
        v->vrt.full_width = v->vrt.full_height = v->vrt.history_valid = 0;
    const bool clouds_used = p.clouds || p.sky_ao || p.cloud_shadow[0] || p.cloud_shadow[1];
    if (clouds_used) {
        ages_sky_gpu_clouds& c = gc.clouds;
        ages_sky_epic_clouds_gpu(&s->clouds, p.atmosphere ? &s->setup : nullptr, s->lights, s->light_count,
                                 &s->quality, &space, &in, v->desc.kind, &v->vrt, &c, &sizes);
        fill_cloud_model(*s, space.meters_per_unit, &c);
        if (c.render.w) c.reprojection.w = v->fog_pre_exposure; // AGES-AXIS-OK: history flag
        for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
            if (p.cloud_shadow[i]) continue;
            c.shadow_map_params[i].y = 0.0f; // no map is traced for this light
            sizes.cloud_shadow_map[i] = 0;
        }
        c.sky_ao.w = p.sky_ao ? 1.0f : 0.0f;
        if (!p.sky_ao) sizes.cloud_sky_ao = 0;
        if (!p.clouds) {
            sizes.cloud_trace[0] = sizes.cloud_trace[1] = 0;
            sizes.cloud_reconstruct[0] = sizes.cloud_reconstruct[1] = 0;
        }
    }
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i)
        if (!p.cloud_shadow[i]) gc.lights.ground_transmittance[i].w = 0.0f;

    if (local_fog_active) {
        uint32_t tile = s->quality.local_fog_tile_pixel_size;
        tile = tile < 8 ? 8 : (tile > 512 ? 512 : tile);
        const uint32_t tiles_x = (in.viewport_width + tile - 1) / tile;
        const uint32_t tiles_y = (in.viewport_height + tile - 1) / tile;
        sizes.local_fog_tiles[0] = tiles_x;
        sizes.local_fog_tiles[1] = tiles_y;
        sizes.local_fog_tiles[2] = s->quality.local_fog_tile_max_instance_count + 1; // slice 0 holds the count
        ages_sky_gpu_local_fog& lf = gc.local_fog;
        lf.counts.x = fog_volumes;
        lf.counts.y = tile;
        lf.counts.z = tiles_x; // AGES-AXIS-OK: tile counts
        lf.counts.w = tiles_y;
        const float global_m = s->quality.local_fog_global_start_distance_m;
        const float global = float((global_m > 0.1f ? global_m : 0.1f) / double(space.meters_per_unit));
        const bool into_volumetric = p.volumetric_fog && p.local_fog &&
                                     (s->quality.local_fog_flags & AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG);
        lf.params = ages_sky_epic_f4(global, s->quality.local_fog_max_density_into_volumetric_fog,
                                     into_volumetric ? 1.0f : 0.0f,
                                     p.local_fog && depth_bound_start > global ? depth_bound_start : global);
    }

    // Dirty bits.
    uint32_t dirty = 0;
    if (p.volumetric_fog && !fog_history) dirty |= AGES_SKY_DIRTY_FOG_HISTORY;
    if (temporal_clouds && !v->vrt.history_valid) dirty |= AGES_SKY_DIRTY_CLOUD_HISTORY;
    const uint32_t seed_key = s->clouds.model.seed + 1u ? s->clouds.model.seed + 1u : 1u;
    if (clouds_used && v->cloud_seed_key != seed_key) dirty |= AGES_SKY_DIRTY_CLOUD_NOISE;
    const uint32_t lut = lut_key(*s);
    const uint32_t distant = distant_key(*s, lut);
    if (p.atmosphere) {
        if (v->lut_key != lut) dirty |= AGES_SKY_DIRTY_TRANSMITTANCE_LUT | AGES_SKY_DIRTY_MULTI_SCATTERING;
        if ((s->quality.atmosphere_flags & AGES_SKY_ATMO_DISTANT_SKY_LIGHT) && v->distant_key != distant)
            dirty |= AGES_SKY_DIRTY_DISTANT_SKY_LIGHT;
    }
    const uint32_t ambient = ambient_key(*s, lut, p.clouds);
    const bool refresh_ambient = (p.atmosphere || p.clouds) && (v->ambient_key != ambient || light_moved(*s, *v));
    if (refresh_ambient) dirty |= AGES_SKY_DIRTY_AMBIENT;
    if (v->frames_built == 0 || memcmp(&sizes, &v->sizes, sizeof(sizes)) != 0) dirty |= AGES_SKY_DIRTY_RESOURCES;

    // Commit the view's temporal state.
    if (p.atmosphere) {
        v->lut_key = lut;
        v->distant_key = distant;
    }
    if (refresh_ambient) {
        v->ambient_key = ambient;
        for (uint32_t i = 0; i < s->light_count; ++i)
            ages_sky_epic_vec3(s->lights[i].direction_to_light, v->ambient_light_dir[i]);
    }
    if (clouds_used) v->cloud_seed_key = seed_key;
    v->fog_history_valid = p.volumetric_fog;
    memcpy(v->prev_fog_uv_max, fog_uv_max, sizeof(fog_uv_max));
    v->fog_pre_exposure = in.pre_exposure;
    memcpy(v->prev_cr_to_clip, in.camera_relative_to_clip, sizeof(v->prev_cr_to_clip));
    memcpy(v->prev_camera, in.camera_position, sizeof(v->prev_camera));
    v->prev_jitter[0] = in.jitter_pixels.x; // AGES-AXIS-OK: pixels
    v->prev_jitter[1] = in.jitter_pixels.y; // AGES-AXIS-OK: pixels
    v->sizes = sizes;
    if (v->frames_built != UINT32_MAX) ++v->frames_built;

    out->dirty = dirty;
    out->passes = pass_bits(*s, *v, p);
    out->fog_volume_count = fog_volumes;
    out->cloud_reconstruct_index = v->vrt.current_rt;
    out->lut_version = s->setup.lut_version;
    out->_pad0 = 0;
    out->sizes = sizes;
    memcpy(out->lights, results, sizeof(out->lights));
    return AGES_OK;
}

ages_result AGES_CALL light_transmittance(ages_plugin_ctx* ctx, ages_sky sky, const ages_vec3* directions,
                                          ages_sky_rgb* out, uint32_t count)
{
    if (!ctx || (count && (!directions || !out))) return AGES_ERR_INVALID_ARG;
    const Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const bool atmosphere = s->atmosphere.enabled && (s->quality.features & AGES_SKY_FEATURE_ATMOSPHERE);
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        float d[3];
        ages_sky_epic_vec3(directions[i], d);
        float t[3] = {1.0f, 1.0f, 1.0f};
        const float len_sq = ages_sky_epic_dot3(d, d);
        if (!finite_all(d, 3) || !(len_sq > 1e-12f) || !finite(len_sq))
            result = AGES_ERR_INVALID_ARG;
        else if (atmosphere)
            ages_sky_epic_transmittance_at_ground(&s->setup, &ctx->host.space(), d, t);
        out[i] = ages_sky_rgb{t[0], t[1], t[2]};
    }
    return result;
}

ages_result AGES_CALL lights_evaluate(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_light_result* out, uint32_t count)
{
    if (!ctx || count > AGES_SKY_MAX_LIGHTS || (count && !out)) return AGES_ERR_INVALID_ARG;
    const Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const bool atmosphere = s->atmosphere.enabled && (s->quality.features & AGES_SKY_FEATURE_ATMOSPHERE);
    ages_sky_gpu_lights gpu;
    ages_sky_light_result results[AGES_SKY_MAX_LIGHTS];
    ages_sky_epic_light_gpu(s->lights, s->light_count, atmosphere ? &s->setup : nullptr, &ctx->host.space(), &gpu,
                            results);
    memcpy(out, results, size_t(count) * sizeof(*out));
    return AGES_OK;
}

}  // namespace sky
}  // namespace ages
