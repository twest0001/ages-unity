// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track B: quality presets, per-view culling and sorting, tile demand, GPU
// records and the lighting cache plan. Our own code, no ported source.
#include <math.h>

#include "volume_format.hpp"

namespace ages {
namespace volume {
namespace {

constexpr uint32_t kMaxInstancesPerView = 256;
constexpr uint64_t kHashSeed = 14695981039346656037ull;

uint64_t hash_bytes(uint64_t h, const void* data, size_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

uint32_t clamp_u(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }
float clamp_f(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Cofactor inverse; the same code serves column- and row-major storage.
bool inverse4(const float m[16], float out[16])
{
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (!isfinite(det) || det == 0.0f) return false;
    for (uint32_t i = 0; i < 16; ++i) out[i] = inv[i] / det;
    return is_finite(out, 16);
}

bool records_ok(const ages_view& v, size_t record)
{
    return v.count == 0 || (v.data && v.stride >= record);
}

void write_record(const ages_view& v, uint32_t i, const void* record, size_t size)
{
    memcpy(static_cast<uint8_t*>(v.data) + uint64_t(i) * v.stride, record, size);
}

// ---- instance placement ------------------------------------------------------
struct Placed {
    float axis[3][3];      // camera-relative world step of one mip 0 voxel along x, y, z
    float origin[3];       // camera-relative position of voxel (0,0,0)
    float inv[3][3];       // rows of world -> voxel
    float center[3];
    float radius;
    float voxel_size;      // largest voxel edge, host units
};

bool place(const ages_volume_instance_desc& d, const ages_volume_file_header& h, const double camera[3], float mpu,
           Placed* p)
{
    const ages_quat q = d.transform.rot;
    const float r[3][3] = {  // columns: the rotated x, y and z axes
        {1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z), 2 * (q.x * q.z - q.w * q.y)},
        {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)},
        {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y)}};
    const float scale[3] = {d.transform.scale.x, d.transform.scale.y, d.transform.scale.z};
    const float pos[3] = {d.transform.pos.x, d.transform.pos.y, d.transform.pos.z};
    float step[3], offset[3];
    for (uint32_t a = 0; a < 3; ++a) {
        step[a] = scale[a] * h.voxel_size_m / mpu;
        offset[a] = scale[a] * h.origin_m[a] / mpu;
    }
    p->voxel_size = 0.0f;
    for (uint32_t k = 0; k < 3; ++k)
        p->origin[k] = float(double(pos[k]) - camera[k]) + r[0][k] * offset[0] + r[1][k] * offset[1] +
                       r[2][k] * offset[2];
    p->radius = 0.0f;
    for (uint32_t a = 0; a < 3; ++a) {
        if (step[a] == 0.0f || !isfinite(step[a])) return false;
        for (uint32_t k = 0; k < 3; ++k) {
            p->axis[a][k] = r[a][k] * step[a];
            p->inv[a][k] = r[a][k] / step[a];
        }
        p->radius += 0.5f * fabsf(step[a]) * float(h.voxels[a]);
        if (fabsf(step[a]) > p->voxel_size) p->voxel_size = fabsf(step[a]);
    }
    for (uint32_t k = 0; k < 3; ++k)
        p->center[k] = p->origin[k] + 0.5f * (p->axis[0][k] * float(h.voxels[0]) + p->axis[1][k] * float(h.voxels[1]) +
                                              p->axis[2][k] * float(h.voxels[2]));
    return is_finite(p->center, 3) && isfinite(p->radius);
}

// Side planes and the w = 0 plane; the engine's depth test handles near and far.
bool sphere_visible(const float m[16], const float c[3], float radius)
{
    const float row0[4] = {m[0], m[4], m[8], m[12]};
    const float row1[4] = {m[1], m[5], m[9], m[13]};
    const float row3[4] = {m[3], m[7], m[11], m[15]};
    for (uint32_t i = 0; i < 5; ++i) {
        const float* row = i < 2 ? row0 : row1;
        const float sign = (i & 1u) ? -1.0f : 1.0f;
        float p[4];
        for (uint32_t k = 0; k < 4; ++k) p[k] = i < 4 ? row3[k] + sign * row[k] : row3[k];
        const float len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (len == 0.0f) continue;
        if (p[0] * c[0] + p[1] * c[1] + p[2] * c[2] + p[3] < -radius * len) return false;
    }
    return true;
}

struct Candidate {
    uint64_t id;
    int32_t priority;
    float distance;
};

// ---- lights ------------------------------------------------------------------
float light_score(const ages_volume_light& l, const double camera[3])
{
    const float luminance = 0.2126f * l.color[0] + 0.7152f * l.color[1] + 0.0722f * l.color[2];
    if (l.type == AGES_VOLUME_LIGHT_DIRECTIONAL) return 1e30f;
    double d2 = 0.0;
    for (uint32_t k = 0; k < 3; ++k) d2 += (l.position[k] - camera[k]) * (l.position[k] - camera[k]);
    return luminance * l.range * l.range / float(d2 > 1.0 ? d2 : 1.0);
}

uint32_t gather_lights(const ages_volume_frame_input& in, const ages_volume_quality& q, const ages_view& out,
                       uint64_t* out_hash)
{
    ages_volume_light chosen[AGES_VOLUME_MAX_LOCAL_LIGHTS] = {};
    float score[AGES_VOLUME_MAX_LOCAL_LIGHTS] = {};
    uint32_t count = 0, locals = 0;
    const uint32_t cap = out.count < AGES_VOLUME_MAX_LOCAL_LIGHTS ? uint32_t(out.count) : AGES_VOLUME_MAX_LOCAL_LIGHTS;
    const uint32_t max_local = (q.features & AGES_VOLUME_FEATURE_LOCAL_LIGHTS) ? q.max_local_lights : 0u;
    for (uint64_t i = 0; i < in.lights.count && i < 4096u; ++i) {
        ages_volume_light l;
        memcpy(&l, static_cast<const uint8_t*>(in.lights.data) + i * in.lights.stride, sizeof(l));
        if (l.type < AGES_VOLUME_LIGHT_DIRECTIONAL || l.type > AGES_VOLUME_LIGHT_SPOT) continue;
        if (!is_finite(l.position, 3) || !is_finite(l.direction, 3) || !is_finite(l.color, 3) ||
            !is_finite(&l.range, 1) || !is_finite(&l.source_radius, 1) || !is_finite(&l.cos_inner, 1) ||
            !is_finite(&l.cos_outer, 1))
            continue;
        const float s = light_score(l, in.camera_position);
        uint32_t at = count;
        while (at > 0 && score[at - 1] < s) --at;
        if (at >= cap) continue;
        if (count < cap) ++count;
        for (uint32_t k = count - 1; k > at; --k) {
            chosen[k] = chosen[k - 1];
            score[k] = score[k - 1];
        }
        chosen[at] = l;
        score[at] = s;
    }
    uint32_t written = 0;
    uint64_t hash = kHashSeed;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_volume_light& l = chosen[i];
        if (l.type != AGES_VOLUME_LIGHT_DIRECTIONAL && locals++ >= max_local) continue;
        ages_volume_gpu_light g = {};
        const float len = sqrtf(l.direction[0] * l.direction[0] + l.direction[1] * l.direction[1] +
                                l.direction[2] * l.direction[2]);
        const float k = len > 0.0f ? 1.0f / len : 0.0f;
        g.position_inv_range = {float(l.position[0] - in.camera_position[0]),
                                float(l.position[1] - in.camera_position[1]),
                                float(l.position[2] - in.camera_position[2]), l.range > 0.0f ? 1.0f / l.range : 0.0f};
        g.direction_type = {l.direction[0] * k, l.direction[1] * k, l.direction[2] * k, float(l.type)};
        g.color_source_radius = {l.color[0], l.color[1], l.color[2], l.source_radius};
        const float span = l.cos_inner - l.cos_outer;
        g.cone = {l.cos_outer, span > 1e-4f ? 1.0f / span : 1e4f, 0.0f, 0.0f};
        write_record(out, written++, &g, sizeof(g));
        // World-space values only, so a moving camera does not relight the cache.
        hash = hash_bytes(hash, &l, offsetof(ages_volume_light, _pad0));
    }
    *out_hash = hash;
    return written;
}

// ---- lighting cache ----------------------------------------------------------
// The atlas is a fixed grid of cells, so regions never move while they live.
uint32_t cache_cells_per_axis(const ages_volume_quality& q)
{
    uint32_t n = 1;
    while (n * n * n < q.max_instances_per_view && n < 8u) ++n;
    return n;
}

CacheRegion* cache_region(World& w, uint64_t instance, const uint32_t voxels[3])
{
    const uint32_t n = cache_cells_per_axis(w.quality);
    uint32_t cell = w.quality.lighting_cache_atlas_dim / n;
    if (cell > 128u) cell = 128u;  // the host relights with 16x16 groups of 8x8 threads
    if (cell < 4u || (w.cache_regions.size() != n * n * n && !w.cache_regions.resize(n * n * n))) return nullptr;
    uint32_t pick = kNone;
    for (uint32_t i = 0; i < w.cache_regions.size(); ++i) {
        const CacheRegion& r = w.cache_regions[i];
        if (r.instance == instance) {
            pick = i;
            break;
        }
        // Otherwise a free cell, else the one unused longest (not this frame's).
        if (r.instance == 0 && (pick == kNone || w.cache_regions[pick].instance != 0)) pick = i;
        if (r.instance != 0 && r.last_used != w.frame &&
            (pick == kNone || (w.cache_regions[pick].instance != 0 && r.last_used < w.cache_regions[pick].last_used)))
            pick = i;
    }
    if (pick == kNone) return nullptr;
    CacheRegion& r = w.cache_regions[pick];
    uint32_t size[3];
    for (uint32_t a = 0; a < 3; ++a)
        size[a] = clamp_u(voxels[a] / w.quality.lighting_cache_divisor, 1u, cell);
    if (r.instance != instance || r.size[0] != size[0] || r.size[1] != size[1] || r.size[2] != size[2]) {
        r = {};
        r.instance = instance;
        const uint32_t at[3] = {pick % n, (pick / n) % n, pick / (n * n)};
        for (uint32_t a = 0; a < 3; ++a) {
            r.origin[a] = at[a] * cell;
            r.size[a] = size[a];
        }
        r.next_slice = size[2];
    }
    r.last_used = w.frame;
    return &r;
}

}  // namespace

ages_result quality_preset(int32_t preset, ages_volume_quality* out)
{
    if (!out || preset < AGES_VOLUME_PRESET_DESKTOP || preset > AGES_VOLUME_PRESET_CINEMATIC)
        return AGES_ERR_INVALID_ARG;
    ages_volume_quality q = {};
    q.size = sizeof(q);
    q.version = AGES_VOLUME_QUALITY_VERSION;
    q.features = AGES_VOLUME_FEATURE_LIGHTING_CACHE | AGES_VOLUME_FEATURE_LOCAL_LIGHTS;
    const bool low = preset == AGES_VOLUME_PRESET_LOW_END, high = preset == AGES_VOLUME_PRESET_CINEMATIC;
    q.resolution_divisor = low ? 4u : (high ? 1u : 2u);
    q.max_march_steps = low ? 96u : (high ? 512u : 256u);
    q.max_shadow_steps = low ? 12u : (high ? 64u : 32u);
    q.step_voxels = low ? 2.0f : (high ? 0.5f : 1.0f);
    q.shadow_step_voxels = low ? 4.0f : (high ? 1.0f : 2.0f);
    q.lighting_cache_divisor = low ? 4u : (high ? 1u : 2u);
    q.lighting_cache_voxel_budget = low ? (1u << 16) : (high ? (1u << 21) : (1u << 18));
    q.lighting_cache_atlas_dim = low ? 64u : (high ? 256u : 128u);
    q.max_local_lights = low ? 2u : (high ? 32u : 8u);
    q.max_instances_per_view = low ? 8u : (high ? 64u : 27u);
    q.max_requests_per_frame = low ? 32u : (high ? 512u : 128u);
    q.max_pending_bytes = uint64_t(low ? 16u : (high ? 256u : 64u)) << 20;
    q.mip_bias = low ? 1.0f : 0.0f;
    q.min_transmittance = low ? 0.02f : (high ? 0.001f : 0.005f);
    *out = q;
    return AGES_OK;
}

void quality_clamp(ages_volume_quality& q)
{
    q.size = sizeof(q);
    q.version = AGES_VOLUME_QUALITY_VERSION;
    q.resolution_divisor = clamp_u(q.resolution_divisor, 1u, 4u);
    q.max_march_steps = clamp_u(q.max_march_steps, 1u, 2048u);
    q.max_shadow_steps = clamp_u(q.max_shadow_steps, 0u, 256u);
    q.step_voxels = clamp_f(q.step_voxels, 0.1f, 16.0f);
    q.shadow_step_voxels = clamp_f(q.shadow_step_voxels, 0.1f, 32.0f);
    q.lighting_cache_divisor = clamp_u(q.lighting_cache_divisor, 1u, 8u);
    q.lighting_cache_voxel_budget = clamp_u(q.lighting_cache_voxel_budget, 1024u, 1u << 24);
    q.lighting_cache_atlas_dim = clamp_u(q.lighting_cache_atlas_dim, 16u, 512u);
    q.max_local_lights = clamp_u(q.max_local_lights, 0u, AGES_VOLUME_MAX_LOCAL_LIGHTS);
    q.max_instances_per_view = clamp_u(q.max_instances_per_view, 1u, kMaxInstancesPerView);
    q.max_requests_per_frame = clamp_u(q.max_requests_per_frame, 1u, 4096u);
    if (q.max_pending_bytes < (1u << 20)) q.max_pending_bytes = 1u << 20;
    q.mip_bias = clamp_f(q.mip_bias, -4.0f, 4.0f);
    q.min_transmittance = clamp_f(q.min_transmittance, 0.0f, 0.5f);
}

ages_result view_build_frame(Context& c, World& w, View& view, const ages_volume_frame_input& in,
                             ages_volume_frame_output* out, ages_volume_gpu_view* out_view,
                             const ages_view& out_instances, const ages_view& out_lights,
                             const ages_view& out_cache_updates)
{
    const float* clip = in.camera_relative_to_clip;
    if (!is_finite(in.camera_position, 3) || !is_finite(clip, 16) || !is_finite(in.jitter_pixels, 2) ||
        !is_finite(&in.near_plane, 1) || in.viewport_width < 1 || in.viewport_width > 16384 ||
        in.viewport_height < 1 || in.viewport_height > 16384 ||
        (in.lights.count && (!in.lights.data || in.lights.stride < sizeof(ages_volume_light))) ||
        !records_ok(out_instances, sizeof(ages_volume_gpu_instance)) ||
        !records_ok(out_lights, sizeof(ages_volume_gpu_light)) ||
        !records_ok(out_cache_updates, sizeof(ages_volume_gpu_cache_update)))
        return AGES_ERR_INVALID_ARG;
    ages_volume_gpu_view gv = {};
    if (!inverse4(clip, gv.clip_to_cr.m)) return AGES_ERR_INVALID_ARG;
    memcpy(gv.cr_to_clip.m, clip, sizeof(gv.cr_to_clip.m));

    ages_volume_frame_output result = {};
    result.size = sizeof(result);
    result.version = AGES_VOLUME_FRAME_OUTPUT_VERSION;
    const ages_volume_quality& q = w.quality;
    result.march_width = (in.viewport_width + q.resolution_divisor - 1u) / q.resolution_divisor;
    result.march_height = (in.viewport_height + q.resolution_divisor - 1u) / q.resolution_divisor;

    const bool cut = view.frames_built == 0 || (in.flags & AGES_VOLUME_FRAME_CAMERA_CUT) != 0 ||
                     view.march_width != result.march_width || view.march_height != result.march_height;
    if (cut) {
        result.dirty |= AGES_VOLUME_DIRTY_HISTORY;
        memcpy(gv.prev_cr_to_clip.m, clip, sizeof(gv.prev_cr_to_clip.m));
    } else {
        // previous clip = M_prev * (this camera-relative position + camera motion)
        float* m = gv.prev_cr_to_clip.m;
        memcpy(m, view.prev_cr_to_clip, sizeof(view.prev_cr_to_clip));
        for (uint32_t r = 0; r < 4; ++r)
            for (uint32_t k = 0; k < 3; ++k)
                m[12 + r] += m[k * 4 + r] * float(in.camera_position[k] - view.prev_camera[k]);
    }
    if (w.cache_layout_dirty) {
        w.cache_regions.clear();
        w.cache_layout_dirty = 0;
        result.dirty |= AGES_VOLUME_DIRTY_CACHE_LAYOUT;
    }

    uint64_t light_hash = 0;
    result.light_count = gather_lights(in, q, out_lights, &light_hash);

    // Pass 1: cull, then keep the highest priority, nearest instances.
    const float mpu = c.host.space().meters_per_unit;
    Candidate chosen[kMaxInstancesPerView] = {};
    uint32_t count = 0;
    uint32_t cap = clamp_u(q.max_instances_per_view, 1u, kMaxInstancesPerView);
    if (out_instances.count < cap) cap = uint32_t(out_instances.count);
    for (uint32_t i = 0; i < w.instance_ids.size(); ++i) {
        const Instance& inst = w.instances[w.instance_ids.index_at(i)];
        if (!(inst.desc.flags & AGES_VOLUME_INSTANCE_VISIBLE) || inst.binding == kNone) continue;
        const Asset* a = asset_find(c, inst.desc.asset_id);
        if (!a) continue;
        const ages_volume_file_header h = read_header(a->metadata);
        Placed p = {};
        if (!place(inst.desc, h, in.camera_position, mpu, &p) || !sphere_visible(clip, p.center, p.radius)) {
            ++result.culled_count;
            continue;
        }
        const Candidate cand = {w.instance_ids.id_at(i), inst.desc.priority,
                                sqrtf(p.center[0] * p.center[0] + p.center[1] * p.center[1] +
                                      p.center[2] * p.center[2])};
        uint32_t at = count;
        while (at > 0 && (chosen[at - 1].priority < cand.priority ||
                          (chosen[at - 1].priority == cand.priority && chosen[at - 1].distance > cand.distance)))
            --at;
        if (count == cap) ++result.culled_count;
        if (at >= cap) continue;
        if (count < cap) ++count;
        for (uint32_t k = count - 1; k > at; --k) chosen[k] = chosen[k - 1];
        chosen[at] = cand;
    }
    // Front to back, for compositing.
    for (uint32_t i = 1; i < count; ++i) {
        const Candidate cand = chosen[i];
        uint32_t k = i;
        for (; k > 0 && chosen[k - 1].distance > cand.distance; --k) chosen[k] = chosen[k - 1];
        chosen[k] = cand;
    }

    // Pass 2: demand, page ranges, records and cache work.
    const float proj_y = sqrtf(clip[1] * clip[1] + clip[5] * clip[5] + clip[9] * clip[9]);
    const bool ortho = (in.clip_flags & AGES_VOLUME_CLIP_ORTHOGRAPHIC) != 0;
    uint32_t budget = q.lighting_cache_voxel_budget;
    for (uint32_t i = 0; i < count; ++i) {
        Instance& inst = w.instances[HandlePool::index(chosen[i].id)];
        const ages_volume_instance_desc& d = inst.desc;
        const Asset* a = asset_find(c, d.asset_id);
        const ages_volume_file_header h = read_header(a->metadata);
        Placed p = {};
        if (!place(d, h, in.camera_position, mpu, &p)) continue;

        const uint32_t frames = a->info.frame_count;
        const bool loop = (d.flags & AGES_VOLUME_INSTANCE_FRAME_LOOP) != 0;
        const float t = loop ? fmodf(d.frame, float(frames)) : clamp_f(d.frame, 0.0f, float(frames - 1u));
        const uint32_t f0 = clamp_u(uint32_t(t), 0u, frames - 1u);
        uint32_t f1 = loop ? (f0 + 1u) % frames : clamp_u(f0 + 1u, 0u, frames - 1u);
        float lerp = f1 == f0 ? 0.0f : clamp_f(t - float(f0), 0.0f, 1.0f);

        // The coarsest mip whose voxels still cover less than a march pixel.
        const float distance = chosen[i].distance;
        const float near_edge = distance - p.radius > in.near_plane ? distance - p.radius : in.near_plane;
        const float pixel = proj_y > 0.0f ? 2.0f * (ortho ? 1.0f : near_edge) / (proj_y * float(result.march_height))
                                          : 0.0f;
        const float limit = pixel * exp2f(q.mip_bias);
        uint32_t mip = 0;
        while (mip + 1u < a->info.mip_count && p.voxel_size * float(2u << mip) <= limit) ++mip;

        const float priority = float(d.priority) * 16.0f + p.radius / (distance > p.radius ? distance : p.radius + 1e-6f);
        demand_add(w, Demand{inst.binding, f0, mip, priority});
        if (f1 != f0) demand_add(w, Demand{inst.binding, f1, mip, priority * 0.5f});
        // Look ahead: the next two keyframes are requested before they are needed, so a fast animation does not wait
        // a frame for tiles at every keyframe step.
        for (uint32_t ahead = 1; ahead <= 2; ++ahead) {
            const uint32_t next = loop ? (f1 + ahead) % frames : clamp_u(f1 + ahead, 0u, frames - 1u);
            if (next != f0 && next != f1) demand_add(w, Demand{inst.binding, next, mip, priority * (0.25f / float(ahead))});
        }
        if (!binding_roots_resident(c, w, inst.binding, f0)) {
            ++result.waiting_count;
            continue;
        }
        if (f1 != f0 && !binding_roots_resident(c, w, inst.binding, f1)) {
            f1 = f0;
            lerp = 0.0f;
        }
        uint32_t base_a[AGES_VOLUME_MAX_MIPS], base_b[AGES_VOLUME_MAX_MIPS];
        if (binding_page_bases(c, w, inst.binding, f0, base_a) != AGES_OK ||
            binding_page_bases(c, w, inst.binding, f1, base_b) != AGES_OK) {
            ++result.waiting_count;
            continue;
        }

        ages_volume_gpu_instance g = {};
        for (uint32_t k = 0; k < 3; ++k) {
            g.world_to_voxel[k] = {p.inv[k][0], p.inv[k][1], p.inv[k][2],
                                   -(p.inv[k][0] * p.origin[0] + p.inv[k][1] * p.origin[1] +
                                     p.inv[k][2] * p.origin[2])};
            g.voxel_to_world[k] = {p.axis[0][k], p.axis[1][k], p.axis[2][k], p.origin[k]};
        }
        g.voxels = {h.voxels[0], h.voxels[1], h.voxels[2], a->info.mip_count};
        memcpy(g.page_base_a, base_a, sizeof(base_a));
        memcpy(g.page_base_b, base_b, sizeof(base_b));
        memcpy(&g.fallback_a, h.fallback_a, sizeof(g.fallback_a));
        memcpy(&g.fallback_b, h.fallback_b, sizeof(g.fallback_b));
        for (uint32_t s = 0; s < AGES_VOLUME_SEMANTIC_COUNT; ++s) g.mapping.x |= (a->info.semantic[s] & 15u) << (4u * s);
        g.mapping.y = HandlePool::index(w.bindings[inst.binding]->pool);
        g.mapping.z = d.flags;
        g.density = {d.density_scale * mpu, d.phase_g, lerp, d.step_scale};
        g.albedo_temp_scale = {d.albedo[0], d.albedo[1], d.albedo[2], d.temperature_scale};
        g.emission_temp_bias = {d.emission_color[0], d.emission_color[1], d.emission_color[2], d.temperature_bias};
        g.emission = {d.emission_scale, a->info.max_density, float(mip), 0.0f};

        if ((q.features & AGES_VOLUME_FEATURE_LIGHTING_CACHE) && result.light_count) {
            CacheRegion* r = cache_region(w, chosen[i].id, h.voxels);
            if (r) {
                uint64_t key = hash_bytes(light_hash, &d.transform, sizeof(d.transform));
                const float material[5] = {d.density_scale, d.phase_g, d.albedo[0], d.albedo[1], d.albedo[2]};
                key = hash_bytes(key, material, sizeof(material));
                const uint32_t content[3] = {f0, f1, uint32_t(lerp * 8.0f)};
                key = hash_bytes(key, content, sizeof(content));
                key = hash_bytes(key, &w.bytes_requested_total, sizeof(w.bytes_requested_total));
                // A pass runs to its end before a newer key starts the next one.
                if (r->next_slice >= r->size[2] && (!r->valid || r->key != key)) {
                    r->key = key;
                    r->next_slice = 0;
                }
                if (r->next_slice < r->size[2] && budget > 0 && result.cache_update_count < out_cache_updates.count) {
                    const uint32_t area = r->size[0] * r->size[1];
                    uint32_t slices = budget / area;
                    if (slices == 0) slices = 1;
                    if (slices > r->size[2] - r->next_slice) slices = r->size[2] - r->next_slice;
                    const ages_volume_gpu_cache_update u = {result.instance_count, r->next_slice,
                                                            r->next_slice + slices, 0};
                    write_record(out_cache_updates, result.cache_update_count++, &u, sizeof(u));
                    r->next_slice += slices;
                    budget = slices * area < budget ? budget - slices * area : 0u;
                    if (r->next_slice >= r->size[2]) r->valid = 1;
                }
                g.cache_origin = {float(r->origin[0]), float(r->origin[1]), float(r->origin[2]), r->valid ? 1.0f : 0.0f};
                g.cache_size = {float(r->size[0]), float(r->size[1]), float(r->size[2]), 0.0f};
            }
        }
        write_record(out_instances, result.instance_count++, &g, sizeof(g));
    }

    const float vw = float(in.viewport_width), vh = float(in.viewport_height);
    const float mw = float(result.march_width), mh = float(result.march_height);
    gv.viewport = {vw, vh, 1.0f / vw, 1.0f / vh};
    gv.march = {mw, mh, 1.0f / mw, 1.0f / mh};
    gv.jitter = {in.jitter_pixels[0], in.jitter_pixels[1], cut ? in.jitter_pixels[0] : view.prev_jitter[0],
                 cut ? in.jitter_pixels[1] : view.prev_jitter[1]};
    const float exposure = in.pre_exposure > 0.0f && isfinite(in.pre_exposure) ? in.pre_exposure : 1.0f;
    gv.exposure = {exposure, 1.0f / exposure, in.near_plane, mpu};
    gv.steps = {float(q.max_march_steps), float(q.max_shadow_steps), q.step_voxels, q.shadow_step_voxels};
    gv.cache = {float(q.lighting_cache_atlas_dim), float(q.lighting_cache_divisor), q.min_transmittance, 0.0f};
    gv.counts = {result.instance_count, result.light_count, in.frame_index, in.clip_flags};

    ++view.frames_built;
    view.march_width = result.march_width;
    view.march_height = result.march_height;
    memcpy(view.prev_cr_to_clip, clip, sizeof(view.prev_cr_to_clip));
    memcpy(view.prev_camera, in.camera_position, sizeof(view.prev_camera));
    memcpy(view.prev_jitter, in.jitter_pixels, sizeof(view.prev_jitter));

    memcpy(out_view, &gv, sizeof(gv));
    const uint32_t size = out->size < sizeof(result) ? out->size : uint32_t(sizeof(result));
    result.size = size;
    memcpy(out, &result, size);
    return AGES_OK;
}

void frame_forget_instance(World& w, uint64_t instance)
{
    for (uint32_t i = 0; i < w.cache_regions.size(); ++i)
        if (w.cache_regions[i].instance == instance) w.cache_regions[i] = CacheRegion{};
}

}  // namespace volume
}  // namespace ages
