// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Views: view_prepare plans a frame into view-owned arrays and view_write copies
// it out. A plan that is never written makes the next prepare start over, so the
// GPU copy can never disagree with ours.
#include <string.h>

#include "sdf_core.hpp"
#include "sdf_view.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kMaxResolution = 512;
constexpr uint32_t kMaxAtlasBricks = 1u << 22;
constexpr uint32_t kMipFactor = 4;

View* view_from(const Scene& s, ages_sdf_view view)
{
    return s.views.valid(view.id) ? s.view_slots[HandlePool::index(view.id)] : nullptr;
}

bool desc_valid(const ages_sdf_view_desc& d)
{
    if (d.clipmap_count > AGES_SDF_MAX_CLIPMAPS || d.clipmap_resolution > kMaxResolution) return false;
    if (!finite(d.view_distance) || !(d.view_distance > 0.0f)) return false;
    if (!finite(d.distance_exponent) || !(d.distance_exponent > 1.0f) || d.distance_exponent > 8.0f) return false;
    if (!finite(d.occupancy) || !(d.occupancy > 0.0f)) return false;
    if (!d.updates_per_frame || d.upload_budget_bytes < AGES_SDF_BRICK_BYTES) return false;
    if (d.atlas_bricks_xy < 1u || d.atlas_bricks_xy > 256u || d.atlas_max_bricks_z < 1u || d.atlas_max_bricks_z > 512u)
        return false;
    return uint64_t(d.atlas_bricks_xy) * d.atlas_bricks_xy * d.atlas_max_bricks_z <= kMaxAtlasBricks;
}

void view_free(Host host, View* v)
{
    if (!v) return;
    atlas_reset(v->atlas, host);
    host.destroy(v);
}

View* view_build(Host host, const ages_sdf_view_desc& desc)
{
    View* v = host.create<View>();
    if (!v) return nullptr;
    v->desc = desc;
    v->resolution = ages_sdf_epic_clipmap_resolution(desc.clipmap_resolution);
    v->pages_per_edge = v->resolution / AGES_SDF_UNIQUE_PAGE_SIZE;
    v->layers = (desc.flags & AGES_SDF_VIEW_NO_STATIC_CACHE) ? 1u : 2u;
    if (desc.clipmap_count) {
        ages_sdf_epic_page_atlas_size(v->pages_per_edge, desc.clipmap_count, v->layers, desc.occupancy, v->atlas_pages);
        v->max_pages = v->atlas_pages[0] * v->atlas_pages[1] * v->atlas_pages[2];
    }
    v->dirty.init(host);
    v->table.init(host);
    v->free_pages.init(host);
    Plan& p = v->plan;
    p.objects.init(host);
    p.asset_mips.init(host);
    p.indirection.init(host);
    p.uploads.init(host);
    p.table.init(host);
    p.jobs.init(host);
    p.page_objects.init(host);
    if (!atlas_init(v->atlas, host, desc.atlas_bricks_xy, desc.atlas_max_bricks_z) || !clipmap_init(*v)) {
        view_free(host, v);
        return nullptr;
    }
    return v;
}

void view_reset(Host host, View& v)
{
    atlas_reset(v.atlas, host);
    clipmap_reset(v);
    v.planned = 0;
}

void plan_clear(Plan& p)
{
    p.objects.clear();
    p.asset_mips.clear();
    p.indirection.clear();
    p.uploads.clear();
    p.table.clear();
    p.jobs.clear();
    p.page_objects.clear();
    memset(&p.constants, 0, sizeof(p.constants));
    p.clipmap_mask = 0;
}

// Objects in committed order; an instance destroyed since keeps its index and is
// marked empty (info.y = 0).
bool plan_objects(const View& v, const Scene& s, Plan& p, Array<uint32_t>& object_of_slot)
{
    const InstanceTree* tree = s.tree;
    const uint32_t count = tree ? tree->items.size() : 0u;
    if (!p.objects.resize(count) || !object_of_slot.resize(s.instances.slot_count())) return false;
    for (uint32_t i = 0; i < object_of_slot.size(); ++i) object_of_slot[i] = UINT32_MAX;
    for (uint32_t i = 0; i < count; ++i) {
        const TreeItem& item = tree->items[i];
        ages_sdf_gpu_object& o = p.objects[i];
        memset(&o, 0, sizeof(o));
        if (!s.instances.valid(item.id)) continue;
        const uint32_t mesh = item.instance.mesh;
        ages_sdf_epic_pack_object(&item.instance.desc.transform, (*s.mesh_slots)[mesh].header, &o);
        uint32_t bias_bits;
        memcpy(&bias_bits, &item.instance.desc.self_shadow_bias, sizeof(bias_bits));
        o.info = {mesh * AGES_SDF_NUM_MIPS, v.atlas.meshes[mesh].resident, item.instance.desc.flags, bias_bits};
        object_of_slot[HandlePool::index(item.id)] = i;
    }
    return true;
}

void plan_constants(const View& v, const float camera[3], Plan& p)
{
    ages_sdf_gpu_constants& c = p.constants;
    c.counts = {p.objects.size(), v.desc.clipmap_count, v.max_pages, v.frame_index};
    const uint32_t xy = v.atlas.xy, z = v.atlas.z;
    c.brick_atlas = {xy, xy, z, v.layers};
    const float texels_xy = float(xy * AGES_SDF_BRICK_SIZE), texels_z = float(z * AGES_SDF_BRICK_SIZE);
    c.brick_atlas_inv_texels = {1.0f / texels_xy, 1.0f / texels_xy, 1.0f / texels_z, 0.0f};
    c.view_origin = {camera[0], camera[1], camera[2], 0.0f};  // AGES-AXIS-OK: components
    if (!v.desc.clipmap_count) return;
    c.page_atlas = {v.atlas_pages[0], v.atlas_pages[1], v.atlas_pages[2], v.pages_per_edge};  // AGES-AXIS-OK: atlas space
    c.page_atlas_inv_texels = {1.0f / float(v.atlas_pages[0] * AGES_SDF_PAGE_SIZE),
                               1.0f / float(v.atlas_pages[1] * AGES_SDF_PAGE_SIZE),
                               1.0f / float(v.atlas_pages[2] * AGES_SDF_PAGE_SIZE), 0.0f};  // AGES-AXIS-OK: atlas space
    for (uint32_t i = 0; i < v.desc.clipmap_count; ++i) {
        const float half = clipmap_half_extent(v, i);
        const float voxel = 2.0f * half / float(v.resolution);
        const float page = voxel * float(AGES_SDF_UNIQUE_PAGE_SIZE);
        const Clipmap& clip = v.clipmaps[i];
        c.clipmap_center_extent[i] = {float(clip.center[0]) * page, float(clip.center[1]) * page,
                                      float(clip.center[2]) * page, half};
        c.clipmap_uv_add_mul[i] = {0.0f, 0.0f, 0.0f, 0.5f / half};  // world-anchored wraparound
        c.clipmap_misc[i] = {voxel, float(AGES_SDF_INFLUENCE_VOXELS) * voxel, clip.valid ? 1.0f : 0.0f, 0.0f};
    }
}

bool view_ok(const ages_view& view, uint32_t needed, uint32_t stride)
{
    return !needed || (view.data && view.stride == stride && view.count >= needed);
}

template <class T>
void copy_out(const ages_view& view, const Array<T>& from)
{
    if (from.size()) memcpy(view.data, from.data(), size_t(from.size()) * sizeof(T));
}

}  // namespace

void views_on_commit(ages_plugin_ctx&, Scene& s, const Box* boxes, uint32_t count)
{
    for (uint32_t i = 0; i < s.views.size(); ++i) {
        View& v = *s.view_slots[s.views.index_at(i)];
        for (uint32_t b = 0; b < count; ++b) clipmap_mark(v, boxes[b]);
    }
}

void views_on_mesh_released(ages_plugin_ctx& ctx, Scene& s, uint32_t mesh_index)
{
    for (uint32_t i = 0; i < s.views.size(); ++i)
        atlas_release_mesh(s.view_slots[s.views.index_at(i)]->atlas, ctx.host, mesh_index);
}

void views_destroy_all(ages_plugin_ctx& ctx, Scene& s)
{
    for (View*& v : s.view_slots) {
        view_free(ctx.host, v);
        v = nullptr;
    }
    s.views.clear();
}

bool views_save(const Scene& s, BlobWriter& w)
{
    if (!s.views.save(w)) return false;
    for (uint32_t i = 0; i < s.views.size(); ++i) {
        const View& v = *s.view_slots[s.views.index_at(i)];
        w.put(v.desc);
        w.put(v.frame_index);
    }
    return w.ok();
}

ages_result views_load(ages_plugin_ctx& ctx, Scene& s, BlobReader& r)
{
    ages_result res = s.views.load(r);
    if (res != AGES_OK) return res;
    if (s.views.slot_count() > AGES_SDF_MAX_VIEWS) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < s.views.size(); ++i) {
        ages_sdf_view_desc desc;
        uint32_t frame = 0;
        if ((res = r.get(&desc)) != AGES_OK || (res = r.get(&frame)) != AGES_OK) return res;
        if (!desc_valid(desc)) return AGES_ERR_CORRUPT_DATA;
        View* v = view_build(ctx.host, desc);
        if (!v) return AGES_ERR_OUT_OF_MEMORY;
        v->frame_index = frame;
        s.view_slots[s.views.index_at(i)] = v;
    }
    return AGES_OK;
}

ages_result AGES_CALL default_view_desc(ages_plugin_ctx* ctx, ages_sdf_view_desc* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_VIEW_DESC_VERSION;
    out->clipmap_count = 4;
    out->clipmap_resolution = 128;
    out->view_distance = 200.0f / ctx->host.space().meters_per_unit;  // UE: 200 m  AGES-AXIS-OK: unit conversion
    out->distance_exponent = 2.0f;
    out->occupancy = 0.3f;
    out->updates_per_frame = 2;
    out->upload_budget_bytes = 8u << 20;
    out->atlas_bricks_xy = 128;
    out->atlas_max_bricks_z = 32;
    return AGES_OK;
}

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_view_desc* desc,
                                  ages_sdf_view* out_view)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (!desc || !out_view) return AGES_ERR_INVALID_ARG;
    out_view->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_SDF_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    if (!desc_valid(*desc)) return AGES_ERR_INVALID_ARG;
    if (s->views.size() >= AGES_SDF_MAX_VIEWS) return AGES_SDF_ERR_TOO_LARGE;
    const uint64_t id = s->views.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    View* v = view_build(ctx->host, *desc);
    if (!v) {
        s->views.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    s->view_slots[HandlePool::index(id)] = v;
    out_view->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    View* v = view_from(*s, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    view_free(ctx->host, v);
    s->view_slots[HandlePool::index(view.id)] = nullptr;
    s->views.free(view.id);
    return AGES_OK;
}

ages_result AGES_CALL view_resources(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                     ages_sdf_view_resources* out)
{
    Scene* s = scene_from(ctx, scene);
    const View* v = s ? view_from(*s, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_VIEW_RESOURCES_VERSION;
    const uint32_t xy = v->atlas.xy * AGES_SDF_BRICK_SIZE;
    out->brick_atlas_texels[0] = xy;
    out->brick_atlas_texels[1] = xy;
    out->brick_atlas_texels[2] = v->atlas.z * AGES_SDF_BRICK_SIZE;
    if (v->desc.clipmap_count) {
        const uint32_t n = v->pages_per_edge, mip = v->resolution / kMipFactor;
        for (int a = 0; a < 3; ++a) out->page_atlas_texels[a] = v->atlas_pages[a] * AGES_SDF_PAGE_SIZE;
        out->page_table_texels[0] = out->page_table_texels[1] = n;
        out->page_table_texels[2] = n * v->desc.clipmap_count * v->layers;  // AGES-AXIS-OK: table space
        out->mip_texels[0] = out->mip_texels[1] = mip;
        out->mip_texels[2] = mip * v->desc.clipmap_count;  // AGES-AXIS-OK: texture space
        out->max_pages = v->max_pages;
    }
    out->indirection_words = v->atlas.words;
    out->max_objects = s->desc.max_instances;
    out->max_asset_mips = AGES_SDF_MAX_MESHES * AGES_SDF_NUM_MIPS;
    return AGES_OK;
}

ages_result AGES_CALL view_invalidate(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view)
{
    Scene* s = scene_from(ctx, scene);
    View* v = s ? view_from(*s, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;
    view_reset(ctx->host, *v);
    return AGES_OK;
}

ages_result AGES_CALL view_prepare(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                   const ages_sdf_frame_input* input, ages_sdf_frame_counts* out_counts)
{
    Scene* s = scene_from(ctx, scene);
    View* v = s ? view_from(*s, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!input || input->size < sizeof(*input) || !out_counts || out_counts->size < sizeof(*out_counts))
        return AGES_ERR_INVALID_ARG;
    if (input->version != AGES_SDF_FRAME_INPUT_VERSION) return AGES_ERR_VERSION;
    const float camera[3] = {input->camera_position[0], input->camera_position[1], input->camera_position[2]};
    if (!finite(camera[0]) || !finite(camera[1]) || !finite(camera[2])) return AGES_ERR_INVALID_ARG;

    if (v->planned) view_reset(ctx->host, *v);  // the last plan never reached the GPU
    Plan& p = v->plan;
    plan_clear(p);

    // Residency first: the object records carry the resident mip counts.
    ages_result r = atlas_plan(*v, ctx->host, *s, camera, p);
    // Pages built from the coarser mips are built again (UE recaptures on streaming).
    for (uint32_t i = 0; r == AGES_OK && s->tree && i < s->tree->items.size(); ++i) {
        const TreeItem& item = s->tree->items[i];
        if (!s->instances.valid(item.id) || !v->atlas.meshes[item.instance.mesh].gained) continue;
        Box box;
        for (int a = 0; a < 3; ++a) {
            box.min[a] = item.instance.bounds_min[a];
            box.max[a] = item.instance.bounds_max[a];
        }
        box.is_static = (item.instance.desc.flags & AGES_SDF_INSTANCE_STATIC) ? 1u : 0u;
        clipmap_mark(*v, box);
    }
    Array<uint32_t> object_of_slot(ctx->host, AGES_MEM_TEMP);
    if (r == AGES_OK && !plan_objects(*v, *s, p, object_of_slot)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK && v->desc.clipmap_count &&
        !clipmap_plan(*v, ctx->host, *s, camera, (input->flags & AGES_SDF_FRAME_FULL_UPDATE) != 0, object_of_slot, p))
        r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        view_reset(ctx->host, *v);
        return r;
    }
    plan_constants(*v, camera, p);
    v->planned = 1;
    v->planned_serial = s->commit_serial;

    memset(out_counts, 0, sizeof(*out_counts));
    out_counts->size = sizeof(*out_counts);
    out_counts->version = AGES_SDF_FRAME_COUNTS_VERSION;
    out_counts->objects = p.objects.size();
    out_counts->asset_mips = p.asset_mips.size();
    out_counts->indirection_writes = p.indirection.size();
    out_counts->brick_uploads = p.uploads.size();
    out_counts->page_table_writes = p.table.size();
    out_counts->page_jobs = p.jobs.size();
    out_counts->page_objects = p.page_objects.size();
    out_counts->clipmap_mask = p.clipmap_mask;
    return AGES_OK;
}

ages_result AGES_CALL view_write(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                 const ages_sdf_frame_buffers* b, ages_sdf_gpu_constants* out_constants)
{
    Scene* s = scene_from(ctx, scene);
    View* v = s ? view_from(*s, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!b || b->size < sizeof(*b) || !out_constants) return AGES_ERR_INVALID_ARG;
    if (b->version != AGES_SDF_FRAME_BUFFERS_VERSION) return AGES_ERR_VERSION;
    if (!v->planned || v->planned_serial != s->commit_serial) return AGES_ERR_STATE;
    const Plan& p = v->plan;
    const uint32_t uploads = p.uploads.size();
    if (!view_ok(b->objects, p.objects.size(), sizeof(ages_sdf_gpu_object)) ||
        !view_ok(b->asset_mips, p.asset_mips.size(), sizeof(ages_sdf_gpu_asset_mip)) ||
        !view_ok(b->indirection_writes, p.indirection.size(), sizeof(ages_sdf_word_write)) ||
        !view_ok(b->brick_uploads, uploads, sizeof(ages_sdf_brick_upload)) ||
        !view_ok(b->brick_data, uploads * AGES_SDF_BRICK_BYTES, 1) ||
        !view_ok(b->page_table_writes, p.table.size(), sizeof(ages_sdf_word_write)) ||
        !view_ok(b->page_jobs, p.jobs.size(), sizeof(ages_sdf_page_job)) ||
        !view_ok(b->page_objects, p.page_objects.size(), sizeof(uint32_t)))
        return AGES_ERR_BUFFER_TOO_SMALL;

    copy_out(b->objects, p.objects);
    copy_out(b->asset_mips, p.asset_mips);
    copy_out(b->indirection_writes, p.indirection);
    for (uint32_t i = 0; i < uploads; ++i) {
        const Upload& u = p.uploads[i];
        memcpy(static_cast<uint8_t*>(b->brick_uploads.data) + size_t(i) * sizeof(u.record), &u.record, sizeof(u.record));
        memcpy(static_cast<uint8_t*>(b->brick_data.data) + u.record.data_offset, u.source, AGES_SDF_BRICK_BYTES);
    }
    copy_out(b->page_table_writes, p.table);
    copy_out(b->page_jobs, p.jobs);
    copy_out(b->page_objects, p.page_objects);
    *out_constants = p.constants;
    v->planned = 0;
    ++v->frame_index;
    return AGES_OK;
}

ages_result AGES_CALL view_stats(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                 ages_sdf_view_stats* out)
{
    Scene* s = scene_from(ctx, scene);
    const View* v = s ? view_from(*s, view) : nullptr;
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_VIEW_STATS_VERSION;
    out->bricks_capacity = v->atlas.xy * v->atlas.xy * v->atlas.z;
    out->bricks_used = out->bricks_capacity - v->atlas.free_bricks.size();
    out->pages_capacity = v->max_pages;
    out->pages_used = v->max_pages - v->free_pages.size();
    out->pending_brick_uploads = v->atlas.pending_bricks;
    out->failed_page_allocations = v->failed_pages;
    for (uint32_t m = 0; m < v->atlas.meshes.size(); ++m) {
        const uint32_t resident = v->atlas.meshes[m].resident;
        if (resident) ++out->meshes_at_mip[AGES_SDF_NUM_MIPS - resident];
    }
    out->frame_index = v->frame_index;
    return AGES_OK;
}

}  // namespace ages::sdf
