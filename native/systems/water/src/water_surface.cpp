// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Body footprints for the tile quadtree (which is in epic/).
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kMaxLods = 12;
constexpr float kMaxTilesPerSide = 4096.0f;

void* tree_alloc(void* user, uint64_t size, uint64_t align)
{
    return static_cast<const Host*>(user)->alloc_bytes(size, align, AGES_MEM_STATE);
}

void tree_free(void* user, void* ptr) { static_cast<const Host*>(user)->free(ptr); }

} // namespace

bool surface_desc_ok(const ages_water_surface_desc& d)
{
    return finite(d.center) && finite(d.half_extent_forward) && d.half_extent_forward > 0.0f &&
           finite(d.half_extent_right) && d.half_extent_right > 0.0f && finite(d.tile_size) && d.tile_size > 0.0f &&
           2.0f * d.half_extent_forward / d.tile_size <= kMaxTilesPerSide &&
           2.0f * d.half_extent_right / d.tile_size <= kMaxTilesPerSide && d.lod_count >= 1 && d.lod_count <= kMaxLods &&
           finite(d.lod_scale) && d.lod_scale > 0.0f && finite(d.far_extent) && d.far_extent >= 0.0f && d.flags == 0;
}

void surface_release(World& world)
{
    if (world.tree) surface_tree_destroy(world.tree);
    world.tree = nullptr;
}

ages_result surface_rebuild(ages_plugin_ctx* ctx, World& world, const ages_water_surface_desc& desc)
{
    const Frame& f = ctx->frame;
    const float cx = dmath::dot(desc.center, f.forward), cy = dmath::dot(desc.center, f.right);

    // All footprints share these arrays; pointers are taken once they stop growing.
    Array<float> points(ctx->host, AGES_MEM_TEMP), widths(ctx->host, AGES_MEM_TEMP);
    Array<uint32_t> offsets(ctx->host, AGES_MEM_TEMP);
    Array<Footprint> footprints(ctx->host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const Body& b = *world.body_data[world.bodies.index_at(i)];
        if (b.desc.flags & AGES_WATER_BODY_DISABLED) continue;
        const bool river = b.desc.type == AGES_WATER_BODY_RIVER;
        // Outlines drop the repeated closing vertex.
        const uint32_t n = b.spline.vertices.size() - (river ? 0 : 1);
        Footprint fp = {};
        fp.type = b.desc.type;
        fp.priority = b.desc.priority;
        fp.body_index = b.dense_index;
        fp.point_count = n;
        fp.min_height = b.min_height;
        fp.max_height = b.max_height;
        fp.surface_height = b.flat_height;
        if (!offsets.push(widths.size()) || !footprints.push(fp)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < n; ++k) {
            const SplineVertex& v = b.spline.vertices[k];
            if (!points.push(v.x - cx) || !points.push(v.y - cy) || !widths.push(v.width))
                return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    for (uint32_t i = 0; i < footprints.size(); ++i) {
        footprints[i].points = points.data() + 2 * size_t(offsets[i]);
        footprints[i].widths = footprints[i].type == AGES_WATER_BODY_RIVER ? widths.data() + offsets[i] : nullptr;
    }

    const Allocator memory = {&ctx->host, tree_alloc, tree_free};
    SurfaceTree* tree = surface_tree_build(memory, f, desc, footprints.data(), footprints.size());
    if (!tree) return AGES_ERR_OUT_OF_MEMORY;
    surface_release(world);
    world.tree = tree;
    return AGES_OK;
}

ages_result AGES_CALL surface_build(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_surface_desc* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ages_result r = check_struct(desc, AGES_WATER_SURFACE_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (!surface_desc_ok(*desc)) return AGES_ERR_INVALID_ARG;
    r = surface_rebuild(ctx, *w, *desc);
    if (r != AGES_OK) return r;
    w->surface_desc = *desc;
    w->surface_desc.size = sizeof(ages_water_surface_desc);
    w->has_surface = 1;
    return AGES_OK;
}

ages_result AGES_CALL surface_select(ages_plugin_ctx* ctx, ages_water_world world,
                                     const ages_water_select_params* params, ages_water_tile* out, uint32_t capacity,
                                     uint32_t* count)
{
    if (!ctx || !count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_struct(params, AGES_WATER_SELECT_PARAMS_VERSION);
    if (r != AGES_OK) return r;
    if (!finite(params->camera) || !finite(params->height_morph) || params->plane_count > 6 || params->flags)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < params->plane_count * 4; ++i)
        if (!finite(params->planes[i])) return AGES_ERR_INVALID_ARG;
    if (!w->tree) return AGES_ERR_STATE;
    *count = surface_tree_select(*w->tree, ctx->frame, *params, out, capacity);
    return *count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

} // namespace water
} // namespace ages
