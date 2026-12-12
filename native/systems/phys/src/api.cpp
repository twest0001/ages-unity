// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The function table: cooking, registries, worlds, step, queries, joints, events,
// contacts and the debug snapshot. Body calls are in api_bodies.cpp.
#include <string.h>

#include "api.hpp"
#include "joints_api.hpp"
#include "query.hpp"
#include "solver_api.hpp"
#include "validate.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint64_t kMaxCookTriangles = AGES_PHYS_MAX_MESH_TRIANGLES;

template <class T>
bool view_ok(const ages_cview& v, uint64_t count_limit)
{
    return v.count <= count_limit && (!v.count || (v.data && v.stride >= sizeof(T)));
}
template <class T>
T view_get(const ages_cview& v, uint64_t i)
{
    T t;
    memcpy(&t, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof(T));
    return t;
}
template <class T>
void view_put(const ages_view& v, uint64_t i, const T& t)
{
    memcpy(static_cast<uint8_t*>(v.data) + i * v.stride, &t, sizeof(T));
}

ages_result write_blob(const ages_writer* out, const Array<uint8_t>& blob)
{
    return out->write(out->user, blob.data(), blob.size());
}

bool read_points(const Units& units, const ages_cview& view, Array<Vec3f>& out)
{
    if (!out.resize(uint32_t(view.count))) return false;
    for (uint32_t i = 0; i < out.size(); ++i) out[i] = Vec3f(units.vec_in(view_get<ages_vec3>(view, i)));
    return true;
}
bool points_finite(const ages_cview& view)
{
    for (uint64_t i = 0; i < view.count; ++i)
        if (!finite_v(view_get<ages_vec3>(view, i))) return false;
    return true;
}

// ---- cooking (ANY) ------------------------------------------------------------

ages_result AGES_CALL api_convex_cook(ages_plugin_ctx* ctx, const ages_phys_convex_cook_desc* d, const ages_writer* out)
{
    if (!ctx || !d || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_PHYS_CONVEX_COOK_DESC_VERSION) return AGES_ERR_VERSION;
    if (!view_ok<ages_vec3>(d->points, AGES_PHYS_MAX_CONVEX_POINTS) || d->points.count < 4 || !finite_f(d->margin) ||
        !points_finite(d->points))
        return AGES_ERR_INVALID_ARG;
    const Context& c = ctx->context;
    Array<Vec3f> points(c.host, AGES_MEM_TEMP);
    if (!read_points(c.units, d->points, points)) return AGES_ERR_OUT_OF_MEMORY;
    Array<uint8_t> blob(c.host, AGES_MEM_TEMP);
    const Real margin = d->margin < 0 ? Real(-1) : c.units.length_in(d->margin);
    const ages_result r = asset_cook_convex(c.host.api(), points.data(), points.size(), margin, d->flags, blob);
    return r == AGES_OK ? write_blob(out, blob) : r;
}

ages_result AGES_CALL api_mesh_cook(ages_plugin_ctx* ctx, const ages_phys_mesh_cook_desc* d, const ages_writer* out)
{
    if (!ctx || !d || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_PHYS_MESH_COOK_DESC_VERSION) return AGES_ERR_VERSION;
    const uint64_t triangles = d->indices.count / 3;
    if (!view_ok<ages_vec3>(d->points, kMaxCookTriangles * 3) || d->points.count < 3 ||
        !view_ok<uint32_t>(d->indices, kMaxCookTriangles * 3) || !triangles || d->indices.count % 3 ||
        !view_ok<uint16_t>(d->face_materials, kMaxCookTriangles) ||
        (d->face_materials.count && d->face_materials.count != triangles) || !points_finite(d->points))
        return AGES_ERR_INVALID_ARG;
    const Context& c = ctx->context;
    Array<Vec3f> points(c.host, AGES_MEM_TEMP);
    Array<uint32_t> indices(c.host, AGES_MEM_TEMP);
    Array<uint16_t> materials(c.host, AGES_MEM_TEMP);
    if (!read_points(c.units, d->points, points) || !indices.resize(uint32_t(d->indices.count)) ||
        !materials.resize(uint32_t(d->face_materials.count)))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < indices.size(); ++i) {
        indices[i] = view_get<uint32_t>(d->indices, i);
        if (indices[i] >= points.size()) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < materials.size(); ++i) materials[i] = view_get<uint16_t>(d->face_materials, i);
    Array<uint8_t> blob(c.host, AGES_MEM_TEMP);
    const ages_result r =
        asset_cook_mesh(c.host.api(), points.data(), points.size(), indices.data(), indices.size(),
                        materials.empty() ? nullptr : materials.data(), d->flags, blob);
    return r == AGES_OK ? write_blob(out, blob) : r;
}

ages_result AGES_CALL api_heightfield_cook(ages_plugin_ctx* ctx, const ages_phys_heightfield_cook_desc* d,
                                           const ages_writer* out)
{
    if (!ctx || !d || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION) return AGES_ERR_VERSION;
    if (d->rows < 2 || d->rows > AGES_PHYS_MAX_HEIGHTFIELD_SIDE || d->cols < 2 ||
        d->cols > AGES_PHYS_MAX_HEIGHTFIELD_SIDE)
        return AGES_ERR_INVALID_ARG;
    const uint64_t samples = uint64_t(d->rows) * d->cols;
    const uint64_t cells = uint64_t(d->rows - 1) * (d->cols - 1);
    if (!view_ok<float>(d->heights, samples) || d->heights.count != samples ||
        !view_ok<uint8_t>(d->cell_materials, cells) ||
        (d->cell_materials.count && d->cell_materials.count != cells) || !finite_f(d->row_spacing) ||
        !finite_f(d->col_spacing) || !(d->row_spacing > 0) || !(d->col_spacing > 0))
        return AGES_ERR_INVALID_ARG;
    const Context& c = ctx->context;
    Array<float> heights(c.host, AGES_MEM_TEMP);
    Array<uint8_t> materials(c.host, AGES_MEM_TEMP);
    if (!heights.resize(uint32_t(samples)) || !materials.resize(uint32_t(d->cell_materials.count)))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < heights.size(); ++i) {
        const float h = view_get<float>(d->heights, i);
        if (!finite_f(h)) return AGES_ERR_INVALID_ARG;
        heights[i] = float(c.units.length_in(h));
    }
    for (uint32_t i = 0; i < materials.size(); ++i) materials[i] = view_get<uint8_t>(d->cell_materials, i);
    Array<uint8_t> blob(c.host, AGES_MEM_TEMP);
    const ages_result r = asset_cook_heightfield(
        c.host.api(), d->rows, d->cols, heights.data(), materials.empty() ? nullptr : materials.data(),
        c.units.length_in(d->row_spacing), c.units.length_in(d->col_spacing), c.forward, c.right, c.up, d->flags, blob);
    return r == AGES_OK ? write_blob(out, blob) : r;
}

// ---- registries -----------------------------------------------------------------

ages_result AGES_CALL api_geometry_register(ages_plugin_ctx* ctx, uint64_t id, const void* blob, uint64_t size,
                                            uint32_t flags)
{
    return ctx ? geometry_register(ctx->context, id, blob, size, flags) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL api_geometry_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? geometry_unregister(ctx->context, id) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_geometry_info(ages_plugin_ctx* ctx, uint64_t id, ages_phys_geometry_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYS_GEOMETRY_INFO_VERSION) return AGES_ERR_VERSION;
    const GeometryRecord* record = geometry_find(ctx->context, id);
    if (!record) return AGES_ERR_NOT_FOUND;
    const GeometryAsset& a = record->asset;
    const Units& units = ctx->context.units;
    ages_phys_geometry_info info = {};
    info.size = sizeof(info);
    info.version = AGES_PHYS_GEOMETRY_INFO_VERSION;
    info.kind = a.type == GeomType::Convex         ? AGES_PHYS_GEOM_CONVEX
                : a.type == GeomType::TriangleMesh ? AGES_PHYS_GEOM_MESH
                                                   : AGES_PHYS_GEOM_HEIGHTFIELD;
    info.vertex_count = a.vertex_count;
    info.face_count = a.face_count;
    info.margin = units.length_out(a.margin);
    info.bounds_min = units.vec_out(a.bounds.min);
    info.bounds_max = units.vec_out(a.bounds.max);
    info.volume = float(a.mass.volume * units.inv_k * units.inv_k * units.inv_k);
    info.mass = float(a.mass.mass * Real(1.e-6));   // 1 kg/m^3 instead of 1 kg/cm^3
    info.center_of_mass = units.vec_out(a.mass.center_of_mass);
    info.inertia = units.vec_k2_out(a.mass.inertia_tensor_diagonal * Real(1.e-6));
    info.inertia_rotation = Units::rot_out(a.mass.rotation_of_mass);
    info.content_hash = a.content_hash;
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL api_geometry_triangles(ages_plugin_ctx* ctx, uint64_t id, const ages_view* points,
                                             const ages_view* indices, uint32_t* out_point_count,
                                             uint32_t* out_index_count)
{
    if (!ctx || !out_point_count || !out_index_count) return AGES_ERR_INVALID_ARG;
    const Context& c = ctx->context;
    const GeometryRecord* record = geometry_find(c, id);
    if (!record) return AGES_ERR_NOT_FOUND;
    uint32_t point_count = 0, index_count = 0;
    ages_result r = asset_triangles(record->asset, nullptr, nullptr, &point_count, &index_count);
    if (r != AGES_OK) return r;
    *out_point_count = point_count;
    *out_index_count = index_count;
    if (!points || !indices || points->count < point_count || indices->count < index_count)
        return AGES_ERR_BUFFER_TOO_SMALL;
    if ((point_count && (!points->data || points->stride < sizeof(ages_vec3))) ||
        (index_count && (!indices->data || indices->stride < sizeof(uint32_t))))
        return AGES_ERR_INVALID_ARG;
    Array<Vec3f> p(c.host, AGES_MEM_TEMP);
    Array<uint32_t> ix(c.host, AGES_MEM_TEMP);
    if (!p.resize(point_count) || !ix.resize(index_count)) return AGES_ERR_OUT_OF_MEMORY;
    r = asset_triangles(record->asset, p.data(), ix.data(), &point_count, &index_count);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < point_count; ++i) view_put(*points, i, c.units.vec_out(Vec3(p[i])));
    for (uint32_t i = 0; i < index_count; ++i) view_put(*indices, i, ix[i]);
    return AGES_OK;
}

ages_result AGES_CALL api_material_set(ages_plugin_ctx* ctx, uint64_t id, const ages_phys_material* m)
{
    return ctx && m ? material_set(ctx->context, id, *m) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL api_material_remove(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? material_remove(ctx->context, id) : AGES_ERR_INVALID_ARG;
}

// ---- worlds ---------------------------------------------------------------------

ages_result AGES_CALL api_world_create(ages_plugin_ctx* ctx, const ages_phys_world_desc* desc, ages_phys_world* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Context& c = ctx->context;
    WorldConfig config;
    const ages_result r = world_config_from_desc(c, *desc, config);
    if (r != AGES_OK) return r;
    if (c.world_pool.size() >= AGES_PHYS_MAX_WORLDS) return AGES_ERR_STATE;
    World* world = world_new(c);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = c.world_pool.alloc();
    if (!id || (c.world_pool.slot_count() > c.worlds.size() && !c.worlds.resize(c.world_pool.slot_count()))) {
        if (id) c.world_pool.free(id);
        world_delete(world);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    world->id = id;
    world->config = config;
    c.worlds[HandlePool::index(id)] = world;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_world_destroy(ages_plugin_ctx* ctx, ages_phys_world w)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    Context& c = ctx->context;
    char_query_world_destroyed(*c.char_queries, *world);
    world_delete(world);
    c.worlds[HandlePool::index(w.id)] = nullptr;
    c.world_pool.free(w.id);
    return AGES_OK;
}

ages_result AGES_CALL api_world_set_desc(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_world_desc* desc)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!desc) return AGES_ERR_INVALID_ARG;
    WorldConfig config;
    const ages_result r = world_config_from_desc(ctx->context, *desc, config);
    if (r != AGES_OK) return r;
    const bool cull_changed = config.cull_distance != world->config.cull_distance;
    world->config = config;
    for (uint32_t i = 0; i < world->bodies.size(); ++i) {
        const uint32_t slot = world->bodies.index_at(i);
        world->wake(slot);
        if (cull_changed) {
            body_update_bounds(*world, slot, 0);
            body_sync_partition(*world, slot);
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL api_world_shift_origin(ages_plugin_ctx* ctx, ages_phys_world w, const ages_vec3* offset)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!offset || !finite_v(*offset)) return AGES_ERR_INVALID_ARG;
    const Vec3 d = ctx->context.units.vec_in(*offset);
    for (uint32_t i = 0; i < world->bodies.size(); ++i) {
        const uint32_t slot = world->bodies.index_at(i);
        BodyMotion& m = world->body_motion[slot];
        m.x -= d;
        m.p -= d;
        m.target_x -= d;
        body_update_bounds(*world, slot, 0);
        body_sync_partition(*world, slot);
    }
    joints_shift_origin(*world->joints, d);
    collision_shift_origin(*world, d);
    return AGES_OK;
}

ages_result AGES_CALL api_world_step(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_step_desc* desc)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_PHYS_STEP_DESC_VERSION) return AGES_ERR_VERSION;
    if (!finite_f(desc->dt) || !(desc->dt > 0) || desc->dt > 1.0f || desc->substeps < 1 ||
        desc->substeps > AGES_PHYS_MAX_SUBSTEPS || desc->flags)
        return AGES_ERR_INVALID_ARG;
    return evolution_step(*world, Real(desc->dt), desc->substeps);
}

ages_result AGES_CALL api_world_stats(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_stats* out)
{
    const World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYS_STATS_VERSION) return AGES_ERR_VERSION;
    ages_phys_stats s = world->stats;
    s.size = sizeof(s);
    s.version = AGES_PHYS_STATS_VERSION;
    s.bodies_static = s.bodies_kinematic = s.bodies_dynamic = s.bodies_awake = 0;
    for (uint32_t i = 0; i < world->bodies.size(); ++i) {
        const uint32_t slot = world->bodies.index_at(i);
        const int32_t type = world->body_config[slot].type;
        s.bodies_static += type == AGES_PHYS_BODY_STATIC;
        s.bodies_kinematic += type == AGES_PHYS_BODY_KINEMATIC;
        s.bodies_dynamic += type == AGES_PHYS_BODY_DYNAMIC;
        s.bodies_awake += world->is_awake(slot);
    }
    s.joints = joints_count(*world->joints);
    *out = s;
    return AGES_OK;
}

// ---- joints (Track C) -------------------------------------------------------------

ages_result AGES_CALL api_joint_create(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_joint_desc* desc,
                                       ages_phys_joint* out)
{
    World* world = api_world(ctx, w);
    return world ? joints_create(*world->joints, *world, desc, out) : AGES_ERR_INVALID_HANDLE;
}
ages_result AGES_CALL api_joint_destroy(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_joint joint)
{
    World* world = api_world(ctx, w);
    return world ? joints_destroy(*world->joints, *world, joint) : AGES_ERR_INVALID_HANDLE;
}
ages_result AGES_CALL api_joint_set(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_joint joint,
                                    const ages_phys_joint_desc* desc)
{
    World* world = api_world(ctx, w);
    return world ? joints_set(*world->joints, *world, joint, desc) : AGES_ERR_INVALID_HANDLE;
}
ages_result AGES_CALL api_joints_set_targets(ages_plugin_ctx* ctx, ages_phys_world w,
                                             const ages_phys_joint_target* targets, uint32_t count)
{
    World* world = api_world(ctx, w);
    return world ? joints_set_targets(*world->joints, *world, targets, count) : AGES_ERR_INVALID_HANDLE;
}
ages_result AGES_CALL api_joints_get_state(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_joint* joints,
                                           uint32_t count, ages_phys_joint_state* out)
{
    const World* world = api_world(ctx, w);
    return world ? joints_get_state(*world->joints, *world, joints, count, out) : AGES_ERR_INVALID_HANDLE;
}

// ---- queries (Track C) --------------------------------------------------------------

ages_result AGES_CALL api_query_range(ages_plugin_ctx* ctx, const ages_phys_query_batch* batch, uint32_t begin,
                                      uint32_t end)
{
    if (!ctx || !batch) return AGES_ERR_INVALID_ARG;
    const World* world = api_world(ctx, batch->world);
    return world ? query_range(*world, batch, begin, end) : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL api_char_query_provider(ages_plugin_ctx* ctx, ages_phys_world w,
                                              const ages_phys_char_query_config* config, ages_phys_char_provider* out)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    return char_query_provider(*ctx->context.char_queries, *world, w, config, out);
}

// ---- events, contacts, debug ------------------------------------------------------------

ages_result AGES_CALL api_events_drain(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_event* out, uint32_t capacity,
                                       uint32_t* out_count, uint32_t* out_remaining)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || !out_remaining || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Units& units = ctx->context.units;
    uint32_t n = world->events.size() - world->event_head;
    if (n > capacity) n = capacity;
    for (uint32_t i = 0; i < n; ++i) {
        ages_phys_event e = world->events[world->event_head + i];
        e.position = units.vec_out(Vec3(e.position.x, e.position.y, e.position.z));
        e.impulse = units.length_out(e.impulse);
        out[i] = e;
    }
    world->event_head += n;
    if (world->event_head == world->events.size()) {
        world->events.clear();
        world->event_head = 0;
    }
    *out_count = n;
    *out_remaining = world->events.size() - world->event_head;
    return AGES_OK;
}

ages_result AGES_CALL api_contacts_get(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_contact* out,
                                       uint32_t capacity, uint32_t* out_count)
{
    const World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const uint64_t total = collision_contacts(*world, nullptr, 0);
    *out_count = uint32_t(total);
    if (total > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    collision_contacts(*world, out, capacity);
    const Units& units = ctx->context.units;
    for (uint32_t i = 0; i < uint32_t(total); ++i) {
        ages_phys_contact& c = out[i];
        c.position = units.vec_out(Vec3(c.position.x, c.position.y, c.position.z));
        c.separation = units.length_out(c.separation);
        c.impulse = units.length_out(c.impulse);
    }
    return AGES_OK;
}

ages_result AGES_CALL api_debug_snapshot(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_debug_request* req)
{
    const World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!req || req->size < sizeof(*req)) return AGES_ERR_INVALID_ARG;
    if (req->version != AGES_PHYS_DEBUG_REQUEST_VERSION) return AGES_ERR_VERSION;
    const struct {
        const ages_view* view;
        uint64_t element;
    } views[] = {{&req->points, sizeof(ages_phys_debug_point)},
                 {&req->bodies, sizeof(ages_phys_debug_body)},
                 {&req->joints, sizeof(ages_phys_debug_joint)}};
    for (const auto& v : views)
        if (v.view->count && (!v.view->data || v.view->stride < v.element)) return AGES_ERR_INVALID_ARG;

    const Units& units = ctx->context.units;
    req->point_count = collision_debug_points(*world, static_cast<ages_phys_debug_point*>(req->points.data),
                                              req->points.count, req->points.stride);
    const uint64_t points = req->point_count < req->points.count ? req->point_count : req->points.count;
    for (uint64_t i = 0; i < points; ++i) {
        uint8_t* at = static_cast<uint8_t*>(req->points.data) + i * req->points.stride;
        ages_phys_debug_point p;
        memcpy(&p, at, sizeof(p));
        p.position = units.vec_out(Vec3(p.position.x, p.position.y, p.position.z));
        p.separation = units.length_out(p.separation);
        p.impulse = units.length_out(p.impulse);
        memcpy(at, &p, sizeof(p));
    }

    req->body_count = world->bodies.size();
    const uint64_t bodies = req->body_count < req->bodies.count ? req->body_count : req->bodies.count;
    for (uint32_t i = 0; i < uint32_t(bodies); ++i) {
        const uint32_t slot = world->bodies.index_at(i);
        const uint32_t bits = world->body_status[slot].bits;
        ages_phys_debug_body b = {};
        b.body = world->handle_of(slot);
        b.island = world->body_step[slot].island;
        b.state = ((bits & kBodyAsleep) ? AGES_PHYS_STATE_SLEEPING : 0) |
                  ((bits & kBodyDisabled) ? AGES_PHYS_STATE_DISABLED : 0) |
                  ((bits & kBodyMoved) ? AGES_PHYS_STATE_MOVED : 0);
        b.bounds_min = units.vec_out(world->body_bounds[slot].min);
        b.bounds_max = units.vec_out(world->body_bounds[slot].max);
        view_put(req->bodies, i, b);
    }
    req->joint_count = joints_debug(*world->joints, *world, &req->joints);
    return AGES_OK;
}

}  // namespace

const ages_phys_api kPhysApi = {
    uint32_t(sizeof(ages_phys_api)), AGES_PHYS_API_MINOR,
    api_convex_cook,        api_mesh_cook,            api_heightfield_cook,
    api_geometry_register,  api_geometry_unregister,  api_geometry_info,
    api_geometry_triangles, api_material_set,         api_material_remove,
    api_world_create,       api_world_destroy,        api_world_set_desc,
    api_world_shift_origin, api_world_step,           api_world_stats,
    api_bodies_create,      api_bodies_destroy,       api_body_set_shapes,
    api_body_set_shape_filter, api_bodies_apply,      api_collision_ignore,
    api_bodies_get_state,   api_world_get_moved,      api_body_info,
    api_joint_create,       api_joint_destroy,        api_joint_set,
    api_joints_set_targets, api_joints_get_state,     api_query_range,
    api_events_drain,       api_contacts_get,         api_debug_snapshot,
    api_char_query_provider,
};

}  // namespace phys
}  // namespace ages
