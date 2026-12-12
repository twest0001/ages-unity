// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: SKYP (skies), SKYV (views), SKYF (fog volumes). Every field is
// written on its own (the parameter blocks are all explicit 32-bit fields with
// no padding, so they go as little-endian words). The blob is untrusted: a
// loaded block must pass the same validation as the setter and come out of it
// unchanged.
#include "sky_internal.hpp"

namespace ages {
namespace sky {
namespace {

constexpr uint32_t kChunkSkies = AGES_FOURCC('S', 'K', 'Y', 'P');
constexpr uint32_t kChunkViews = AGES_FOURCC('S', 'K', 'Y', 'V');
constexpr uint32_t kChunkVolumes = AGES_FOURCC('S', 'K', 'Y', 'F');
constexpr uint32_t kChunkVersion = 1;

// A struct of explicit 4-byte fields as little-endian words.
template <class T>
void put_words(BlobWriter& w, const T& value)
{
    static_assert(sizeof(T) % 4 == 0 && __is_trivially_copyable(T), "32-bit fields only");
    w.write(&value, sizeof(T));
}

template <class T>
ages_result get_words(BlobReader& r, T* value)
{
    static_assert(sizeof(T) % 4 == 0 && __is_trivially_copyable(T), "32-bit fields only");
    return r.read(value, sizeof(T));
}

#define GET(x)                                        \
    do {                                              \
        if (r.get(&(x)) != AGES_OK) return corrupt(); \
    } while (0)
#define GET_WORDS(x)                                      \
    do {                                                  \
        if (get_words(r, &(x)) != AGES_OK) return corrupt(); \
    } while (0)

ages_result corrupt() { return AGES_ERR_CORRUPT_DATA; }

void save_sky(BlobWriter& w, const Sky& s)
{
    w.put(s.desc.size);
    w.put(s.desc.version);
    w.put(s.desc.quality_preset);
    w.put(s.desc.view_capacity);
    w.put(s.desc.fog_volume_capacity);
    w.put(s.desc.user);
    put_words(w, s.quality);
    put_words(w, s.atmosphere);
    put_words(w, s.height_fog);
    put_words(w, s.clouds);
    put_words(w, s.lights[0]);
    put_words(w, s.lights[1]);
    w.put(s.light_count);
    w.put(s.has_frame);
    w.put(s.last_frame_index);
    w.put(s.time);
    for (int i = 0; i < 3; ++i) w.put(s.wind_offset[i]);
}

// The loaded block must be a fixed point of its validator.
template <class T, class Accept>
bool accepted_unchanged(const ages_space& space, const T& block, Accept accept)
{
    T out = block;
    return accept(space, &block, &out) == AGES_OK && memcmp(&out, &block, sizeof(T)) == 0;
}

bool near_unit(double len_sq) { return len_sq > 0.999 && len_sq < 1.001; }

bool light_ok(const ages_space& space, const ages_sky_light& l)
{
    ages_sky_light out;
    if (accept_light(space, &l, &out) != AGES_OK) return false;
    const ages_vec3 d = l.direction_to_light;
    if (!near_unit(double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z)) return false; // AGES-AXIS-OK: length
    out.direction_to_light = d; // renormalising may move the last bit
    return memcmp(&out, &l, sizeof(l)) == 0;
}

bool volume_ok(const ages_space& space, const ages_sky_fog_volume_desc& d)
{
    ages_sky_fog_volume_desc out;
    if (accept_fog_volume(space, &d, &out) != AGES_OK) return false;
    const ages_quat q = d.transform.rot;
    if (!near_unit(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w)) // AGES-AXIS-OK: length
        return false;
    out.transform.rot = q;
    return memcmp(&out, &d, sizeof(d)) == 0;
}

ages_result load_sky(const ages_space& space, BlobReader& r, Sky* s)
{
    GET(s->desc.size);
    GET(s->desc.version);
    GET(s->desc.quality_preset);
    GET(s->desc.view_capacity);
    GET(s->desc.fog_volume_capacity);
    GET(s->desc.user);
    GET_WORDS(s->quality);
    GET_WORDS(s->atmosphere);
    GET_WORDS(s->height_fog);
    GET_WORDS(s->clouds);
    GET_WORDS(s->lights[0]);
    GET_WORDS(s->lights[1]);
    GET(s->light_count);
    GET(s->has_frame);
    GET(s->last_frame_index);
    GET(s->time);
    for (int i = 0; i < 3; ++i) GET(s->wind_offset[i]);

    if (s->desc.size != sizeof(ages_sky_desc) || s->desc.version != AGES_SKY_DESC_VERSION ||
        s->desc.quality_preset < AGES_SKY_PRESET_DESKTOP || s->desc.quality_preset > AGES_SKY_PRESET_CINEMATIC)
        return corrupt();
    if (!accepted_unchanged(space, s->quality, accept_quality) ||
        !accepted_unchanged(space, s->atmosphere, accept_atmosphere) ||
        !accepted_unchanged(space, s->height_fog, accept_height_fog) ||
        !accepted_unchanged(space, s->clouds, accept_clouds))
        return corrupt();
    if (s->light_count > AGES_SKY_MAX_LIGHTS || s->has_frame > 1) return corrupt();
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
        if (i < s->light_count) {
            if (!light_ok(space, s->lights[i])) return corrupt();
        } else {
            const ages_sky_light zero = {};
            if (memcmp(&s->lights[i], &zero, sizeof(zero)) != 0) return corrupt();
        }
    }
    if (!(s->time >= 0.0 && s->time < 1e12)) return corrupt();
    for (int i = 0; i < 3; ++i)
        if (!(s->wind_offset[i] > -1e12 && s->wind_offset[i] < 1e12)) return corrupt();
    rebuild_setup(space, s);
    return AGES_OK;
}

// lut_key and distant_key are not saved: after a load the LUTs are rebuilt
// once (a newer library may compute them differently). Histories survive.
void save_view(BlobWriter& w, const View& v)
{
    w.put(v.sky);
    w.put(v.desc.size);
    w.put(v.desc.version);
    w.put(v.desc.kind);
    w.put(v.desc.flags);
    w.put(v.desc.user);
    w.put(v.frames_built);
    w.put(v.fog_history_valid);
    for (int i = 0; i < 16; ++i) w.put(v.prev_cr_to_clip[i]);
    for (int i = 0; i < 3; ++i) w.put(v.prev_camera[i]);
    for (int i = 0; i < 2; ++i) w.put(v.prev_jitter[i]);
    for (int i = 0; i < 2; ++i) w.put(v.prev_fog_uv_max[i]);
    w.put(v.fog_pre_exposure);
    put_words(w, v.vrt);
    w.put(v.ambient_key);
    w.put(v.cloud_seed_key);
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i)
        for (int c = 0; c < 3; ++c) w.put(v.ambient_light_dir[i][c]);
    put_words(w, v.sizes);
}

bool downsample_ok(uint32_t d) { return d == 0 || d == 1 || d == 2 || d == 4; }

ages_result load_view(BlobReader& r, View* v)
{
    GET(v->sky);
    GET(v->desc.size);
    GET(v->desc.version);
    GET(v->desc.kind);
    GET(v->desc.flags);
    GET(v->desc.user);
    GET(v->frames_built);
    GET(v->fog_history_valid);
    for (int i = 0; i < 16; ++i) GET(v->prev_cr_to_clip[i]);
    for (int i = 0; i < 3; ++i) GET(v->prev_camera[i]);
    for (int i = 0; i < 2; ++i) GET(v->prev_jitter[i]);
    for (int i = 0; i < 2; ++i) GET(v->prev_fog_uv_max[i]);
    GET(v->fog_pre_exposure);
    GET_WORDS(v->vrt);
    GET(v->ambient_key);
    GET(v->cloud_seed_key);
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i)
        for (int c = 0; c < 3; ++c) GET(v->ambient_light_dir[i][c]);
    GET_WORDS(v->sizes);

    if (v->desc.size != sizeof(ages_sky_view_desc) || v->desc.version != AGES_SKY_VIEW_DESC_VERSION ||
        v->desc.kind < AGES_SKY_VIEW_MAIN || v->desc.kind > AGES_SKY_VIEW_SKY_CAPTURE || v->desc.flags != 0 ||
        v->fog_history_valid > 1)
        return corrupt();
    if (!finite_all(v->prev_cr_to_clip, 16) || !finite_all(v->prev_jitter, 2) || !finite_all(v->prev_fog_uv_max, 2) ||
        !finite_all(&v->ambient_light_dir[0][0], 3 * AGES_SKY_MAX_LIGHTS))
        return corrupt();
    for (int i = 0; i < 3; ++i)
        if (!(v->prev_camera[i] > -1e15 && v->prev_camera[i] < 1e15)) return corrupt();
    if (!(v->fog_pre_exposure > 0.0f) || !finite(v->fog_pre_exposure)) return corrupt();
    const ages_sky_epic_vrt_state& t = v->vrt;
    if (t.current_rt > 1 || t.history_valid > 1 || t.mode > AGES_SKY_CLOUD_RT_FULL_TRACE ||
        !downsample_ok(t.trace_downsample) || !downsample_ok(t.reconstruct_downsample) || t.frame_id >= 16 ||
        t.noise_frame_index >= 64 || t.current_pixel_offset[0] >= 4 || t.current_pixel_offset[1] >= 4 ||
        t.full_width > 16384 || t.full_height > 16384 || t._pad0 != 0)
        return corrupt();
    return AGES_OK;
}

void save_volume(BlobWriter& w, const Volume& v)
{
    w.put(v.sky);
    put_words(w, v.desc);
}

ages_result load_volume(const ages_space& space, BlobReader& r, Volume* v)
{
    GET(v->sky);
    GET_WORDS(v->desc);
    return volume_ok(space, v->desc) ? AGES_OK : corrupt();
}

// A pool followed by one record per live id.
template <class T, class Save>
void save_chunk(BlobWriter& w, uint32_t tag, const HandlePool& pool, const Array<T>& data, Save save)
{
    w.begin_chunk(tag, kChunkVersion, AGES_CHUNK_REQUIRED);
    pool.save(w);
    for (uint32_t i = 0; i < pool.size(); ++i) save(w, data[pool.index_at(i)]);
    w.end_chunk();
}

template <class T, class Load>
ages_result load_chunk(BlobReader& r, HandlePool& pool, Array<T>& data, uint32_t max_slots, Load load)
{
    ages_result res = pool.load(r);
    if (res != AGES_OK) return res;
    if (pool.slot_count() > max_slots) return corrupt();
    if (!data.resize(pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < pool.size(); ++i) {
        res = load(r, &data[pool.index_at(i)]);
        if (res != AGES_OK) return res;
    }
    return r.remaining() == 0 ? AGES_OK : corrupt();
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    const ages_space& space = ctx->host.space();
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        ages_result res = AGES_OK;
        const uint32_t bit = chunk.tag == kChunkSkies ? 1u : chunk.tag == kChunkViews ? 2u : chunk.tag == kChunkVolumes ? 4u : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return corrupt();
            continue;
        }
        if (chunk.version != kChunkVersion || (seen & bit) || (bit != 1u && !(seen & 1u))) return corrupt();
        seen |= bit;
        if (bit == 1u) {
            res = load_chunk(r, ctx->skies, ctx->sky_data, AGES_SKY_MAX_SKIES,
                             [&](BlobReader& b, Sky* s) { return load_sky(space, b, s); });
        } else if (bit == 2u) {
            res = load_chunk(r, ctx->views, ctx->view_data, AGES_SKY_MAX_SKIES * AGES_SKY_MAX_VIEWS,
                             [&](BlobReader& b, View* v) { return load_view(b, v); });
        } else {
            res = load_chunk(r, ctx->volumes, ctx->volume_data, AGES_SKY_MAX_SKIES * AGES_SKY_MAX_FOG_VOLUMES,
                             [&](BlobReader& b, Volume* v) { return load_volume(space, b, v); });
        }
        if (res != AGES_OK) return res;
    }
    if (seen != 7u) return corrupt();

    // Owners and per-sky limits.
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        const uint64_t owner = ctx->view_data[ctx->views.index_at(i)].sky;
        if (!ctx->skies.valid(owner)) return corrupt();
        if (++ctx->sky_data[HandlePool::index(owner)].view_count > AGES_SKY_MAX_VIEWS) return corrupt();
    }
    for (uint32_t i = 0; i < ctx->volumes.size(); ++i) {
        const uint64_t owner = ctx->volume_data[ctx->volumes.index_at(i)].sky;
        if (!ctx->skies.valid(owner)) return corrupt();
        if (++ctx->sky_data[HandlePool::index(owner)].volume_count > AGES_SKY_MAX_FOG_VOLUMES) return corrupt();
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "sky", AGES_SKY_STATE_SCHEMA);
    save_chunk(w, kChunkSkies, ctx->skies, ctx->sky_data, save_sky);
    save_chunk(w, kChunkViews, ctx->views, ctx->view_data, save_view);
    save_chunk(w, kChunkVolumes, ctx->volumes, ctx->volume_data, save_volume);
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->skies.size() || ctx->views.size() || ctx->volumes.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "sky");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_SKY_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state(); // leave the context valid and empty
    return res;
}

}  // namespace sky
}  // namespace ages
