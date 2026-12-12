// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Effect blobs. They are untrusted: everything the kernel relies on
// (vfx_kernel.h) is checked here, once, on a private copy.
#include "vfx_internal.hpp"

namespace ages {
namespace vfx {
namespace {

// Lower bound in the id-sorted array.
uint32_t effect_slot(const ages_plugin_ctx* ctx, uint32_t id)
{
    uint32_t lo = 0, hi = ctx->effects.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ctx->effects[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool pairs_ordered(const float* lo, const float* hi, int n)
{
    for (int i = 0; i < n; ++i)
        if (!(lo[i] <= hi[i])) return false;
    return true;
}

bool nonzero3(const float v[3])
{
    return double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2] > 1e-12;
}

// The floats in [begin, end) byte offsets of `d`.
bool finite_run(const ages_vfx_emitter_desc& d, size_t begin, size_t end)
{
    const float* p = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(&d) + begin);
    return finite_all(p, (end - begin) / sizeof(float));
}

bool emitter_ok(const ages_vfx_emitter_desc& d, const ages_vfx_effect_blob_header& h)
{
#define AT(field) offsetof(ages_vfx_emitter_desc, field)
    if (!finite_run(d, AT(spawn_rate_min), AT(loop_count)) || !finite_run(d, AT(lifetime_min), AT(shape)) ||
        !finite_run(d, AT(shape) + offsetof(ages_vfx_shape, size), AT(shape) + offsetof(ages_vfx_shape, _pad0)) ||
        !finite_run(d, AT(velocity_min), AT(color_curve)) || !finite_run(d, AT(size_speed_min), AT(sub_images_x)) ||
        !finite_run(d, AT(sub_image_rate), AT(mesh_scale_curve)))
        return false;
#undef AT
    if (d.sim_target > AGES_VFX_SIM_GPU || d.renderer > AGES_VFX_RENDER_MESH || d.facing > AGES_VFX_FACING_AXIS)
        return false;
    if (d.flags & ~(AGES_VFX_EMITTER_UNIFORM_SIZE | AGES_VFX_EMITTER_UNIFORM_MESH_SCALE |
                    AGES_VFX_EMITTER_CONE_VELOCITY | AGES_VFX_EMITTER_POINT_VELOCITY |
                    AGES_VFX_EMITTER_RANDOM_START_FRAME | AGES_VFX_EMITTER_UNIFORM_COLOR |
                    AGES_VFX_EMITTER_DELAY_FIRST_LOOP))
        return false;
    if (d.max_particles < 1 || d.max_particles > AGES_VFX_MAX_PARTICLES_PER_EMITTER) return false;
    if (!(d.spawn_rate_min >= 0.0f && d.spawn_rate_min <= d.spawn_rate_max && d.spawn_rate_max <= 1e7f)) return false;
    if (!(d.spawn_probability >= 0.0f && d.spawn_probability <= 1.0f)) return false;
    if (!(d.loop_duration >= AGES_VFX_MIN_LOOP_DURATION && d.loop_duration <= 1e6f && d.loop_delay >= 0.0f &&
          d.loop_delay <= 1e6f))
        return false;
    if (!(d.spawn_rate_max * d.loop_duration <= AGES_VFX_MAX_PER_LOOP)) return false;
    if (d.burst_count > AGES_VFX_MAX_BURSTS || d.first_burst > h.burst_count ||
        d.burst_count > h.burst_count - d.first_burst)
        return false;
    if (!(d.lifetime_min >= 0.0f && d.lifetime_min <= d.lifetime_max && d.lifetime_max > 0.0f &&
          d.lifetime_max <= 1e6f))
        return false;
    if (!(d.mass_min >= 0.0f && d.mass_min <= d.mass_max && d.drag_min >= 0.0f && d.drag_min <= d.drag_max))
        return false;
    // With one random for the whole colour, min and max are two endpoints in any order.
    if (!(d.flags & AGES_VFX_EMITTER_UNIFORM_COLOR) && !pairs_ordered(d.color_min, d.color_max, 4)) return false;
    if (!pairs_ordered(d.size_min, d.size_max, 2) ||
        !pairs_ordered(&d.rotation_min, &d.rotation_max, 1) ||
        !pairs_ordered(&d.rotation_rate_min, &d.rotation_rate_max, 1) ||
        !pairs_ordered(d.mesh_scale_min, d.mesh_scale_max, 3) ||
        !pairs_ordered(d.mesh_rotation_rate_min, d.mesh_rotation_rate_max, 3) ||
        !pairs_ordered(d.velocity_min, d.velocity_max, 3) ||
        !pairs_ordered(&d.cone_speed_min, &d.cone_speed_max, 1) ||
        !pairs_ordered(&d.point_speed_min, &d.point_speed_max, 1) ||
        !pairs_ordered(d.acceleration_min, d.acceleration_max, 3) ||
        !pairs_ordered(&d.size_speed_min, &d.size_speed_max, 1))
        return false;
    if (!(d.cone_inner_angle >= 0.0f && d.cone_inner_angle <= d.cone_angle) &&
        (d.flags & AGES_VFX_EMITTER_CONE_VELOCITY))
        return false;
    const ages_vfx_shape& s = d.shape;
    if (s.type > AGES_VFX_SHAPE_RING || (s.flags & ~AGES_VFX_SHAPE_SURFACE_ONLY) || s._pad0) return false;
    if (!(s.size[0] >= 0.0f && s.size[1] >= 0.0f && s.size[2] >= 0.0f)) return false;
    if ((s.type == AGES_VFX_SHAPE_CYLINDER || s.type == AGES_VFX_SHAPE_RING) && !nonzero3(s.axis)) return false;
    if ((d.flags & AGES_VFX_EMITTER_CONE_VELOCITY) && !nonzero3(d.cone_axis)) return false;
    if (d.facing == AGES_VFX_FACING_AXIS && !nonzero3(d.facing_axis)) return false;
    const uint32_t curve_refs[4] = {d.color_curve, d.size_curve, d.size_speed_curve, d.mesh_scale_curve};
    for (uint32_t c : curve_refs)
        if (c != AGES_VFX_NO_CURVE && c >= h.curve_count) return false;
    if (d.sub_images_x < 1 || d.sub_images_x > 64 || d.sub_images_y < 1 || d.sub_images_y > 64) return false;
    for (uint32_t r : d._reserved)
        if (r) return false;
    return true;
}

bool array_in_blob(uint32_t offset, uint32_t count, uint32_t stride, uint32_t total)
{
    return offset % 16 == 0 && offset >= sizeof(ages_vfx_effect_blob_header) && offset <= total &&
           uint64_t(count) * stride <= uint64_t(total - offset);
}

ages_result validate(const uint8_t* bytes, uint32_t size)
{
    const auto& h = *reinterpret_cast<const ages_vfx_effect_blob_header*>(bytes);
    if (h.magic != AGES_VFX_BLOB_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_VFX_BLOB_VERSION) return AGES_ERR_VERSION;
    if (h.total_size != size || h.emitter_stride != sizeof(ages_vfx_emitter_desc) || h.emitter_count < 1 ||
        h.emitter_count > AGES_VFX_MAX_EMITTERS || h.burst_count > AGES_VFX_MAX_EMITTERS * AGES_VFX_MAX_BURSTS ||
        h.curve_count > AGES_VFX_MAX_CURVES || h._pad0)
        return AGES_ERR_CORRUPT_DATA;
    if (!array_in_blob(h.emitters_offset, h.emitter_count, sizeof(ages_vfx_emitter_desc), size) ||
        !array_in_blob(h.bursts_offset, h.burst_count, sizeof(ages_vfx_burst), size) ||
        !array_in_blob(h.curves_offset, h.curve_count, sizeof(ages_vfx_curve), size))
        return AGES_ERR_CORRUPT_DATA;
    const auto* emitters = reinterpret_cast<const ages_vfx_emitter_desc*>(bytes + h.emitters_offset);
    for (uint32_t i = 0; i < h.emitter_count; ++i)
        if (!emitter_ok(emitters[i], h)) return AGES_ERR_CORRUPT_DATA;
    const auto* bursts = reinterpret_cast<const ages_vfx_burst*>(bytes + h.bursts_offset);
    for (uint32_t i = 0; i < h.burst_count; ++i) {
        const ages_vfx_burst& b = bursts[i];
        if (!(__builtin_isfinite(b.time) && b.time >= 0.0f && b.probability >= 0.0f && b.probability <= 1.0f &&
              b.count_min <= b.count_max && b.count_max <= AGES_VFX_MAX_PARTICLES_PER_EMITTER))
            return AGES_ERR_CORRUPT_DATA;
    }
    const auto* curves = reinterpret_cast<const ages_vfx_curve*>(bytes + h.curves_offset);
    for (uint32_t i = 0; i < h.curve_count; ++i)
        if (!finite_all(curves[i].rgba, AGES_VFX_CURVE_SAMPLES * 4)) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

// After `effect` was (re)registered: instances whose states no longer fit it
// start again, and every plan is stale (it indexes emitters).
ages_result rebind_instances(ages_plugin_ctx* ctx, const Effect& effect)
{
    ages_result result = AGES_OK;
    for (uint32_t w = 0; w < ctx->worlds.size(); ++w) {
        World* world = ctx->world_data[ctx->worlds.index_at(w)];
        world->clear_plan();
        for (uint32_t i = 0; i < world->instances.size(); ++i) {
            Instance& inst = world->data[world->instances.index_at(i)];
            if (inst.effect_id != effect.id) continue;
            if (inst.content_hash == effect.header().content_hash &&
                inst.emitter_count == effect.header().emitter_count)
                continue;
            const ages_result r = bind_instance(ctx->host, effect, &inst, true);
            if (r != AGES_OK) result = r;
        }
    }
    return result;
}

}  // namespace

const Effect* find_effect(const ages_plugin_ctx* ctx, uint32_t effect_id)
{
    const uint32_t at = effect_slot(ctx, effect_id);
    if (at < ctx->effects.size() && ctx->effects[at].id == effect_id) return &ctx->effects[at];
    return nullptr;
}

ages_result AGES_CALL effect_register(ages_plugin_ctx* ctx, uint32_t effect_id, const ages_cview* blob)
{
    if (!ctx || !effect_id || !blob || !blob->data || blob->stride != 1) return AGES_ERR_INVALID_ARG;
    if (blob->count < sizeof(ages_vfx_effect_blob_header) || blob->count > AGES_VFX_MAX_BLOB_SIZE)
        return AGES_ERR_CORRUPT_DATA;
    const uint32_t size = uint32_t(blob->count);
    uint8_t* copy = static_cast<uint8_t*>(ctx->host.alloc_bytes(size, 16, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob->data, size);
    const ages_result valid = validate(copy, size);
    if (valid != AGES_OK) {
        ctx->host.free(copy);
        return valid;
    }
    const uint32_t at = effect_slot(ctx, effect_id);
    if (at < ctx->effects.size() && ctx->effects[at].id == effect_id) {
        ctx->host.free(ctx->effects[at].bytes);
        ctx->effects[at].bytes = copy;
        ctx->effects[at].size = size;
    } else {
        const Effect e = {effect_id, size, copy};
        if (ctx->effects.size() >= AGES_VFX_MAX_EFFECTS || !ctx->effects.insert(at, e)) {
            const bool full = ctx->effects.size() >= AGES_VFX_MAX_EFFECTS;
            ctx->host.free(copy);
            return full ? AGES_VFX_ERR_LIMIT : AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return rebind_instances(ctx, ctx->effects[at]);
}

ages_result AGES_CALL effect_unregister(ages_plugin_ctx* ctx, uint32_t effect_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = effect_slot(ctx, effect_id);
    if (at >= ctx->effects.size() || ctx->effects[at].id != effect_id) return AGES_ERR_NOT_FOUND;
    for (uint32_t w = 0; w < ctx->worlds.size(); ++w) {
        const World* world = ctx->world_data[ctx->worlds.index_at(w)];
        for (uint32_t i = 0; i < world->instances.size(); ++i)
            if (world->data[world->instances.index_at(i)].effect_id == effect_id) return AGES_ERR_STATE;
    }
    for (uint32_t w = 0; w < ctx->worlds.size(); ++w) ctx->world_data[ctx->worlds.index_at(w)]->clear_plan();
    ctx->host.free(ctx->effects[at].bytes);
    ctx->effects.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL effect_info(ages_plugin_ctx* ctx, uint32_t effect_id, ages_vfx_effect_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_VFX_EFFECT_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    const Effect* e = find_effect(ctx, effect_id);
    if (!e) return AGES_ERR_NOT_FOUND;
    out->emitter_count = e->header().emitter_count;
    out->burst_count = e->header().burst_count;
    out->curve_count = e->header().curve_count;
    out->content_hash = e->header().content_hash;
    return AGES_OK;
}

void destroy_effects(ages_plugin_ctx* ctx)
{
    for (const Effect& e : ctx->effects) ctx->host.free(e.bytes);
    ctx->effects.clear();
}

}  // namespace vfx
}  // namespace ages
