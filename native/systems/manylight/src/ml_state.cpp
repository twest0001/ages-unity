// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: MLSC (scenes), MLLT (lights), MLVW (views with their previous-frame
// light table). Each chunk is a handle pool followed by one record per live id,
// written field by field. The blob is untrusted: every record is validated.
#include "ml_internal.hpp"

namespace ages {
namespace manylight {
namespace {

constexpr uint32_t kChunkScenes = AGES_FOURCC('M', 'L', 'S', 'C');
constexpr uint32_t kChunkLights = AGES_FOURCC('M', 'L', 'L', 'T');
constexpr uint32_t kChunkViews = AGES_FOURCC('M', 'L', 'V', 'W');
constexpr uint32_t kChunkVersion = 1;

ages_result corrupt() { return AGES_ERR_CORRUPT_DATA; }

#define GET(x)                                        \
    do {                                              \
        if (r.get(&(x)) != AGES_OK) return corrupt(); \
    } while (0)

// desc and quality are explicit 4-byte fields without padding.
template <class T>
void put_words(BlobWriter& w, const T& value)
{
    static_assert(sizeof(T) % 4 == 0 && __is_trivially_copyable(T), "32-bit fields only");
    w.write(&value, sizeof(T));
}

void save_scene(BlobWriter& w, const Scene& s)
{
    put_words(w, s.desc);
    put_words(w, s.quality);
}

ages_result load_scene(BlobReader& r, Scene* s)
{
    if (r.read(&s->desc, sizeof(s->desc)) != AGES_OK) return corrupt();
    if (r.read(&s->quality, sizeof(s->quality)) != AGES_OK) return corrupt();
    if (s->desc.size != sizeof(s->desc) || s->desc.version != kSceneDescVersion || s->desc.max_lights == 0 ||
        s->desc.max_lights > AGES_MANYLIGHT_MAX_LIGHTS || s->desc._pad0 != 0)
        return corrupt();
    ages_manylight_quality checked;
    if (accept_quality(&s->quality, &checked) != AGES_OK || memcmp(&checked, &s->quality, sizeof(checked)) != 0)
        return corrupt();
    s->light_count = 0; // recounted from the lights and views
    s->view_count = 0;
    return AGES_OK;
}

void save_light(BlobWriter& w, const Light& l)
{
    w.put(l.scene);
    put_words(w, l.desc);
}

ages_result load_light(BlobReader& r, Light* l)
{
    GET(l->scene);
    if (r.read(&l->desc, sizeof(l->desc)) != AGES_OK) return corrupt();
    ages_manylight_light_desc checked;
    // The stored form is kept as saved; renormalising could move a last bit.
    if (accept_light(&l->desc, &checked) != AGES_OK || l->desc.size != sizeof(l->desc)) return corrupt();
    return AGES_OK;
}

void save_view(BlobWriter& w, const View& v, const Array<PrevLight>& prev)
{
    w.put(v.scene);
    for (int i = 0; i < 3; ++i) w.put(v.prev_camera[i]);
    for (int i = 0; i < 16; ++i) w.put(v.prev_cr_to_clip[i]);
    w.put(v.prev_pre_exposure);
    w.put(v.frames_built);
    w.put(v.prev_width);
    w.put(v.prev_height);
    w.put(v.prev_downsample_mode);
    w.put(v.prev_samples_per_pixel);
    w.put(prev.size());
    for (uint32_t i = 0; i < prev.size(); ++i) {
        w.put(prev[i].id);
        w.put(prev[i].power);
    }
}

ages_result load_view(BlobReader& r, View* v, Array<PrevLight>* prev)
{
    GET(v->scene);
    for (int i = 0; i < 3; ++i) GET(v->prev_camera[i]);
    for (int i = 0; i < 16; ++i) GET(v->prev_cr_to_clip[i]);
    GET(v->prev_pre_exposure);
    GET(v->frames_built);
    GET(v->prev_width);
    GET(v->prev_height);
    GET(v->prev_downsample_mode);
    GET(v->prev_samples_per_pixel);
    uint32_t count = 0;
    GET(count);
    for (int i = 0; i < 3; ++i)
        if (!finite_d(v->prev_camera[i])) return corrupt();
    for (int i = 0; i < 16; ++i)
        if (!finite_f(v->prev_cr_to_clip[i])) return corrupt();
    if (!finite_f(v->prev_pre_exposure) || v->prev_pre_exposure < 0.0f || v->prev_width > 16384 ||
        v->prev_height > 16384 || v->prev_downsample_mode > 2 || v->prev_samples_per_pixel > 4)
        return corrupt();
    if (count > AGES_MANYLIGHT_MAX_VIEW_LIGHTS || uint64_t(count) * 12u > r.remaining()) return corrupt();
    if (!prev->resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    uint64_t last_slot = 0; // slot + 1 of the previous record
    for (uint32_t i = 0; i < count; ++i) {
        PrevLight& p = (*prev)[i];
        GET(p.id);
        GET(p.power);
        const uint64_t slot = p.id & 0xFFFFFFFFu;
        if (slot <= last_slot || !finite_f(p.power) || p.power < 0.0f) return corrupt();
        last_slot = slot;
    }
    return AGES_OK;
}

template <class Save>
void save_chunk(BlobWriter& w, uint32_t tag, const HandlePool& pool, Save save)
{
    w.begin_chunk(tag, kChunkVersion, AGES_CHUNK_REQUIRED);
    pool.save(w);
    for (uint32_t i = 0; i < pool.size(); ++i) save(w, pool.index_at(i));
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
        res = load(r, pool.index_at(i));
        if (res != AGES_OK) return res;
    }
    // end_chunk pads the payload to 8 bytes.
    return r.remaining() < 8 ? AGES_OK : corrupt();
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kChunkScenes ? 1u
                             : chunk.tag == kChunkLights ? 2u
                             : chunk.tag == kChunkViews ? 4u
                                                        : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return corrupt();
            continue;
        }
        if (chunk.version != kChunkVersion || (seen & bit) || (bit != 1u && !(seen & 1u))) return corrupt();
        seen |= bit;
        ages_result res;
        if (bit == 1u) {
            res = load_chunk(r, ctx->scenes, ctx->scene_data, AGES_MANYLIGHT_MAX_SCENES,
                             [&](BlobReader& b, uint32_t i) { return load_scene(b, &ctx->scene_data[i]); });
        } else if (bit == 2u) {
            res = load_chunk(r, ctx->lights, ctx->light_data, kLightSlots,
                             [&](BlobReader& b, uint32_t i) { return load_light(b, &ctx->light_data[i]); });
        } else {
            res = load_chunk(r, ctx->views, ctx->view_data, kViewSlots, [&](BlobReader& b, uint32_t i) {
                return load_view(b, &ctx->view_data[i], &ctx->view_prev[i]);
            });
        }
        if (res != AGES_OK) return res;
    }
    if (seen != 7u) return corrupt();

    // Owners and per-scene limits.
    for (uint32_t i = 0; i < ctx->lights.size(); ++i) {
        const uint64_t owner = ctx->light_data[ctx->lights.index_at(i)].scene;
        if (!ctx->scenes.valid(owner)) return corrupt();
        Scene& s = ctx->scene_data[HandlePool::index(owner)];
        if (++s.light_count > s.desc.max_lights) return corrupt();
    }
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        const uint64_t owner = ctx->view_data[ctx->views.index_at(i)].scene;
        if (!ctx->scenes.valid(owner)) return corrupt();
        if (++ctx->scene_data[HandlePool::index(owner)].view_count > AGES_MANYLIGHT_MAX_VIEWS) return corrupt();
    }
    return AGES_OK;
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "manylight", AGES_MANYLIGHT_STATE_SCHEMA);
    save_chunk(w, kChunkScenes, ctx->scenes, [&](BlobWriter& b, uint32_t i) { save_scene(b, ctx->scene_data[i]); });
    save_chunk(w, kChunkLights, ctx->lights, [&](BlobWriter& b, uint32_t i) { save_light(b, ctx->light_data[i]); });
    save_chunk(w, kChunkViews, ctx->views,
               [&](BlobWriter& b, uint32_t i) { save_view(b, ctx->view_data[i], ctx->view_prev[i]); });
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->scenes.size() || ctx->views.size() || ctx->lights.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "manylight");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_MANYLIGHT_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state(); // leave the context valid and empty
    return res;
}

} // namespace manylight
} // namespace ages
