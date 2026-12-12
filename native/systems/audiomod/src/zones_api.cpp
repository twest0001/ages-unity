// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The MAIN and RANGE calls of the audio zones: validation and storage.
#include <math.h>

#include "epic/zones/zones.hpp"
#include "src/world.hpp"

namespace ages {
namespace am {
namespace {

constexpr uint32_t kAllPayloads = (1u << kZoneKinds) - 1u;

bool finite3(const ages_vec3& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool zone_ok(const ages_am_zone& z)
{
    if (z.size < sizeof z || z.version != 1 || z.id == 0 || z.id == AGES_AM_ALL) return false;
    if (z.payload == 0 || (z.payload & ~kAllPayloads)) return false;
    if (z.shape < AGES_AM_SHAPE_SPHERE || z.shape > AGES_AM_SHAPE_PLANES) return false;
    if (z.plane_count > AGES_AM_MAX_ZONE_PLANES) return false;
    if (z.shape == AGES_AM_SHAPE_PLANES && (!z.plane_count || !z.planes)) return false;
    if (!finite3(z.center) || !finite3(z.half_extents)) return false;
    const float values[] = {z.exterior_volume, z.exterior_time,     z.interior_volume, z.interior_time,
                            z.exterior_lpf,    z.exterior_lpf_time, z.interior_lpf,    z.interior_lpf_time,
                            z.reverb_volume,   z.reverb_fade,       z.send_level};
    for (float v : values)
        if (!__builtin_isfinite(v) || v < 0.0f) return false;
    return true;
}

/* Index of the first zone with id >= zone_id. */
uint32_t zone_lower_bound(const World& world, uint32_t zone_id)
{
    uint32_t lo = 0, hi = world.zones.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (world.zones[mid].zone.id < zone_id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

}  // namespace

namespace api {

ages_result AGES_CALL zone_set(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_zone* zone)
{
    if (!ctx || !zone || !zone_ok(*zone)) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;

    ZoneRecord record = {};
    record.zone = *zone;
    record.zone.size = sizeof(ages_am_zone);
    record.zone.planes = nullptr;
    if (zone->shape == AGES_AM_SHAPE_PLANES) {
        for (uint32_t i = 0; i < zone->plane_count; ++i) {
            if (!finite3(zone->planes[i].normal) || !__builtin_isfinite(zone->planes[i].d)) return AGES_ERR_INVALID_ARG;
            record.planes[i] = zone->planes[i];
        }
    } else {
        record.zone.plane_count = 0;
    }
    const ages_quat q = zone->rotation;
    const float length = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!__builtin_isfinite(length)) return AGES_ERR_INVALID_ARG;
    record.zone.rotation = length > 1.e-3f ? ages_quat{q.x / length, q.y / length, q.z / length, q.w / length}
                                           : ages_quat{0.0f, 0.0f, 0.0f, 1.0f};

    const uint32_t at = zone_lower_bound(*w, zone->id);
    if (at < w->zones.size() && w->zones[at].zone.id == zone->id) {
        w->zones[at] = record;
        return AGES_OK;
    }
    if (w->zones.size() >= AGES_AM_MAX_ZONES) return AGES_ERR_BUFFER_TOO_SMALL;
    return w->zones.insert(at, record) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL zone_remove(ages_plugin_ctx* ctx, ages_am_world world, uint32_t zone_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint32_t at = zone_lower_bound(*w, zone_id);
    if (at >= w->zones.size() || w->zones[at].zone.id != zone_id) return AGES_ERR_NOT_FOUND;
    w->zones.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL listener_update(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* position, double dt,
                                      ages_am_listener_state* out_state)
{
    if (!ctx || !position || !finite3(*position) || !(dt >= 0.0) || !__builtin_isfinite(dt))
        return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;

    ZoneResolve here;
    zones_resolve(w->zones.data(), w->zones.size(), *position, ctx->host.space().up, here);
    ListenerZones& listener = w->listener;
    listener.position = *position;
    listener.has_position = 1;
    listener_zones_update(listener, here.settings, dt);
    if (!out_state) return AGES_OK;

    ages_am_listener_state out = {};
    out.size = sizeof out;
    out.version = 1;
    out.inside_count = here.inside_count;
    for (uint32_t k = 0; k < kZoneKinds; ++k)
        if (here.top[k]) out.payload |= 1u << k;
    out.interior_volume = listener_zones_current(listener, kInteriorVolume);
    out.exterior_volume = listener_zones_current(listener, kExteriorVolume);
    out.interior_lpf = listener_zones_current(listener, kInteriorLpf);
    out.exterior_lpf = listener_zones_current(listener, kExteriorLpf);
    if (const ZoneRecord* r = here.top[2]) {
        out.reverb_id = r->zone.reverb_id;
        out.reverb_volume = r->zone.reverb_volume;
        out.reverb_fade = r->zone.reverb_fade;
    }
    if (const ZoneRecord* r = here.top[3]) {
        out.send_id = r->zone.send_id;
        out.send_level = r->zone.send_level;
    }
    if (const ZoneRecord* r = here.top[4]) out.override_id = r->zone.override_id;
    for (uint32_t i = 0; i < AGES_AM_MAX_INSIDE_IDS; ++i) out.inside_ids[i] = here.inside_ids[i];
    *out_state = out;
    return AGES_OK;
}

ages_result AGES_CALL zones_sources(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* positions,
                                    ages_am_source_state* states, uint32_t begin, uint32_t end)
{
    if (!ctx || begin > end || (begin < end && (!positions || !states))) return AGES_ERR_INVALID_ARG;
    const World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const ages_vec3 up = ctx->host.space().up;
    for (uint32_t i = begin; i < end; ++i)
        source_zones_update(w->listener, w->zones.data(), w->zones.size(), positions[i], up, states[i]);
    return AGES_OK;
}

}  // namespace api
}  // namespace am
}  // namespace ages
