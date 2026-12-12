// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Zone records, listener interpolation state and the shape tests (ours; the
// host engine's collision is not used). The structs are written to the state
// blob as they are, so they have no implicit padding.
#ifndef AGES_AM_ZONE_STATE_HPP
#define AGES_AM_ZONE_STATE_HPP

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "ages/ages_audiomod.h"

namespace ages {
namespace am {

constexpr float kMaxFilterHz = 20000.0f;

struct ZoneRecord {
    ages_am_zone zone; /* zone.planes is always null here */
    ages_am_plane planes[AGES_AM_MAX_ZONE_PLANES];
};
static_assert(offsetof(ZoneRecord, planes) == sizeof(ages_am_zone), "state layout");

struct ZoneSettings {
    float exterior_volume, exterior_time;
    float interior_volume, interior_time;
    float exterior_lpf, exterior_lpf_time;
    float interior_lpf, interior_lpf_time;
    uint32_t world; /* 1 = no zone applies */
};
static_assert(sizeof(ZoneSettings) == 36, "state layout");

/* The four interpolated channels. */
constexpr uint32_t kInteriorVolume = 0;
constexpr uint32_t kExteriorVolume = 1;
constexpr uint32_t kInteriorLpf = 2;
constexpr uint32_t kExteriorLpf = 3;
constexpr uint32_t kZoneChannels = 4;

struct ListenerZones {
    double time;  /* sum of the dt of listener_update */
    double start; /* when the settings last changed */
    float duration[kZoneChannels];
    float from[kZoneChannels]; /* reported values at the change */
    ZoneSettings settings;
    uint32_t serial; /* counts changes */
    ages_vec3 position;
    uint32_t has_position;
};
static_assert(sizeof(ListenerZones) == 104, "state layout");

inline ZoneSettings world_zone_settings()
{
    return ZoneSettings{1.0f, 0.5f, 1.0f, 0.5f, kMaxFilterHz, 0.5f, kMaxFilterHz, 0.5f, 1u};
}

inline void listener_zones_init(ListenerZones& l)
{
    l = ListenerZones{};
    l.settings = world_zone_settings();
    l.from[kInteriorVolume] = l.from[kExteriorVolume] = 1.0f;
    l.from[kInteriorLpf] = l.from[kExteriorLpf] = kMaxFilterHz;
}

inline float dot3(const ages_vec3& a, const ages_vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline ages_vec3 cross3(const ages_vec3& a, const ages_vec3& b)
{
    return ages_vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/* q must be of unit length. */
inline ages_vec3 rotate(const ages_quat& q, const ages_vec3& v)
{
    const ages_vec3 u{q.x, q.y, q.z};
    const ages_vec3 c = cross3(u, v);
    const ages_vec3 t{c.x + q.w * v.x, c.y + q.w * v.y, c.z + q.w * v.z};
    const ages_vec3 d = cross3(u, t);
    return ages_vec3{v.x + 2.0f * d.x, v.y + 2.0f * d.y, v.z + 2.0f * d.z};
}

/* `p` is in host units; `up` is ages_space.up. */
inline bool zone_contains(const ZoneRecord& r, const ages_vec3& p, const ages_vec3& up)
{
    const ages_am_zone& z = r.zone;
    if (z.shape == AGES_AM_SHAPE_PLANES) {
        if (z.plane_count == 0) return false;
        for (uint32_t i = 0; i < z.plane_count; ++i)
            if (dot3(r.planes[i].normal, p) > r.planes[i].d) return false;
        return true;
    }
    const ages_vec3 d{p.x - z.center.x, p.y - z.center.y, p.z - z.center.z};
    const float radius = z.half_extents.x;
    if (z.shape == AGES_AM_SHAPE_SPHERE) return dot3(d, d) <= radius * radius;
    if (z.shape == AGES_AM_SHAPE_BOX) {
        const ages_quat inverse{-z.rotation.x, -z.rotation.y, -z.rotation.z, z.rotation.w};
        const ages_vec3 local = rotate(inverse, d);
        return fabsf(local.x) <= z.half_extents.x && fabsf(local.y) <= z.half_extents.y &&
               fabsf(local.z) <= z.half_extents.z;
    }
    /* Capsule: the half height includes the caps. */
    const ages_vec3 axis = rotate(z.rotation, up);
    const float segment = z.half_extents.y > radius ? z.half_extents.y - radius : 0.0f;
    float h = dot3(d, axis);
    h = h < -segment ? -segment : (h > segment ? segment : h);
    const ages_vec3 e{d.x - axis.x * h, d.y - axis.y * h, d.z - axis.z * h};
    return dot3(e, e) <= radius * radius;
}

} // namespace am
} // namespace ages

#endif
