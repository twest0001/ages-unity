// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Lights, views and shadow casters: argument checks and bookkeeping.
#include "epic/vsm_mobility.h"
#include "src/vsm_context.h"

namespace ages {
namespace vsm {

namespace {

bool finite_f(const float* v, int n)
{
    for (int i = 0; i < n; ++i)
        if (!is_finite(v[i])) return false;
    return true;
}
bool position_ok(const double* p)
{
    for (int i = 0; i < 3; ++i)
        if (!(p[i] >= -kMaxCoordinate && p[i] <= kMaxCoordinate)) return false;
    return true;
}
bool non_negative(float v) { return v >= 0.0f && v <= 1e12f; }

// The stored form of a validated light.
ages_vsm_light_desc normalised(const ages_vsm_light_desc& d)
{
    ages_vsm_light_desc r = d;
    r._pad0 = 0;
    const D3 n = normalize(d3(d.direction), d3(0, 0, 0));
    // Keep a direction that already is a unit vector bit for bit.
    const double len = length(d3(d.direction));
    if (__builtin_fabs(len - 1.0) > 1e-6) {
        r.direction[0] = static_cast<float>(n.x);
        r.direction[1] = static_cast<float>(n.y);
        r.direction[2] = static_cast<float>(n.z);
    }
    return r;
}

// Drop the cache entries of a light or a view. During an open frame the pairs
// still point at them, so they are only marked.
void drop_entries(ages_plugin_ctx* ctx, uint64_t light, uint64_t view)
{
    for (uint32_t i = ctx->entries.size(); i-- > 0;) {
        CacheEntry* e = ctx->entries[i];
        if ((light && e->light != light) || (view && e->view != view)) continue;
        if (ctx->stage == kIdle) ctx->entries.remove_at(i);
        else e->dead = 1;
    }
}

template <class T>
bool fit_slots(Array<T>* data, const HandlePool& pool)
{
    return data->size() >= pool.slot_count() || data->resize(pool.slot_count());
}

}  // namespace

bool valid_light_desc(const ages_vsm_light_desc& d)
{
    if (d.size != sizeof d || d.version != AGES_VSM_LIGHT_DESC_VERSION) return false;
    if (d.type < AGES_VSM_LIGHT_DIRECTIONAL || d.type > AGES_VSM_LIGHT_SPOT) return false;
    if (d.flags & ~AGES_VSM_LIGHT_FORCE_INVALIDATE) return false;
    if (!position_ok(d.position) || !finite_f(d.direction, 3)) return false;
    if (d.type != AGES_VSM_LIGHT_POINT && !(length(d3(d.direction)) > 1e-6)) return false;
    if (d.type != AGES_VSM_LIGHT_DIRECTIONAL && !(d.radius > 0.0f && d.radius <= 1e12f)) return false;
    return non_negative(d.radius) && non_negative(d.outer_cone_angle) && non_negative(d.source_radius) &&
           non_negative(d.texel_dither_scale) && d.resolution_lod_bias >= -16.0f && d.resolution_lod_bias <= 16.0f;
}

bool valid_view_desc(const ages_vsm_view_desc& d)
{
    return d.size == sizeof d && d.version == AGES_VSM_VIEW_DESC_VERSION && !(d.flags & ~AGES_VSM_VIEW_TRANSIENT) &&
           position_ok(d.origin) && finite_f(d.world_to_view_rotation, 16) && finite_f(d.view_to_clip, 16) &&
           d.view_to_clip[0] != 0.0f && d.view_to_clip[5] != 0.0f && d.viewport_width >= 1 &&
           d.viewport_width <= 65536 && d.viewport_height >= 1 && d.viewport_height <= 65536 &&
           non_negative(d.ortho_focus_distance);
}

bool valid_caster_desc(const ages_vsm_caster_desc& d)
{
    constexpr uint32_t kFlags = (AGES_VSM_CASTER_HIDDEN << 1) - 1u;
    return d.size == sizeof d && d.version == AGES_VSM_CASTER_DESC_VERSION && !(d.flags & ~kFlags) &&
           d.invalidation_mode >= AGES_VSM_INVALIDATE_AUTO && d.invalidation_mode <= AGES_VSM_INVALIDATE_STATIC &&
           d.instance_count <= kMaxCasterInstances && d.first_instance <= 0xFFFFFFFFu - d.instance_count &&
           position_ok(d.bounds_center) && non_negative(d.bounds_radius);
}

bool live_caster(const ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx->caster_pool.valid(id) && !(ctx->casters[HandlePool::index(id)].pending & kPendRemoved);
}

void drop_dead_entries(ages_plugin_ctx* ctx)
{
    for (uint32_t i = ctx->entries.size(); i-- > 0;)
        if (ctx->entries[i]->dead) ctx->entries.remove_at(i);
}

/* ---- lights -------------------------------------------------------------- */

ages_result AGES_CALL light_create(ages_plugin_ctx* ctx, const ages_vsm_light_desc* desc, ages_vsm_light* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = 0;
    if (!valid_light_desc(*desc)) return AGES_ERR_INVALID_ARG;
    const uint64_t id = ctx->light_pool.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    if (!fit_slots(&ctx->lights, ctx->light_pool)) {
        ctx->light_pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Light& l = ctx->lights[HandlePool::index(id)];
    l.desc = normalised(*desc);
    light_moved(&l);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL light_update(ages_plugin_ctx* ctx, ages_vsm_light light, const ages_vsm_light_desc* desc)
{
    if (!ctx || !desc) return AGES_ERR_INVALID_ARG;
    if (!ctx->light_pool.valid(light.id)) return AGES_ERR_INVALID_HANDLE;
    if (!valid_light_desc(*desc)) return AGES_ERR_INVALID_ARG;
    Light& l = ctx->lights[HandlePool::index(light.id)];
    const ages_vsm_light_desc next = normalised(*desc);
    // The reference recreates a light whose shape changes, losing its pages.
    if (next.type != l.desc.type || next.radius != l.desc.radius || next.outer_cone_angle != l.desc.outer_cone_angle)
        drop_entries(ctx, light.id, 0);
    if (memcmp(next.position, l.desc.position, sizeof next.position) != 0 ||
        memcmp(next.direction, l.desc.direction, sizeof next.direction) != 0 || next.type != l.desc.type)
        light_moved(&l);
    l.desc = next;
    return AGES_OK;
}

ages_result AGES_CALL light_destroy(ages_plugin_ctx* ctx, ages_vsm_light light)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->light_pool.valid(light.id)) return AGES_ERR_INVALID_HANDLE;
    drop_entries(ctx, light.id, 0);
    ctx->light_pool.free(light.id);
    return AGES_OK;
}

/* ---- views --------------------------------------------------------------- */

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, const ages_vsm_view_desc* desc, ages_vsm_view* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = 0;
    if (!valid_view_desc(*desc)) return AGES_ERR_INVALID_ARG;
    const uint64_t id = ctx->view_pool.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    if (!fit_slots(&ctx->views, ctx->view_pool)) {
        ctx->view_pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    View& v = ctx->views[HandlePool::index(id)];
    v.desc = *desc;
    v.desc._pad0 = v.desc._pad1 = 0;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_update(ages_plugin_ctx* ctx, ages_vsm_view view, const ages_vsm_view_desc* desc)
{
    if (!ctx || !desc) return AGES_ERR_INVALID_ARG;
    if (!ctx->view_pool.valid(view.id)) return AGES_ERR_INVALID_HANDLE;
    if (!valid_view_desc(*desc)) return AGES_ERR_INVALID_ARG;
    View& v = ctx->views[HandlePool::index(view.id)];
    v.desc = *desc;
    v.desc._pad0 = v.desc._pad1 = 0;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_vsm_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->view_pool.valid(view.id)) return AGES_ERR_INVALID_HANDLE;
    drop_entries(ctx, 0, view.id);
    ctx->view_pool.free(view.id);
    return AGES_OK;
}

/* ---- casters ------------------------------------------------------------- */

ages_result AGES_CALL caster_create(ages_plugin_ctx* ctx, const ages_vsm_caster_desc* descs, uint32_t count,
                                    ages_vsm_caster* out)
{
    if (!ctx || (count && (!descs || !out)) || count > kMaxCasters) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!valid_caster_desc(descs[i])) return AGES_ERR_INVALID_ARG;
    uint32_t made = 0;
    for (; made < count; ++made) {
        const uint64_t id = ctx->caster_pool.alloc();
        if (!id) break;
        if (!fit_slots(&ctx->casters, ctx->caster_pool)) {
            ctx->caster_pool.free(id);
            break;
        }
        Caster& c = ctx->casters[HandlePool::index(id)];
        memset(&c, 0, sizeof c);
        c.desc = descs[made];
        c.desc._pad0 = 0;
        c.pending = kPendNew;
        c.last_invalidated = kNoFrame;
        c.dynamic = (c.desc.flags & AGES_VSM_CASTER_OFTEN_MOVING) &&
                    c.desc.invalidation_mode != AGES_VSM_INVALIDATE_STATIC;
        out[made].id = id;
    }
    if (made == count) return AGES_OK;
    while (made-- > 0) ctx->caster_pool.free(out[made].id);
    for (uint32_t i = 0; i < count; ++i) out[i].id = 0;
    return AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL caster_update(ages_plugin_ctx* ctx, const ages_vsm_caster* casters,
                                    const ages_vsm_caster_desc* descs, uint32_t count)
{
    if (!ctx || (count && (!casters || !descs))) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        if (!live_caster(ctx, casters[i].id)) return AGES_ERR_INVALID_HANDLE;
        if (!valid_caster_desc(descs[i])) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        Caster& c = ctx->casters[HandlePool::index(casters[i].id)];
        c.desc = descs[i];
        c.desc._pad0 = 0;
        c.pending |= kPendMoved;
        ++c.serial;
    }
    return AGES_OK;
}

ages_result AGES_CALL caster_notify(ages_plugin_ctx* ctx, const ages_vsm_caster_event* events, uint32_t count)
{
    if (!ctx || (count && !events)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        if (!live_caster(ctx, events[i].caster.id)) return AGES_ERR_INVALID_HANDLE;
        if (events[i].type < AGES_VSM_EVENT_MOVED || events[i].type > AGES_VSM_EVENT_REVEALED)
            return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        Caster& c = ctx->casters[HandlePool::index(events[i].caster.id)];
        const int32_t mode = c.desc.invalidation_mode;
        if (events[i].type == AGES_VSM_EVENT_MOVED) c.pending |= kPendMoved;
        else if (events[i].type == AGES_VSM_EVENT_REVEALED) c.pending |= kPendRevealed;
        else if (mode == AGES_VSM_INVALIDATE_AUTO || mode == AGES_VSM_INVALIDATE_ALWAYS) c.pending |= kPendMoved;
        ++c.serial;
    }
    return AGES_OK;
}

ages_result AGES_CALL caster_destroy(ages_plugin_ctx* ctx, const ages_vsm_caster* casters, uint32_t count)
{
    if (!ctx || (count && !casters)) return AGES_ERR_INVALID_ARG;
    // All or nothing, also for a handle listed twice.
    uint32_t marked = 0;
    for (; marked < count; ++marked) {
        if (!live_caster(ctx, casters[marked].id)) break;
        ctx->casters[HandlePool::index(casters[marked].id)].pending |= kPendRemoved;
    }
    if (marked < count) {
        while (marked-- > 0) ctx->casters[HandlePool::index(casters[marked].id)].pending &= ~kPendRemoved;
        return AGES_ERR_INVALID_HANDLE;
    }
    for (uint32_t i = 0; i < count; ++i) {
        Caster& c = ctx->casters[HandlePool::index(casters[i].id)];
        ++c.serial;
        // The GPU never saw it: nothing to invalidate.
        if (!c.gpu_known) ctx->caster_pool.free(casters[i].id);
    }
    return AGES_OK;
}

}  // namespace vsm
}  // namespace ages
