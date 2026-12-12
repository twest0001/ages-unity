// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: GIMS (meshes), GISC (scenes), GIIN (instances), GIVW (views).
// Atlas and probes are not saved: the host's textures are rebuilt after a swap
// (the next frame reports AGES_GI_RESET_*). The blob is untrusted: every value
// is validated and the use counts are recomputed, never read.
#include "gi_internal.hpp"

namespace ages {
namespace gi {
namespace {

constexpr uint32_t kMeshes = AGES_FOURCC('G', 'I', 'M', 'S');
constexpr uint32_t kScenes = AGES_FOURCC('G', 'I', 'S', 'C');
constexpr uint32_t kInstances = AGES_FOURCC('G', 'I', 'I', 'N');
constexpr uint32_t kViews = AGES_FOURCC('G', 'I', 'V', 'W');
constexpr uint32_t kVersion = 1;
const ages_result kCorrupt = AGES_ERR_CORRUPT_DATA;

template <class T>
bool size_for(const HandlePool& pool, Array<T>& data)
{
    return data.resize(pool.slot_count());  // new elements are zero
}

ages_result load_meshes(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->meshes.load(r);
    if (res != AGES_OK) return res;
    if (!size_for(ctx->meshes, ctx->mesh_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->meshes.size(); ++i) {
        Mesh& m = ctx->mesh_data[ctx->meshes.index_at(i)];
        if (r.get(&m.card_count) != AGES_OK || m.card_count > AGES_GI_MAX_CARDS_PER_MESH) return kCorrupt;
        for (uint32_t c = 0; c < m.card_count; ++c)
            if (r.get(&m.cards[c]) != AGES_OK || !card_ok(m.cards[c])) return kCorrupt;
    }
    return AGES_OK;
}

ages_result load_scenes(ages_plugin_ctx* ctx, BlobReader& r)
{
    const ages_result res = ctx->scenes.load(r);
    if (res != AGES_OK) return res;
    return size_for(ctx->scenes, ctx->scene_data) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result load_instances(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->instances.load(r);
    if (res != AGES_OK) return res;
    if (!size_for(ctx->instances, ctx->instance_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        Instance& in = ctx->instance_data[ctx->instances.index_at(i)];
        if (r.get(&in.scene) != AGES_OK || r.get(&in.mesh) != AGES_OK || r.get(&in.transform) != AGES_OK ||
            r.get(&in.flags) != AGES_OK || r.get(&in.capture_revision) != AGES_OK ||
            r.get(&in.light_revision) != AGES_OK)
            return kCorrupt;
        const ages_transform& t = in.transform;
        if (!ctx->scenes.valid(in.scene) || !ctx->meshes.valid(in.mesh) || !finite(t.rot.x) || !finite(t.rot.y) ||
            !finite(t.rot.z) || !finite(t.rot.w) || !finite(t.pos) || !finite(t.scale))
            return kCorrupt;
        in.flags &= AGES_GI_INSTANCE_TWO_SIDED;
        ++ctx->mesh_data[HandlePool::index(in.mesh)].users;
        ++ctx->scene_data[HandlePool::index(in.scene)].instance_count;
    }
    return AGES_OK;
}

ages_result load_views(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->views.load(r);
    if (res != AGES_OK) return res;
    if (ctx->views.size() > kMaxViews || !size_for(ctx->views, ctx->view_data)) return kCorrupt;
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        uint64_t scene = 0;
        ages_gi_settings settings = {}, accepted = {};
        uint32_t frame = 0;
        if (r.get(&scene) != AGES_OK || r.get(&settings) != AGES_OK || r.get(&frame) != AGES_OK) return kCorrupt;
        if (!ctx->scenes.valid(scene) || accept_settings(&settings, &accepted) != AGES_OK ||
            memcmp(&settings, &accepted, sizeof(settings)) != 0)
            return kCorrupt;
        View* v = nullptr;
        res = create_view(ctx, scene, accepted, &v);
        if (res != AGES_OK) return res;
        v->frame = frame;
        ctx->view_data[ctx->views.index_at(i)] = v;
        ++ctx->scene_data[HandlePool::index(scene)].view_count;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "gi", AGES_GI_STATE_SCHEMA);

    w.begin_chunk(kMeshes, kVersion, AGES_CHUNK_REQUIRED);
    ctx->meshes.save(w);
    for (uint32_t i = 0; i < ctx->meshes.size(); ++i) {
        const Mesh& m = ctx->mesh_data[ctx->meshes.index_at(i)];
        w.put(m.card_count);
        for (uint32_t c = 0; c < m.card_count; ++c) w.put(m.cards[c]);
    }
    w.end_chunk();

    w.begin_chunk(kScenes, kVersion, AGES_CHUNK_REQUIRED);
    ctx->scenes.save(w);
    w.end_chunk();

    w.begin_chunk(kInstances, kVersion, AGES_CHUNK_REQUIRED);
    ctx->instances.save(w);
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        const Instance& in = ctx->instance_data[ctx->instances.index_at(i)];
        w.put(in.scene);
        w.put(in.mesh);
        w.put(in.transform);  // explicit pads, zeroed on every write
        w.put(in.flags);
        w.put(in.capture_revision);
        w.put(in.light_revision);
    }
    w.end_chunk();

    w.begin_chunk(kViews, kVersion, AGES_CHUNK_REQUIRED);
    ctx->views.save(w);
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        const View& v = *ctx->view_data[ctx->views.index_at(i)];
        w.put(v.scene);
        w.put(v.settings);  // 4-byte fields only
        w.put(v.frame);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->scenes.size() || ctx->meshes.size() || ctx->instances.size() || ctx->views.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "gi");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_GI_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();

    // The chunks are read in the order they are needed, whatever their order.
    const uint32_t order[4] = {kMeshes, kScenes, kInstances, kViews};
    for (uint32_t k = 0; k < 4 && res == AGES_OK; ++k) {
        r.rewind();
        ages_state_chunk chunk;
        bool found = false;
        while (!found && r.next_chunk(&chunk)) found = chunk.tag == order[k] && chunk.version == kVersion;
        if (!found) res = kCorrupt;
        else if (k == 0) res = load_meshes(ctx, r);
        else if (k == 1) res = load_scenes(ctx, r);
        else if (k == 2) res = load_instances(ctx, r);
        else res = load_views(ctx, r);
    }
    if (res != AGES_OK) ctx->clear_state();  // leave the context valid and empty
    return res;
}

}  // namespace gi
}  // namespace ages
