// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save and load (DESIGN section 7): CINS (what the host gave each instance)
// and CSIM (its simulation), plus the optional CRUN (runtime pins and tears, API
// minor 1; a library without it skips the chunk). Constraints, masses and colours are rebuilt from the
// registered asset and the config.
#include <string.h>

#include "ages/core/blob.hpp"

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint32_t kInstancesTag = AGES_FOURCC('C', 'I', 'N', 'S');
constexpr uint32_t kSimTag = AGES_FOURCC('C', 'S', 'I', 'M');
constexpr uint32_t kRuntimeTag = AGES_FOURCC('C', 'R', 'U', 'N');

struct PinRecord {      // no padding
    ages_cloth_pin desc;
    Vec3 previous, force;
    Real peak;
    uint32_t state, broken;
};
static_assert(sizeof(PinRecord) == 40 + 2 * 12 + 12, "PinRecord has padding");

struct RuntimeHead {    // no padding
    uint32_t pin_count;
    float stretch_limit;
    uint32_t max_per_step;
    uint32_t triangle_count;   // torn-triangle mask length (0 = no tearing state)
    uint32_t tear_count;
    uint32_t reserved;
};
static_assert(sizeof(RuntimeHead) == 24, "RuntimeHead has padding");
constexpr uint32_t kChunkVersion = 1;

struct InstanceHead {   // no padding: it goes into the blob
    uint64_t asset_id;
    uint64_t content_hash;
    uint64_t user;
    uint32_t bone_count, map_count, collider_count, plane_count, point_count;
    uint32_t lod, flags, enabled, lod_changed;
    float teleport_distance, teleport_rotation;
    uint32_t disabled_steps;
};
static_assert(sizeof(InstanceHead) == 72, "InstanceHead has padding");

struct SimHead {        // no padding
    double time;
    RigidTransform3 reference_transform, component_to_world;
    Vec3 local_space_location, applied_velocity, applied_angular_velocity;
    AABB3 bounds;
    Real smoothed_dt;
    uint32_t particle_count, has_state, reset_requested, state_flags;
    int32_t iterations_used, substeps_used;
    uint32_t reserved[2];
};
static_assert(sizeof(SimHead) == 8 + 2 * 40 + 3 * 12 + 24 + 9 * 4, "SimHead has padding");

template <class T>
bool put_array(BlobWriter& w, const Array<T>& a, uint32_t count)
{
    return !count || w.write(a.data(), uint64_t(count) * sizeof(T));
}

ages_result write_instance(BlobWriter& w, const ages_plugin_ctx& ctx, const InstanceRecord& rec)
{
    const AssetEntry* asset = ctx.find_asset(rec.asset_id);
    if (!asset) return AGES_ERR_STATE;
    InstanceHead h = {};
    h.asset_id = rec.asset_id;
    h.content_hash = asset->asset.header->content_hash;
    h.user = rec.user;
    h.bone_count = rec.bone_count;
    h.map_count = rec.bone_map.size();
    h.collider_count = rec.colliders.size();
    h.plane_count = rec.planes.size();
    h.point_count = rec.points.size();
    h.lod = rec.lod;
    h.flags = rec.flags;
    h.enabled = rec.enabled;
    h.lod_changed = rec.lod_changed;
    h.disabled_steps = rec.disabled_steps;
    h.teleport_distance = rec.teleport_distance;
    h.teleport_rotation = rec.teleport_rotation;
    w.put(h);
    w.put(rec.config);
    put_array(w, rec.bone_map, h.map_count);
    for (uint32_t i = 0; i < h.collider_count; ++i) {
        ages_cloth_collider c = rec.colliders[i];
        c.planes = nullptr;   // re-pointed at load
        c.points = nullptr;
        w.put(c);
    }
    put_array(w, rec.planes, h.plane_count);
    put_array(w, rec.points, h.point_count);
    return AGES_OK;
}

ages_result write_sim(BlobWriter& w, Host host, const InstanceRecord& rec)
{
    const Instance& s = rec.sim;
    SimHead h = {};
    h.time = s.time;
    h.reference_transform = s.reference_transform;
    h.component_to_world = s.component_to_world;
    h.local_space_location = s.local_space_location;
    h.applied_velocity = s.applied_velocity;
    h.applied_angular_velocity = s.applied_angular_velocity;
    h.bounds = s.bounds;
    h.smoothed_dt = s.smoothed_dt;
    h.particle_count = uint32_t(s.particle_count());
    h.has_state = s.has_state;
    h.reset_requested = s.reset_requested;
    h.state_flags = s.state_flags;
    h.iterations_used = s.iterations_used;
    h.substeps_used = s.substeps_used;
    w.put(h);
    put_array(w, s.x, h.particle_count);
    put_array(w, s.v, h.particle_count);
    put_array(w, s.normals, h.particle_count);
    put_array(w, s.animation_positions, h.particle_count);
    put_array(w, s.animation_normals, h.particle_count);

    const uint64_t size = rec.collision ? collision_state_size(*rec.collision) : 0;
    if (size > (1u << 26)) return AGES_ERR_STATE;
    Array<uint8_t> bytes(host, AGES_MEM_TEMP);
    if (!bytes.resize(uint32_t(size))) return AGES_ERR_OUT_OF_MEMORY;
    w.put(size);
    if (size) {
        collision_state_write(*rec.collision, bytes.data());
        w.write(bytes.data(), size);
    }
    return AGES_OK;
}

void write_runtime(BlobWriter& w, const InstanceRecord& rec)
{
    const Runtime& rt = rec.runtime;
    RuntimeHead h = {};
    h.pin_count = rt.pins.size();
    h.stretch_limit = float(rt.stretch_limit);
    h.max_per_step = rt.max_per_step;
    h.triangle_count = rt.torn_tris.size();
    h.tear_count = rt.tears.size();
    w.put(h);
    for (uint32_t i = 0; i < h.pin_count; ++i) {
        const RuntimePin& pin = rt.pins[i];
        PinRecord p = {};
        p.desc = pin.desc;
        p.previous = pin.previous;
        p.force = pin.force;
        p.peak = pin.peak;
        p.state = pin.state;
        p.broken = pin.broken;
        w.put(p);
    }
    put_array(w, rt.tears, h.tear_count);
}

#define READ_OR_RETURN(expr)               \
    do {                                   \
        const ages_result rr = (expr);     \
        if (rr != AGES_OK) return rr;      \
    } while (0)

// Fills `rec` (already in the context) from the CINS cursor.
ages_result read_instance(ages_plugin_ctx& ctx, BlobReader& r, InstanceRecord& rec)
{
    InstanceHead h;
    READ_OR_RETURN(r.get(&h));
    ages_cloth_config raw;
    READ_OR_RETURN(r.get(&raw));
    if (validate_config(&raw, &rec.config) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    AssetEntry* asset = ctx.find_asset(h.asset_id);
    if (!asset || asset->kind != AGES_CLOTH_BLOB_ASSET) return AGES_ERR_NOT_FOUND;
    if (asset->asset.header->content_hash != h.content_hash) return AGES_CLOTH_ERR_ASSET_MISMATCH;
    if (h.lod >= uint32_t(asset->asset.lod_count) || h.bone_count == 0 || h.bone_count > AGES_CLOTH_MAX_BONES
        || h.map_count != uint32_t(asset->asset.bone_names.count) || h.collider_count > AGES_CLOTH_MAX_COLLIDERS
        || h.plane_count > (1u << 24) || h.point_count > (1u << 24))
        return AGES_ERR_CORRUPT_DATA;
    rec.asset_id = h.asset_id;
    rec.user = h.user;
    rec.bone_count = h.bone_count;
    rec.lod = h.lod;
    rec.flags = h.flags;
    rec.enabled = h.enabled ? 1u : 0u;
    rec.lod_changed = h.lod_changed ? 1u : 0u;
    rec.disabled_steps = h.disabled_steps > 2 ? 2u : h.disabled_steps;
    rec.teleport_distance = h.teleport_distance;
    rec.teleport_rotation = h.teleport_rotation;
    READ_OR_RETURN(r.read_array(&rec.bone_map, h.map_count));
    for (uint32_t i = 0; i < h.map_count; ++i)
        if (rec.bone_map[i] >= h.bone_count) return AGES_ERR_CORRUPT_DATA;
    READ_OR_RETURN(r.read_array(&rec.colliders, h.collider_count));
    READ_OR_RETURN(r.read_array(&rec.planes, h.plane_count));
    READ_OR_RETURN(r.read_array(&rec.points, h.point_count));
    uint32_t plane_at = 0, point_at = 0;
    for (uint32_t i = 0; i < h.collider_count; ++i) {
        ages_cloth_collider& c = rec.colliders[i];
        c.planes = nullptr;
        c.points = nullptr;
        if (c.type == AGES_CLOTH_COLLIDER_CONVEX) {
            if (c.plane_count > h.plane_count - plane_at || c.point_count > h.point_count - point_at)
                return AGES_ERR_CORRUPT_DATA;
            if (c.plane_count) c.planes = rec.planes.data() + plane_at;
            if (c.point_count) c.points = rec.points.data() + point_at;
            plane_at += c.plane_count;
            point_at += c.point_count;
        }
        if (validate_collider(c, h.bone_count, false) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    }
    READ_OR_RETURN(create_collision(ctx, rec, *asset));
    READ_OR_RETURN(setup_sim(ctx.units, rec, *asset));
    ++asset->users;
    return AGES_OK;
}

ages_result read_sim(BlobReader& r, Host host, InstanceRecord& rec)
{
    SimHead h;
    READ_OR_RETURN(r.get(&h));
    Instance& s = rec.sim;
    if (h.particle_count != uint32_t(s.particle_count())) return AGES_ERR_CORRUPT_DATA;
    s.time = h.time;
    s.reference_transform = h.reference_transform;
    s.component_to_world = h.component_to_world;
    s.local_space_location = h.local_space_location;
    s.applied_velocity = h.applied_velocity;
    s.applied_angular_velocity = h.applied_angular_velocity;
    s.bounds = h.bounds;
    s.smoothed_dt = h.smoothed_dt;
    s.has_state = h.has_state ? 1u : 0u;
    s.reset_requested = h.reset_requested ? 1u : 0u;
    s.state_flags = h.state_flags;
    s.iterations_used = h.iterations_used;
    s.substeps_used = h.substeps_used;
    READ_OR_RETURN(r.read_array(&s.x, h.particle_count));
    READ_OR_RETURN(r.read_array(&s.v, h.particle_count));
    READ_OR_RETURN(r.read_array(&s.normals, h.particle_count));
    READ_OR_RETURN(r.read_array(&s.animation_positions, h.particle_count));
    READ_OR_RETURN(r.read_array(&s.animation_normals, h.particle_count));
    for (uint32_t i = 0; i < h.particle_count; ++i) s.p_inv_m[i].p = s.x[i];

    uint64_t size = 0;
    READ_OR_RETURN(r.get(&size));
    if (size > r.remaining()) return AGES_ERR_CORRUPT_DATA;
    Array<uint8_t> bytes(host, AGES_MEM_TEMP);
    if (size) {
        READ_OR_RETURN(r.read_array(&bytes, uint32_t(size)));
        if (!rec.collision) return AGES_ERR_CORRUPT_DATA;
        READ_OR_RETURN(collision_state_read(*rec.collision, bytes.data(), size));
    }
    return AGES_OK;
}

ages_result read_runtime(const Units& u, BlobReader& r, InstanceRecord& rec)
{
    RuntimeHead h;
    READ_OR_RETURN(r.get(&h));
    Runtime& rt = rec.runtime;
    Instance& sim = rec.sim;
    const uint32_t particles = uint32_t(sim.particle_count());
    const uint32_t triangles = uint32_t(sim.lod->mesh.elements.count);
    if (h.pin_count > AGES_CLOTH_MAX_PINS || h.max_per_step == 0 || h.max_per_step > AGES_CLOTH_MAX_TEARS_PER_STEP
        || !__builtin_isfinite(h.stretch_limit) || (h.stretch_limit != 0.f && !(h.stretch_limit > 1.f))
        || (h.triangle_count != 0 && h.triangle_count != triangles) || h.tear_count > triangles
        || (h.tear_count && !h.triangle_count))
        return AGES_ERR_CORRUPT_DATA;
    if (!rt.pins.resize(h.pin_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < h.pin_count; ++i) {
        PinRecord p;
        READ_OR_RETURN(r.get(&p));
        if (check_pin_desc(p.desc, particles) != AGES_OK || !finite3(u.vec_out(p.previous)) || !finite3(u.vec_out(p.force)))
            return AGES_ERR_CORRUPT_DATA;
        RuntimePin& pin = rt.pins[i];
        memset(static_cast<void*>(&pin), 0, sizeof pin);
        pin_from_desc(u, pin, p.desc);
        pin.previous = p.previous;
        pin.force = p.force;
        pin.peak = p.peak;
        pin.broken = p.broken ? 1u : 0u;
    }
    rt.stretch_limit = Real(h.stretch_limit);
    rt.max_per_step = h.max_per_step;
    READ_OR_RETURN(r.read_array(&rt.tears, h.tear_count));
    if (h.triangle_count) {
        rt.torn_tris.clear();
        if (!rt.torn_tris.resize(triangles)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < h.tear_count; ++i) {
            const ages_cloth_tear& t = rt.tears[i];
            if (t.a >= particles || t.b >= particles) return AGES_ERR_CORRUPT_DATA;
            for (int k = 0; k < 2; ++k) {
                if (t.triangles[k] == AGES_CLOTH_INDEX_NONE) continue;
                if (t.triangles[k] >= triangles) return AGES_ERR_CORRUPT_DATA;
                rt.torn_tris[t.triangles[k]] = 1;
            }
        }
        rt.torn_any = h.tear_count ? 1u : 0u;
    }
    runtime_refresh_pins(rt, sim);   // a pin that broke on the last step reads as released
    if ((rt.stretch_limit > 0 || rt.torn_tris.size()) && !runtime_prepare_tearing(rt, sim, true))
        return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx& ctx, BlobReader& r)
{
    ages_state_chunk chunk;
    bool have_instances = false, have_sim = false;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == kInstancesTag) {
            if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
            if (have_instances) return AGES_ERR_CORRUPT_DATA;
            READ_OR_RETURN(ctx.pool.load(r));
            if (!ctx.instances.resize(ctx.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < ctx.instances.size(); ++i) ctx.instances[i] = nullptr;
            for (uint32_t i = 0; i < ctx.pool.size(); ++i) {
                InstanceRecord* rec = ctx.host.create<InstanceRecord>(ctx.host);
                if (!rec) return AGES_ERR_OUT_OF_MEMORY;
                ctx.instances[ctx.pool.index_at(i)] = rec;
                READ_OR_RETURN(read_instance(ctx, r, *rec));
            }
            have_instances = true;
        } else if (chunk.tag == kSimTag) {
            if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
            if (!have_instances || have_sim) return AGES_ERR_CORRUPT_DATA;
            for (uint32_t i = 0; i < ctx.pool.size(); ++i)
                READ_OR_RETURN(read_sim(r, ctx.host, *ctx.instances[ctx.pool.index_at(i)]));
            have_sim = true;
        } else if (chunk.tag == kRuntimeTag && chunk.version == kChunkVersion) {
            if (!have_sim) return AGES_ERR_CORRUPT_DATA;
            for (uint32_t i = 0; i < ctx.pool.size(); ++i)
                READ_OR_RETURN(read_runtime(ctx.units, r, *ctx.instances[ctx.pool.index_at(i)]));
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_VERSION;
        }
    }
    return have_instances && have_sim ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL api_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "cloth", AGES_CLOTH_STATE_SCHEMA);
    w.begin_chunk(kInstancesTag, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(w);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        READ_OR_RETURN(write_instance(w, *ctx, *ctx->instances[ctx->pool.index_at(i)]));
    w.end_chunk();
    w.begin_chunk(kSimTag, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        READ_OR_RETURN(write_sim(w, ctx->host, *ctx->instances[ctx->pool.index_at(i)]));
    w.end_chunk();
    w.begin_chunk(kRuntimeTag, kChunkVersion, 0);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) write_runtime(w, *ctx->instances[ctx->pool.index_at(i)]);
    w.end_chunk();
    return w.finish(out);   // writer errors are sticky and reported here
}

// Replaces every instance. On failure the context is left with no instances.
ages_result AGES_CALL api_state_load(ages_plugin_ctx* ctx, const void* data, uint64_t size)
{
    if (!ctx || !data) return AGES_ERR_INVALID_ARG;
    BlobReader r;
    ages_result result = r.open(data, size, "cloth");
    if (result != AGES_OK) return result;
    if (r.schema() != AGES_CLOTH_STATE_SCHEMA) return AGES_ERR_VERSION;
    context_clear(*ctx);
    result = load_all(*ctx, r);
    if (result != AGES_OK) context_clear(*ctx);
    return result;
}

}  // namespace cloth
}  // namespace ages
