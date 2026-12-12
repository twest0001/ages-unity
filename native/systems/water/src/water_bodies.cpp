// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Worlds, water bodies and exclusion boxes.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kBodyFlags = AGES_WATER_BODY_AUTO_TANGENTS | AGES_WATER_BODY_DISABLED | AGES_WATER_BODY_NO_WAVES;
constexpr float kCoordLimit = 1.0e9f;

bool coord_ok(const ages_vec3& v)
{
    return finite(v) && dmath::length_sq(v) < kCoordLimit * kCoordLimit;
}

bool body_desc_ok(const ages_water_body_desc& d)
{
    if (d.type < AGES_WATER_BODY_RIVER || d.type > AGES_WATER_BODY_OCEAN || (d.flags & ~kBodyFlags)) return false;
    const uint32_t min_points = d.type == AGES_WATER_BODY_RIVER ? 2u : 3u;
    if (d.point_count < min_points || d.point_count > AGES_WATER_MAX_SPLINE_POINTS || !d.points) return false;
    if (!finite(d.height_offset) || !(finite(d.fixed_depth) && d.fixed_depth >= 0.0f) ||
        !(finite(d.target_wave_mask_depth) && d.target_wave_mask_depth > 0.0f) || !finite(d.ocean_fallback_depth))
        return false;
    for (uint32_t i = 0; i < d.point_count; ++i) {
        const ages_water_spline_point& p = d.points[i];
        if (!coord_ok(p.position) || !coord_ok(p.arrive_tangent) || !coord_ok(p.leave_tangent)) return false;
        if (!(finite(p.width) && p.width >= 0.0f) || !(finite(p.depth) && p.depth >= 0.0f) || !finite(p.velocity))
            return false;
        if (d.type == AGES_WATER_BODY_RIVER && !(p.width > 0.0f)) return false;
    }
    if (d.island_count > AGES_WATER_MAX_ISLANDS || (d.island_count && !d.islands)) return false;
    for (uint32_t i = 0; i < d.island_count; ++i) {
        const ages_water_island& is = d.islands[i];
        if (is.count < 3 || is.count > AGES_WATER_MAX_ISLAND_POINTS || !is.points) return false;
        for (uint32_t k = 0; k < is.count; ++k)
            if (!coord_ok(is.points[k])) return false;
    }
    return true;
}

// Everything computed from the stored source data except the waves.
bool body_derive(const Frame& frame, Body& b)
{
    const bool river = b.desc.type == AGES_WATER_BODY_RIVER;
    if (!spline_build(b.spline, frame, b.points.data(), b.points.size(), !river,
                      (b.desc.flags & AGES_WATER_BODY_AUTO_TANGENTS) != 0))
        return false;
    b.island_xy.clear();
    for (uint32_t i = 0; i < b.island_points.size(); ++i)
        if (!b.island_xy.push(dmath::dot(b.island_points[i], frame.forward)) ||
            !b.island_xy.push(dmath::dot(b.island_points[i], frame.right)))
            return false;

    float sum = 0;
    b.max_half_width = 0;
    for (uint32_t i = 0; i < b.points.size(); ++i) {
        sum += dmath::dot(b.points[i].position, frame.up);
        if (b.points[i].width * 0.5f > b.max_half_width) b.max_half_width = b.points[i].width * 0.5f;
    }
    b.flat_height = sum / float(b.points.size()) + b.desc.height_offset;
    return true;
}

void body_heights(const Frame& frame, Body& b)
{
    float lo = b.flat_height, hi = b.flat_height;
    if (b.desc.type == AGES_WATER_BODY_RIVER) {
        for (uint32_t i = 0; i < b.spline.vertices.size(); ++i) {
            const float h = dmath::dot(b.spline.vertices[i].position, frame.up) + b.desc.height_offset;
            if (i == 0 || h < lo) lo = h;
            if (i == 0 || h > hi) hi = h;
        }
    }
    b.min_height = lo - b.max_wave_height;
    b.max_height = hi + b.max_wave_height;
}

} // namespace

World* find_world(ages_plugin_ctx* ctx, ages_water_world id)
{
    return ctx->worlds.valid(id.id) ? ctx->world_data[HandlePool::index(id.id)] : nullptr;
}

Body* find_body(World& world, ages_water_body id)
{
    return world.bodies.valid(id.id) ? world.body_data[HandlePool::index(id.id)] : nullptr;
}

bool world_desc_ok(const ages_water_world_desc& d)
{
    return finite(d.gravity) && d.gravity > 0.0f && finite(d.water_density_kg_m3) && d.water_density_kg_m3 > 0.0f &&
           finite(d.water_drag) && d.water_drag >= 0.0f && finite(d.water_lift) && d.water_lift >= 0.0f &&
           d.max_subdivisions <= 4 && finite(d.min_subdivision_volume_m3) && d.min_subdivision_volume_m3 > 0.0f;
}

bool exclusion_ok(const ages_water_exclusion& e)
{
    const float q = e.rotation.x * e.rotation.x + e.rotation.y * e.rotation.y + e.rotation.z * e.rotation.z + // AGES-AXIS-OK: length
                    e.rotation.w * e.rotation.w;
    return coord_ok(e.center) && coord_ok(e.half_extents) && finite(e.rotation) && q > 0.98f && q < 1.02f &&
           e.half_extents.x >= 0.0f && e.half_extents.y >= 0.0f && e.half_extents.z >= 0.0f; // AGES-AXIS-OK: box space
}

bool body_prepare_waves(ages_plugin_ctx* ctx, const World& world, Body& body)
{
    body.waves.clear();
    body.max_wave_height = 0;
    const WaveSet* set = body.desc.waves.id ? find_waves(ctx, body.desc.waves) : nullptr;
    if (set && body.desc.type != AGES_WATER_BODY_RIVER && !(body.desc.flags & AGES_WATER_BODY_NO_WAVES)) {
        if (!body.waves.resize(set->waves.size())) return false;
        for (uint32_t i = 0; i < set->waves.size(); ++i) {
            prepare_wave(set->waves[i], ctx->frame.units_per_meter, world.desc.gravity, body.waves[i]);
            body.max_wave_height += body.waves[i].amplitude;
        }
    }
    body_heights(ctx->frame, body);
    return true;
}

ages_result body_make(ages_plugin_ctx* ctx, const World& world, const ages_water_body_desc& desc, Body** out)
{
    if (!body_desc_ok(desc)) return AGES_ERR_INVALID_ARG;
    WaveSet* set = nullptr;
    if (desc.waves.id) {
        set = find_waves(ctx, desc.waves);
        if (!set) return AGES_ERR_INVALID_HANDLE;
    }
    Body* b = ctx->host.create<Body>();
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    b->init(ctx->host);
    b->desc = desc;
    b->desc.size = sizeof(ages_water_body_desc);
    b->desc._pad0 = 0;
    b->desc.points = nullptr;
    b->desc.islands = nullptr;
    b->desc.waves.id = AGES_NULL_ID; // set once the reference is counted

    bool ok = b->points.append(desc.points, desc.point_count);
    for (uint32_t i = 0; ok && i < desc.island_count; ++i)
        ok = b->island_counts.push(desc.islands[i].count) &&
             b->island_points.append(desc.islands[i].points, desc.islands[i].count);
    if (ok) ok = body_derive(ctx->frame, *b);
    if (ok) {
        b->desc.waves = desc.waves;
        if (set) ++set->users;
        ok = body_prepare_waves(ctx, world, *b);
    }
    if (!ok) {
        body_free(ctx, b);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = b;
    return AGES_OK;
}

void body_free(ages_plugin_ctx* ctx, Body* body)
{
    if (!body) return;
    if (body->desc.waves.id) {
        WaveSet* set = find_waves(ctx, body->desc.waves);
        if (set && set->users) --set->users;
    }
    ctx->host.destroy(body);
}

void bodies_reindex(World& world)
{
    for (uint32_t i = 0; i < world.bodies.size(); ++i) world.body_data[world.bodies.index_at(i)]->dense_index = i;
}

void world_free(ages_plugin_ctx* ctx, World* world)
{
    if (!world) return;
    for (uint32_t i = 0; i < world->body_data.size(); ++i) body_free(ctx, world->body_data[i]);
    for (uint32_t i = 0; i < world->floater_data.size(); ++i) floater_free(ctx, world->floater_data[i]);
    surface_release(*world);
    ctx->host.destroy(world);
}

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_water_world_desc* desc, ages_water_world* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = check_struct(desc, AGES_WATER_WORLD_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (!world_desc_ok(*desc)) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds.size() >= AGES_WATER_MAX_WORLDS) return AGES_ERR_STATE;
    World* w = ctx->host.create<World>();
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->init(ctx->host);
    w->desc = *desc;
    w->desc.size = sizeof(ages_water_world_desc);
    const uint64_t id = ctx->worlds.alloc();
    const uint32_t index = id ? HandlePool::index(id) : 0;
    if (id == AGES_NULL_ID || (index >= ctx->world_data.size() && !ctx->world_data.resize(index + 1))) {
        if (id) ctx->worlds.free(id);
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->world_data[index] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_water_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ctx->world_data[HandlePool::index(world.id)] = nullptr;
    ctx->worlds.free(world.id);
    world_free(ctx, w);
    return AGES_OK;
}

ages_result AGES_CALL world_set(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_world_desc* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    const ages_result r = check_struct(desc, AGES_WATER_WORLD_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (!world_desc_ok(*desc)) return AGES_ERR_INVALID_ARG;
    w->desc = *desc;
    w->desc.size = sizeof(ages_water_world_desc);
    for (uint32_t i = 0; i < w->bodies.size(); ++i)
        if (!body_prepare_waves(ctx, *w, *w->body_data[w->bodies.index_at(i)])) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result AGES_CALL body_create(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_body_desc* desc,
                                  ages_water_body* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ages_result r = check_struct(desc, AGES_WATER_BODY_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (w->bodies.size() >= AGES_WATER_MAX_BODIES) return AGES_ERR_STATE;
    Body* b = nullptr;
    r = body_make(ctx, *w, *desc, &b);
    if (r != AGES_OK) return r;
    const uint64_t id = w->bodies.alloc();
    const uint32_t index = id ? HandlePool::index(id) : 0;
    if (id == AGES_NULL_ID || (index >= w->body_data.size() && !w->body_data.resize(index + 1))) {
        if (id) w->bodies.free(id);
        body_free(ctx, b);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->body_data[index] = b;
    bodies_reindex(*w);
    surface_release(*w); // tile body indices are stale
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL body_set(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body,
                               const ages_water_body_desc* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Body* old = find_body(*w, body);
    if (!old) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ages_result r = check_struct(desc, AGES_WATER_BODY_DESC_VERSION);
    if (r != AGES_OK) return r;
    Body* b = nullptr;
    r = body_make(ctx, *w, *desc, &b);
    if (r != AGES_OK) return r;
    b->dense_index = old->dense_index;
    w->body_data[HandlePool::index(body.id)] = b;
    body_free(ctx, old);
    surface_release(*w);
    return AGES_OK;
}

ages_result AGES_CALL body_destroy(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Body* b = find_body(*w, body);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    w->body_data[HandlePool::index(body.id)] = nullptr;
    w->bodies.free(body.id);
    body_free(ctx, b);
    bodies_reindex(*w);
    surface_release(*w);
    return AGES_OK;
}

ages_result AGES_CALL body_info(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body,
                                ages_water_body_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Body* b = find_body(*w, body);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_struct(out, AGES_WATER_BODY_INFO_VERSION);
    if (r != AGES_OK) return r;
    const Frame& f = ctx->frame;
    const float pad = b->desc.type == AGES_WATER_BODY_RIVER ? b->max_half_width : 0.0f;
    ages_water_body_info info = {};
    info.size = sizeof(info);
    info.version = AGES_WATER_BODY_INFO_VERSION;
    info.type = b->desc.type;
    info.body_index = b->dense_index;
    info.max_wave_height = b->max_wave_height;
    info.length = b->spline.length;
    // The box of the (forward, right, up) extents, mapped back to host axes.
    for (int corner = 0; corner < 8; ++corner) {
        const float x = (corner & 1) ? b->spline.max_x + pad : b->spline.min_x - pad;
        const float y = (corner & 2) ? b->spline.max_y + pad : b->spline.min_y - pad;
        const float h = (corner & 4) ? b->max_height : b->min_height;
        const ages_vec3 p = dmath::add(dmath::add(dmath::scale(f.forward, x), dmath::scale(f.right, y)),
                                       dmath::scale(f.up, h));
        if (corner == 0) info.bounds_min = info.bounds_max = p;
        info.bounds_min.x = p.x < info.bounds_min.x ? p.x : info.bounds_min.x; // AGES-AXIS-OK: componentwise box
        info.bounds_min.y = p.y < info.bounds_min.y ? p.y : info.bounds_min.y; // AGES-AXIS-OK: componentwise box
        info.bounds_min.z = p.z < info.bounds_min.z ? p.z : info.bounds_min.z; // AGES-AXIS-OK: componentwise box
        info.bounds_max.x = p.x > info.bounds_max.x ? p.x : info.bounds_max.x; // AGES-AXIS-OK: componentwise box
        info.bounds_max.y = p.y > info.bounds_max.y ? p.y : info.bounds_max.y; // AGES-AXIS-OK: componentwise box
        info.bounds_max.z = p.z > info.bounds_max.z ? p.z : info.bounds_max.z; // AGES-AXIS-OK: componentwise box
    }
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL exclusion_set(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_exclusion* exclusions,
                                    uint32_t count)
{
    if (!ctx || count > AGES_WATER_MAX_EXCLUSIONS || (count && !exclusions)) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < count; ++i)
        if (!exclusion_ok(exclusions[i])) return AGES_ERR_INVALID_ARG;
    if (!w->exclusions.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    w->exclusions.clear();
    for (uint32_t i = 0; i < count; ++i) {
        ages_water_exclusion e = exclusions[i];
        e._pad0 = e._pad1 = 0.0f;
        w->exclusions.push(e);
    }
    return AGES_OK;
}

} // namespace water
} // namespace ages
