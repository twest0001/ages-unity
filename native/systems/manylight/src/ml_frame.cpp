// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// build_frame: cull the scene's lights to one view, write the GPU records, the
// previous-frame mapping and the constant block, and advance the view.
#include "ml_internal.hpp"

namespace ages {
namespace manylight {
namespace {

// General 4x4 inverse by cofactors; false if singular. Layout agnostic.
bool invert4(const float m[16], float out[16])
{
    double inv[16];
    double a[16];
    for (int i = 0; i < 16; ++i) a[i] = double(m[i]);
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] +
             a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] -
             a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] +
             a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] -
              a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] -
             a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] +
             a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] -
             a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] +
              a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] +
             a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] -
             a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] +
              a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] -
              a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] -
             a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] +
             a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] -
              a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] +
              a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    const double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (det == 0.0 || !finite_d(det)) return false;
    const double scale = 1.0 / det;
    for (int i = 0; i < 16; ++i) {
        out[i] = float(inv[i] * scale);
        if (!finite_f(out[i])) return false;
    }
    return true;
}

// Previous clip matrix, taking positions relative to the CURRENT camera:
// prev * translate(current - previous). Column-major.
void reproject_matrix(const float prev[16], const double current[3], const double previous[3], float out[16])
{
    const float d[3] = {float(current[0] - previous[0]), float(current[1] - previous[1]),
                        float(current[2] - previous[2])};
    memcpy(out, prev, 16 * sizeof(float));
    for (int row = 0; row < 4; ++row) out[12 + row] += prev[row] * d[0] + prev[4 + row] * d[1] + prev[8 + row] * d[2];
}

// A camera-relative sphere against the near, far and side planes. A tangent
// <= 0 skips that pair of side planes.
bool sphere_in_view(const ages_manylight_frame_input& in, const ages_vec3& center, float radius)
{
    const float z = dot3(center, in.camera_forward);
    if (z + radius < in.near_plane) return false;
    if (in.far_plane > in.near_plane && z - radius > in.far_plane) return false;
    const float tx = in.tan_half_fov_x, ty = in.tan_half_fov_y;
    if (tx > 0.0f && fabsf(dot3(center, in.camera_right)) - z * tx > radius * sqrtf(1.0f + tx * tx)) return false;
    if (ty > 0.0f && fabsf(dot3(center, in.camera_up)) - z * ty > radius * sqrtf(1.0f + ty * ty)) return false;
    return true;
}

// Luminance of colour x intensity; the history ratio only needs it to be consistent.
float light_power(const ages_manylight_light_desc& d)
{
    const ages_vec3 weights = {0.2126f, 0.7152f, 0.0722f};
    return dot3(d.color, weights) * d.intensity;
}

void pack_light(const ages_manylight_light_desc& d, const ages_vec3& position_cr, float meters_per_unit,
                ages_manylight_gpu_light* g)
{
    memset(g, 0, sizeof(*g));
    memcpy(g->position_cr, &position_cr, sizeof(g->position_cr));
    g->inv_range = 1.0f / d.range;
    const ages_vec3 color = scale3(d.color, d.intensity / (meters_per_unit * meters_per_unit));
    memcpy(g->color, &color, sizeof(g->color));
    memcpy(g->direction, &d.direction, sizeof(g->direction));
    memcpy(g->tangent, &d.tangent, sizeof(g->tangent));
    const bool rect = d.type == AGES_MANYLIGHT_TYPE_RECT;
    const float min_radius = 0.01f / meters_per_unit;
    const float radius = rect ? 0.5f * d.rect_width : d.source_radius;
    g->source_radius = radius > min_radius ? radius : min_radius;
    g->source_length = rect ? 0.5f * d.rect_height : d.source_length;
    const bool soft = rect ? (d.rect_width > 0.0f || d.rect_height > 0.0f)
                           : (d.source_radius > 0.0f || d.source_length > 0.0f);
    g->flags = (uint32_t(d.type) & AGES_MANYLIGHT_GPU_TYPE_MASK) |
               ((d.flags & AGES_MANYLIGHT_LIGHT_CAST_SHADOW) ? AGES_MANYLIGHT_GPU_CAST_SHADOW : 0u) |
               (soft ? AGES_MANYLIGHT_GPU_SOFT : 0u) | ((d.layer_mask & 0xFFFFu) << AGES_MANYLIGHT_GPU_LAYER_SHIFT);
    if (d.type == AGES_MANYLIGHT_TYPE_SPOT) {
        const float cos_outer = cosf(d.spot_outer_angle_rad);
        const float delta = cosf(d.spot_inner_angle_rad) - cos_outer;
        g->spot_cos_outer = cos_outer;
        g->spot_scale = 1.0f / (delta > 1e-4f ? delta : 1e-4f);
    } else {
        g->spot_cos_outer = -1.0f;
    }
    g->diffuse_scale = d.diffuse_scale;
    g->specular_scale = d.specular_scale;
}

bool view_ok(const ages_view* v, uint32_t element)
{
    return v && (v->count == 0 || (v->data && v->stride >= element));
}

template <class T>
void write_element(const ages_view& v, uint32_t i, const T& value)
{
    memcpy(static_cast<char*>(v.data) + size_t(v.stride) * i, &value, sizeof(T));
}

bool input_ok(const ages_manylight_frame_input& in)
{
    for (int i = 0; i < 3; ++i)
        if (!finite_d(in.camera_position[i])) return false;
    for (int i = 0; i < 16; ++i)
        if (!finite_f(in.world_cr_to_clip[i])) return false;
    if (!finite3(in.camera_forward) || !finite3(in.camera_right) || !finite3(in.camera_up)) return false;
    if (!finite_f(in.near_plane) || !finite_f(in.far_plane) || !finite_f(in.tan_half_fov_x) ||
        !finite_f(in.tan_half_fov_y) || !finite_f(in.pre_exposure))
        return false;
    return in.near_plane >= 0.0f && in.view_width >= 1 && in.view_width <= 16384 && in.view_height >= 1 &&
           in.view_height <= 16384;
}

uint32_t div_up(uint32_t a, uint32_t b) { return (a + b - 1u) / b; }

} // namespace

ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view view,
                                  const ages_manylight_frame_input* input, ages_manylight_frame_output* out,
                                  ages_manylight_gpu_constants* out_constants, const ages_view* out_lights,
                                  const ages_view* out_prev_index, const ages_view* out_power_ratio)
{
    if (!ctx || !input || !out || !out_constants) return AGES_ERR_INVALID_ARG;
    if (!view_ok(out_lights, sizeof(ages_manylight_gpu_light)) || !view_ok(out_prev_index, sizeof(uint32_t)) ||
        !view_ok(out_power_ratio, sizeof(float)))
        return AGES_ERR_INVALID_ARG;
    if (input->size < sizeof(*input)) return AGES_ERR_INVALID_ARG;
    if (input->version != kFrameInputVersion) return AGES_ERR_VERSION;
    if (out->size < 2 * sizeof(uint32_t)) return AGES_ERR_INVALID_ARG;
    if (out->version < 1 || out->version > kFrameOutputVersion) return AGES_ERR_VERSION;
    const ages_manylight_frame_input& in = *input;
    if (!input_ok(in)) return AGES_ERR_INVALID_ARG;
    Scene* s = ctx->scene(scene);
    View* v = s ? ctx->view(scene.id, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;

    ages_manylight_gpu_constants c = {};
    memcpy(c.world_cr_to_clip, in.world_cr_to_clip, sizeof(c.world_cr_to_clip));
    if (!invert4(in.world_cr_to_clip, c.clip_to_world_cr)) return AGES_ERR_INVALID_ARG;

    const ages_manylight_quality& q = s->quality;
    const float mpu = ctx->host.space().meters_per_unit;
    const float pre_exposure = in.pre_exposure > 0.0f ? in.pre_exposure : 1.0f;
    Array<PrevLight>& prev = ctx->view_prev[HandlePool::index(view.id)];

    // The records of this frame: never more than the three views hold.
    uint64_t capacity = out_lights->count;
    if (out_prev_index->count < capacity) capacity = out_prev_index->count;
    if (out_power_ratio->count < capacity) capacity = out_power_ratio->count;
    if (capacity > AGES_MANYLIGHT_MAX_VIEW_LIGHTS) capacity = AGES_MANYLIGHT_MAX_VIEW_LIGHTS;
    ctx->scratch.clear();
    // Reserve up front so that nothing fails once outputs are being written.
    const uint32_t most = s->light_count < capacity ? s->light_count : uint32_t(capacity);
    if (!ctx->scratch.reserve(most) || !prev.reserve(most)) return AGES_ERR_OUT_OF_MEMORY;

    const bool camera_cut = (in.flags & AGES_MANYLIGHT_FRAME_CAMERA_CUT) != 0;
    const bool same_layout = v->frames_built > 0 && v->prev_width == in.view_width &&
                             v->prev_height == in.view_height && v->prev_downsample_mode == q.downsample_mode &&
                             v->prev_samples_per_pixel == q.samples_per_pixel;
    const bool history = same_layout && !camera_cut;
    // Pre-exposed history values are brought to this frame's pre-exposure.
    const float correction = history && v->prev_pre_exposure > 0.0f ? pre_exposure / v->prev_pre_exposure : 1.0f;

    uint32_t count = 0, dropped = 0, cursor = 0;
    for (uint32_t i = 0; i < ctx->lights.size(); ++i) {
        const Light& l = ctx->light_data[ctx->lights.index_at(i)];
        if (l.scene != scene.id) continue;
        const ages_manylight_light_desc& d = l.desc;
        if (!(d.flags & AGES_MANYLIGHT_LIGHT_ENABLED) || !(d.range > 0.0f) || !(light_power(d) > 0.0f)) continue;
        // Camera-relative in double: large worlds keep their precision.
        const ages_vec3 position_cr = {float(double(d.position.x) - in.camera_position[0]),  // AGES-AXIS-OK: per component
                                       float(double(d.position.y) - in.camera_position[1]),  // AGES-AXIS-OK: per component
                                       float(double(d.position.z) - in.camera_position[2])}; // AGES-AXIS-OK: per component
        if (!sphere_in_view(in, position_cr, d.range)) continue;
        if (count >= capacity) {
            ++dropped;
            continue;
        }

        const uint64_t id = ctx->lights.id_at(i);
        const float power = light_power(d) * pre_exposure;
        // Both lists are in ascending slot order, so one cursor walks them.
        uint32_t prev_index = AGES_MANYLIGHT_NO_INDEX;
        float ratio = 1.0f;
        if (history) {
            while (cursor < prev.size() && HandlePool::index(prev[cursor].id) < HandlePool::index(id)) ++cursor;
            if (cursor < prev.size() && prev[cursor].id == id) {
                prev_index = cursor;
                ratio = ages_manylight_epic_power_history_ratio(prev[cursor].power, power, correction);
            }
        }

        ages_manylight_gpu_light g;
        pack_light(d, position_cr, mpu, &g);
        write_element(*out_lights, count, g);
        write_element(*out_prev_index, count, prev_index);
        write_element(*out_power_ratio, count, ratio);
        const PrevLight record = {id, power};
        ctx->scratch.push(record); // reserved above
        ++count;
    }

    // Sizes.
    uint32_t down_x, down_y, spp_x, spp_y;
    ages_manylight_epic_downsample_factor(q.downsample_mode, &down_x, &down_y);
    ages_manylight_epic_sample_layout(q.samples_per_pixel, &spp_x, &spp_y);
    const uint32_t width = in.view_width, height = in.view_height;
    const uint32_t ds_width = div_up(width, down_x), ds_height = div_up(height, down_y);
    const uint32_t tiles_x = div_up(width, AGES_MANYLIGHT_HASH_TILE_SIZE);
    const uint32_t tiles_y = div_up(height, AGES_MANYLIGHT_HASH_TILE_SIZE);
    const uint32_t stride = 1u + q.max_lights_per_cell;
    uint32_t cell_pixels = q.grid_pixel_size;
    // Keep the cell buffer under 2^26 words whatever the settings ask for.
    while (uint64_t(div_up(width, cell_pixels)) * div_up(height, cell_pixels) * q.grid_slices * stride > (1u << 26))
        cell_pixels *= 2;
    const uint32_t grid_x = div_up(width, cell_pixels), grid_y = div_up(height, cell_pixels);

    // Exponential depth slices from the near plane (at least 0.1 m) to the far end.
    const float min_near = 0.1f / mpu;
    const float z_near = in.near_plane > min_near ? in.near_plane : min_near;
    float z_far = q.grid_max_distance_m > 0.0f ? q.grid_max_distance_m / mpu : in.far_plane;
    if (!(z_far > 2.0f * z_near)) z_far = 2.0f * z_near;
    const float z_scale = q.grid_slices > 1 ? float(q.grid_slices) / log2f(z_far / z_near) : 0.0f;
    const float z_bias = -log2f(z_near) * z_scale;

    // Constants.
    if (history) reproject_matrix(v->prev_cr_to_clip, in.camera_position, v->prev_camera, c.prev_world_cr_to_clip);
    else memcpy(c.prev_world_cr_to_clip, c.world_cr_to_clip, sizeof(c.prev_world_cr_to_clip));
    memcpy(c.camera_forward_near, &in.camera_forward, sizeof(ages_vec3));
    c.camera_forward_near[3] = in.near_plane;
    c.view_size[0] = float(width);
    c.view_size[1] = float(height);
    c.view_size[2] = 1.0f / float(width);
    c.view_size[3] = 1.0f / float(height);
    c.downsampled_size[0] = float(ds_width);
    c.downsampled_size[1] = float(ds_height);
    c.downsampled_size[2] = 1.0f / float(ds_width);
    c.downsampled_size[3] = 1.0f / float(ds_height);
    c.sample_layout[0] = down_x;
    c.sample_layout[1] = down_y;
    c.sample_layout[2] = spp_x;
    c.sample_layout[3] = spp_y;
    c.grid[0] = grid_x;
    c.grid[1] = grid_y;
    c.grid[2] = q.grid_slices;
    c.grid[3] = stride;
    c.grid_z[0] = float(cell_pixels);
    c.grid_z[1] = z_scale;
    c.grid_z[2] = z_bias;
    c.grid_z[3] = float(q.max_lights_per_cell);
    c.counts[0] = count;
    c.counts[1] = v->frames_built;
    c.counts[2] = (in.flags & (AGES_MANYLIGHT_CLIP_DEPTH_ZERO_TO_ONE | AGES_MANYLIGHT_CLIP_REVERSED_Z |
                               AGES_MANYLIGHT_CLIP_UV_Y_DOWN | AGES_MANYLIGHT_FRAME_CAMERA_CUT)) |
                  (history ? AGES_MANYLIGHT_FRAME_HISTORY_VALID : 0u) | (q.features << AGES_MANYLIGHT_FEATURE_SHIFT);
    c.sampling[0] = q.min_sample_weight;
    c.sampling[1] = q.hidden_pdf_weight;
    c.sampling[2] = q.hidden_pdf_weight_history_miss;
    c.sampling[3] = pre_exposure;
    c.shading[0] = q.max_shading_weight;
    c.shading[1] = q.max_shading_weight_hidden;
    c.shading[2] = history && v->prev_pre_exposure > 0.0f ? v->prev_pre_exposure : pre_exposure;
    c.temporal[0] = float(q.temporal_min_frames_history_miss);
    c.temporal[1] = float(q.temporal_max_frames);
    c.temporal[2] = q.neighborhood_clamp_scale;
    c.temporal[3] = q.history_distance_threshold;
    c.spatial[0] = q.spatial_depth_weight_scale;
    c.spatial[1] = q.spatial_kernel_radius;
    c.spatial[2] = float(q.spatial_num_samples);
    c.spatial[3] = float(q.spatial_max_disocclusion_frames);
    c.spatial2[0] = q.spatial_disocclusion_diffuse_scale;
    c.spatial2[1] = q.spatial_disocclusion_specular_scale;
    c.spatial2[2] = q.spatial_history_stddev_threshold;
    c.screen_trace[0] = float(q.screen_trace_max_iterations);
    c.screen_trace[1] = q.screen_trace_max_distance_m / mpu;
    // Without hardware rays nothing resumes an occluded ray: the source then uses
    // the larger of the two thicknesses.
    float thickness = q.screen_trace_depth_thickness;
    if (!(q.features & AGES_MANYLIGHT_FEATURE_HARDWARE_RAYS) && q.screen_trace_depth_thickness_no_fallback > thickness)
        thickness = q.screen_trace_depth_thickness_no_fallback;
    c.screen_trace[2] = thickness;
    c.screen_trace[3] = q.screen_trace_normal_bias_m / mpu;
    c.hash[0] = tiles_x;
    c.hash[1] = tiles_y;
    c.hash[2] = history ? div_up(v->prev_width, AGES_MANYLIGHT_HASH_TILE_SIZE) : tiles_x;
    c.hash[3] = history ? div_up(v->prev_height, AGES_MANYLIGHT_HASH_TILE_SIZE) : tiles_y;
    *out_constants = c;

    ages_manylight_frame_output o = {};
    o.dirty = (same_layout ? 0u : AGES_MANYLIGHT_DIRTY_RESOURCES) | (history ? 0u : AGES_MANYLIGHT_DIRTY_HISTORY);
    o.light_count = count;
    o.scene_light_count = s->light_count;
    o.lights_dropped = dropped;
    o.state_frame_index = v->frames_built;
    o.history_valid = history ? 1u : 0u;
    o.downsampled_width = ds_width;
    o.downsampled_height = ds_height;
    o.sample_width = ds_width * spp_x;
    o.sample_height = ds_height * spp_y;
    o.tiles_x = tiles_x;
    o.tiles_y = tiles_y;
    o.grid_x = grid_x;
    o.grid_y = grid_y;
    o.grid_z = q.grid_slices;
    o.cell_stride = stride;
    o.hash_tiles_x = tiles_x;
    o.hash_tiles_y = tiles_y;
    o.visible_hash_words = tiles_x * tiles_y * AGES_MANYLIGHT_VISIBLE_HASH_WORDS;
    o.hidden_hash_words = tiles_x * tiles_y * AGES_MANYLIGHT_HIDDEN_HASH_WORDS;
    write_block(out, &o, sizeof(o), kFrameOutputVersion); // header checked above

    // Advance the view.
    prev.clear();
    prev.append(ctx->scratch.data(), ctx->scratch.size()); // reserved above
    memcpy(v->prev_camera, in.camera_position, sizeof(v->prev_camera));
    memcpy(v->prev_cr_to_clip, in.world_cr_to_clip, sizeof(v->prev_cr_to_clip));
    v->prev_pre_exposure = pre_exposure;
    v->prev_width = width;
    v->prev_height = height;
    v->prev_downsample_mode = q.downsample_mode;
    v->prev_samples_per_pixel = q.samples_per_pixel;
    ++v->frames_built;
    return AGES_OK;
}

} // namespace manylight
} // namespace ages
