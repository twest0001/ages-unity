// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Geometry and material registries. They belong to the context, not to a world,
// and are not part of the state blob: the host registers them again before
// state_load.
#include <math.h>
#include <string.h>

#include "solver_api.hpp"
#include "validate.hpp"
#include "world.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint64_t kBlobAlign = 16;

Material default_material(const Units& units)
{
    Material m = {};
    m.host.size = sizeof(ages_phys_material);
    m.host.version = AGES_PHYS_MATERIAL_VERSION;
    m.host.friction = 0.5f;
    m.host.static_friction = 0;
    m.host.restitution = 0.1f;
    m.host.density = 1000.0f;
    m.host.sleep_linear_threshold = -1;
    m.host.sleep_angular_threshold = -1;
    m.host.sleep_counter_threshold = -1;
    m.friction = Real(0.5);
    m.static_friction = 0;
    m.restitution = Real(0.1);
    m.density = Units::density_in(1000.0f);
    m.sleep_linear = 1;    // cm/s
    m.sleep_angular = 1;   // rad/s
    m.sleep_counter = 20;
    (void)units;
    return m;
}

bool material_valid(const ages_phys_material& m)
{
    const float values[] = {m.friction,    m.static_friction,        m.restitution,
                            m.density,     m.linear_drag,            m.angular_drag,
                            m.sleep_linear_threshold, m.sleep_angular_threshold, m.base_friction_impulse};
    for (float v : values)
        if (!finite_f(v)) return false;
    if (m.friction < 0 || m.static_friction < 0 || m.restitution < 0 || m.restitution > 1) return false;
    if (!(m.density > 0) || m.linear_drag < 0 || m.angular_drag < 0 || m.base_friction_impulse < 0) return false;
    if (m.friction_combine < AGES_PHYS_COMBINE_AVERAGE || m.friction_combine > AGES_PHYS_COMBINE_MAX) return false;
    if (m.restitution_combine < AGES_PHYS_COMBINE_AVERAGE || m.restitution_combine > AGES_PHYS_COMBINE_MAX) return false;
    return true;
}

// Mass properties depend on density, drag and sleep thresholds.
void refresh_bodies_using(Context& ctx, uint64_t material_id)
{
    for (uint32_t w = 0; w < ctx.world_pool.size(); ++w) {
        World& world = *ctx.worlds[ctx.world_pool.index_at(w)];
        for (uint32_t i = 0; i < world.bodies.size(); ++i) {
            const uint32_t slot = world.bodies.index_at(i);
            const BodyConfig& body = world.body_config[slot];
            for (uint32_t s = 0; s < body.shape_count; ++s) {
                if (body.shapes[s].def.material_id == material_id) {
                    body_update_mass(world, slot);
                    break;
                }
            }
        }
    }
}

}  // namespace

const Material& Context::material_of(const Shape& shape, int32_t face_index) const
{
    uint64_t id = shape.def.material_id;
    if (face_index >= 0 && shape.def.face_material_count) {
        const int32_t m = geom_face_material(shape.geom, face_index);
        if (m >= 0 && uint32_t(m) < shape.def.face_material_count) id = shape.face_materials[m];
    }
    uint32_t index = 0;
    if (id && material_index.find(id, &index)) return materials[index];
    return materials[0];
}

void context_init_materials(Context& ctx)
{
    if (ctx.materials.empty()) ctx.materials.push(default_material(ctx.units));
}

ages_result material_set(Context& ctx, uint64_t id, const ages_phys_material& m)
{
    if (!id || m.size < sizeof(ages_phys_material)) return AGES_ERR_INVALID_ARG;
    if (m.version != AGES_PHYS_MATERIAL_VERSION) return AGES_ERR_VERSION;
    if (!material_valid(m)) return AGES_ERR_INVALID_ARG;

    const Units& units = ctx.units;
    Material out = {};
    out.host = m;
    out.friction = m.friction;
    out.static_friction = m.static_friction;
    out.restitution = m.restitution;
    out.density = Units::density_in(m.density);
    out.linear_drag = m.linear_drag;
    out.angular_drag = m.angular_drag;
    out.sleep_linear = m.sleep_linear_threshold < 0 ? Real(1) : units.length_in(m.sleep_linear_threshold);
    out.sleep_angular = m.sleep_angular_threshold < 0 ? Real(1) : Real(m.sleep_angular_threshold);
    out.sleep_counter = m.sleep_counter_threshold < 0 ? 20 : m.sleep_counter_threshold;
    out.base_friction_impulse = units.length_in(m.base_friction_impulse);
    out.friction_combine = m.friction_combine;
    out.restitution_combine = m.restitution_combine;
    out.surface_type = m.surface_type;

    uint32_t index = 0;
    if (ctx.material_index.find(id, &index)) {
        ctx.materials[index] = out;
    } else {
        if (!ctx.free_materials.empty()) {
            index = ctx.free_materials.back();
            ctx.materials[index] = out;
        } else {
            index = ctx.materials.size();
            if (!ctx.materials.push(out)) return AGES_ERR_OUT_OF_MEMORY;
        }
        if (!ctx.material_index.set(id, index)) return AGES_ERR_OUT_OF_MEMORY;
        if (!ctx.free_materials.empty() && ctx.free_materials.back() == index) ctx.free_materials.pop();
    }
    refresh_bodies_using(ctx, id);
    return AGES_OK;
}

ages_result material_remove(Context& ctx, uint64_t id)
{
    uint32_t index = 0;
    if (!ctx.material_index.find(id, &index)) return AGES_ERR_NOT_FOUND;
    if (!ctx.free_materials.push(index)) return AGES_ERR_OUT_OF_MEMORY;
    ctx.material_index.erase(id);
    refresh_bodies_using(ctx, id);
    return AGES_OK;
}

GeometryRecord* geometry_find(const Context& ctx, uint64_t id)
{
    uint32_t index = 0;
    if (!id || !ctx.geometry_index.find(id, &index)) return nullptr;
    return ctx.geometries[index];
}

ages_result geometry_register(Context& ctx, uint64_t id, const void* blob, uint64_t size, uint32_t flags)
{
    if (!id || !blob || !size || (flags & ~uint32_t(AGES_PHYS_REG_RETAIN))) return AGES_ERR_INVALID_ARG;
    if (geometry_find(ctx, id)) return AGES_ERR_STATE;
    const bool retain = (flags & AGES_PHYS_REG_RETAIN) != 0;
    if (retain && (reinterpret_cast<uintptr_t>(blob) & (kBlobAlign - 1))) return AGES_ERR_INVALID_ARG;
    if (size > (uint64_t(1) << 31)) return AGES_ERR_INVALID_ARG;

    uint32_t index = 0;
    while (index < ctx.geometries.size() && ctx.geometries[index]) ++index;
    if (index == ctx.geometries.size() && !ctx.geometries.push(nullptr)) return AGES_ERR_OUT_OF_MEMORY;

    GeometryRecord* record = ctx.host.create<GeometryRecord>();
    if (!record) return AGES_ERR_OUT_OF_MEMORY;
    *record = GeometryRecord{};
    record->id = id;
    record->blob_size = size;
    const void* data = blob;
    if (!retain) {
        record->owned = static_cast<uint8_t*>(ctx.host.alloc_bytes(size, kBlobAlign, AGES_MEM_ASSET));
        if (!record->owned) {
            ctx.host.destroy(record);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(record->owned, blob, size_t(size));
        data = record->owned;
    }
    ages_result r = asset_open(ctx.host.api(), data, size, record->asset);
    if (r == AGES_OK && !ctx.geometry_index.set(id, index)) {
        asset_close(ctx.host.api(), record->asset);
        r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_OK) {
        ctx.host.free(record->owned);
        ctx.host.destroy(record);
        return r;
    }
    ctx.geometries[index] = record;
    return AGES_OK;
}

static void geometry_destroy(Context& ctx, GeometryRecord* record)
{
    asset_close(ctx.host.api(), record->asset);
    ctx.host.free(record->owned);
    ctx.host.destroy(record);
}

ages_result geometry_unregister(Context& ctx, uint64_t id)
{
    uint32_t index = 0;
    if (!id || !ctx.geometry_index.find(id, &index)) return AGES_ERR_NOT_FOUND;
    GeometryRecord* record = ctx.geometries[index];
    if (record->use_count) return AGES_ERR_STATE;
    geometry_destroy(ctx, record);
    ctx.geometries[index] = nullptr;
    ctx.geometry_index.erase(id);
    return AGES_OK;
}

void geometry_release_all(Context& ctx)
{
    for (uint32_t i = 0; i < ctx.geometries.size(); ++i)
        if (ctx.geometries[i]) geometry_destroy(ctx, ctx.geometries[i]);
    ctx.geometries.clear();
    ctx.geometry_index.clear();
}

}  // namespace phys
}  // namespace ages
