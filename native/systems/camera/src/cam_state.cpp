// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: CAMV (views and their blend stacks), CAMX (contexts), CAMS (shakes
// and sources). Sets are assets: the host registers them again. Every struct
// written whole here has explicit padding only. The blob is untrusted: counts,
// handles and indices are checked, and a failed load leaves the context empty.
#include "src/cam_internal.hpp"

namespace ages {
namespace camera {
namespace {

constexpr uint32_t kViews = AGES_FOURCC('C', 'A', 'M', 'V');
constexpr uint32_t kContexts = AGES_FOURCC('C', 'A', 'M', 'X');
constexpr uint32_t kShakes = AGES_FOURCC('C', 'A', 'M', 'S');
constexpr uint32_t kChunkVersion = 1;

#define GET(x)                                                \
    do {                                                      \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

void save_view(BlobWriter& w, const ViewRec& v)
{
    w.put(v.desc);
    w.put(v.control_rotation);
    w.put(v.variable_count);
    w.write(v.variables, uint64_t(v.variable_count) * sizeof(v.variables[0]));
    w.put(v.override_context.id);
    w.put(v.override_rig);
    w.put(v.aspect);
    w.put(v.pose);
    for (uint32_t layer = 0; layer < kLayers; ++layer) {
        const ages_camera_epic_stack* s = v.stacks[layer];
        const uint32_t present = s ? 1 : 0;
        w.put(present);
        if (!s) continue;
        w.put(s->count);
        w.put(s->next_id);
        w.write(s->entries, uint64_t(s->count) * sizeof(s->entries[0]));
    }
    // Answers submitted for the next frame belong to the state.
    w.put(v.queries.answer_count);
    w.write(v.queries.answers, uint64_t(v.queries.answer_count) * sizeof(v.queries.answers[0]));
}

ages_result load_view(ages_plugin_ctx* ctx, BlobReader& r, ViewRec& v)
{
    GET(v.desc);
    GET(v.control_rotation);
    GET(v.variable_count);
    if (v.variable_count > AGES_CAMERA_MAX_VARIABLES) return AGES_ERR_CORRUPT_DATA;
    if (r.read(v.variables, uint64_t(v.variable_count) * sizeof(v.variables[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    GET(v.override_context.id);
    GET(v.override_rig);
    GET(v.aspect);
    GET(v.pose);
    for (uint32_t layer = 0; layer < kLayers; ++layer) {
        uint32_t present;
        GET(present);
        if (present > 1) return AGES_ERR_CORRUPT_DATA;
        if (!present) continue;
        ages_camera_epic_stack* s = ctx->host.alloc<ages_camera_epic_stack>(1, AGES_MEM_STATE);
        if (!s) return AGES_ERR_OUT_OF_MEMORY;
        memset(static_cast<void*>(s), 0, sizeof(*s));
        s->layer = layer;
        v.stacks[layer] = s; // freed with the view on failure
        uint32_t count;
        GET(count);
        GET(s->next_id);
        if (count > AGES_CAMERA_MAX_STACK) return AGES_ERR_CORRUPT_DATA;
        if (r.read(s->entries, uint64_t(count) * sizeof(s->entries[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
        s->count = count;
    }
    GET(v.queries.answer_count);
    if (v.queries.answer_count > AGES_CAMERA_MAX_QUERIES) return AGES_ERR_CORRUPT_DATA;
    if (r.read(v.queries.answers, uint64_t(v.queries.answer_count) * sizeof(v.queries.answers[0])) != AGES_OK)
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

void save_context(BlobWriter& w, const ContextRec& c)
{
    const ages_camera_epic_context& d = c.data;
    w.put(c.view.id);
    w.put(d.handle.id);
    w.put(d.asset_id);
    w.put(d.pivot);
    w.put(d.velocity);
    w.put(d.priority);
    w.put(d.order);
    w.put(d.flags);
    w.put(d.tag_count);
    w.write(d.tags, sizeof(d.tags));
    w.put(d.target_count);
    w.write(c.targets, uint64_t(d.target_count) * sizeof(c.targets[0]));
    w.put(d.variable_count);
    w.write(c.variables, uint64_t(d.variable_count) * sizeof(c.variables[0]));
}

ages_result load_context(ages_plugin_ctx* ctx, BlobReader& r, ContextRec& c)
{
    ages_camera_epic_context& d = c.data;
    GET(c.view.id);
    GET(d.handle.id);
    GET(d.asset_id);
    GET(d.pivot);
    GET(d.velocity);
    GET(d.priority);
    GET(d.order);
    GET(d.flags);
    GET(d.tag_count);
    if (r.read(d.tags, sizeof(d.tags)) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    GET(d.target_count);
    if (d.tag_count > AGES_CAMERA_MAX_TAGS || d.target_count > AGES_CAMERA_MAX_TARGETS || !find_view(ctx, c.view))
        return AGES_ERR_CORRUPT_DATA;
    if (r.read(c.targets, uint64_t(d.target_count) * sizeof(c.targets[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    GET(d.variable_count);
    if (d.variable_count > AGES_CAMERA_MAX_VARIABLES) return AGES_ERR_CORRUPT_DATA;
    if (r.read(c.variables, uint64_t(d.variable_count) * sizeof(c.variables[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    d.targets = c.targets;
    d.variables = c.variables;
    return AGES_OK;
}

// Allocate a zeroed record for each live id of a loaded pool.
template <class T>
ages_result alloc_records(ages_plugin_ctx* ctx, const HandlePool& pool, Array<T*>& data)
{
    if (!data.resize(pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < pool.size(); ++i) {
        T* record = ctx->host.alloc<T>(1, AGES_MEM_STATE);
        if (!record) return AGES_ERR_OUT_OF_MEMORY;
        memset(static_cast<void*>(record), 0, sizeof(T));
        data[pool.index_at(i)] = record;
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_state_chunk chunk;
    bool views = false, contexts = false, shakes = false;
    while (r.next_chunk(&chunk)) {
        const bool known = chunk.tag == kViews || chunk.tag == kContexts || chunk.tag == kShakes;
        if (!known) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
        if (chunk.tag == kViews) {
            if (views || ctx->views.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            views = true;
            if (ctx->views.slot_count() > AGES_CAMERA_MAX_VIEWS) return AGES_ERR_CORRUPT_DATA;
            ages_result res = alloc_records(ctx, ctx->views, ctx->view_data);
            if (res != AGES_OK) return res;
            for (uint32_t i = 0; i < ctx->views.size(); ++i) {
                ViewRec& v = *ctx->view_data[ctx->views.index_at(i)];
                v.handle.id = ctx->views.id_at(i);
                res = load_view(ctx, r, v);
                if (res != AGES_OK) return res;
            }
        } else if (chunk.tag == kContexts) { // written after the views
            if (!views || contexts || ctx->contexts.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            contexts = true;
            ages_result res = alloc_records(ctx, ctx->contexts, ctx->context_data);
            if (res != AGES_OK) return res;
            GET(ctx->context_order);
            for (uint32_t i = 0; i < ctx->contexts.size(); ++i) {
                res = load_context(ctx, r, *ctx->context_data[ctx->contexts.index_at(i)]);
                if (res != AGES_OK) return res;
            }
        } else {
            if (!views || shakes || ctx->shakes.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            shakes = true;
            if (!ctx->shake_data.resize(ctx->shakes.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < ctx->shakes.size(); ++i) {
                ShakeRec& s = ctx->shake_data[ctx->shakes.index_at(i)];
                GET(s.view.id);
                GET(s.shake);
            }
            if (ctx->sources.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            if (!ctx->source_data.resize(ctx->sources.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < ctx->sources.size(); ++i) {
                SourceRec& s = ctx->source_data[ctx->sources.index_at(i)];
                GET(s.desc);
                GET(s.shake);
            }
        }
    }
    return views && contexts && shakes ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_ERR_STATE;
    BlobWriter w(ctx->host, "camera", AGES_CAMERA_STATE_SCHEMA);

    w.begin_chunk(kViews, kChunkVersion);
    ctx->views.save(w);
    for (uint32_t i = 0; i < ctx->views.size(); ++i) save_view(w, *ctx->view_data[ctx->views.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kContexts, kChunkVersion);
    ctx->contexts.save(w);
    w.put(ctx->context_order);
    for (uint32_t i = 0; i < ctx->contexts.size(); ++i) save_context(w, *ctx->context_data[ctx->contexts.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kShakes, kChunkVersion);
    ctx->shakes.save(w);
    for (uint32_t i = 0; i < ctx->shakes.size(); ++i) {
        const ShakeRec& s = ctx->shake_data[ctx->shakes.index_at(i)];
        w.put(s.view.id);
        w.put(s.shake);
    }
    ctx->sources.save(w);
    for (uint32_t i = 0; i < ctx->sources.size(); ++i) {
        const SourceRec& s = ctx->source_data[ctx->sources.index_at(i)];
        w.put(s.desc);
        w.put(s.shake);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->views.size() || ctx->contexts.size() || ctx->shakes.size() || ctx->sources.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "camera");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_CAMERA_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state();
    return res;
}

} // namespace camera
} // namespace ages
