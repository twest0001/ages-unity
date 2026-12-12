// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Records of the host's objects, shared by the library's translation units.
#ifndef AGES_VSM_TYPES_H
#define AGES_VSM_TYPES_H

#include <stdint.h>

#include "ages/ages_vsm.h"
#include "src/vsm_math.h"

namespace ages {
namespace vsm {

constexpr uint32_t kNoFrame = 0xFFFFFFFFu;

struct Light {
    ages_vsm_light_desc desc;    // direction normalised
    uint32_t first_active_frame; // kNoFrame = (re)start at the next frame
    float mobility;              // 1 = just moved, 0 = settled
    uint32_t active;             // still decaying
};

struct View {
    ages_vsm_view_desc desc;
};

constexpr uint32_t kPendNew = 1u << 0;      // created and not yet seen by a POST phase
constexpr uint32_t kPendMoved = 1u << 1;    // updated, moved or deformed
constexpr uint32_t kPendRevealed = 1u << 2; // made visible again by the host's culling
constexpr uint32_t kPendRemoved = 1u << 3;  // destroyed; slot freed after the PRE phase
constexpr uint32_t kPendAll = kPendNew | kPendMoved | kPendRevealed | kPendRemoved;

struct Caster {
    ages_vsm_caster_desc desc; // current values
    // What the GPU's instance buffer held after the last POST phase.
    double gpu_center[3];
    float gpu_radius;
    uint32_t gpu_first;
    uint32_t gpu_count;
    uint32_t gpu_known;
    uint32_t gpu_casts;
    uint32_t pending;          // kPend*
    uint32_t serial;           // bumped by every change
    uint32_t last_invalidated; // frame; kNoFrame = take the next POST's frame
    uint32_t dynamic;          // cache as dynamic
};

inline bool casts_shadow(const ages_vsm_caster_desc& d) { return (d.flags & AGES_VSM_CASTER_CAST_SHADOW) != 0; }

// +1 if right = cross(up, forward) numerically (the reference's world), else -1.
inline double space_sign(const ages_space& s)
{
    return dot(cross(d3(s.up), d3(s.forward)), d3(s.right)) >= 0.0 ? 1.0 : -1.0;
}

// Right and up axes of a light travelling along `direction` (unit), with the
// physical orientation the host's own right/up/forward have for forward = direction.
inline void light_basis(const ages_space& s, D3 direction, D3* right, D3* up)
{
    const double sign = space_sign(s);
    const D3 world_up = d3(s.up);
    const D3 c = mul(cross(world_up, direction), sign);
    if (length(c) > 1e-6) {
        *right = normalize(c, d3(s.right));
        *up = normalize(sub(world_up, mul(direction, dot(direction, world_up))), d3(s.forward));
    } else {  // straight up or down
        *right = d3(s.right);
        *up = normalize(mul(cross(direction, *right), sign), d3(s.forward));
    }
}

inline bool view_is_ortho(const ages_vsm_view_desc& v) { return v.view_to_clip[15] >= 0.5f; }

// World direction the camera looks along, from its rotation and projection.
inline D3 view_forward(const ages_vsm_view_desc& v)
{
    double sign;
    if (!view_is_ortho(v)) {
        sign = v.view_to_clip[11] >= 0.0f ? 1.0 : -1.0;  // w = +-z
    } else {
        // Reversed-Z projections have a positive depth offset, others do not.
        const double scale = v.view_to_clip[10] >= 0.0f ? 1.0 : -1.0;
        sign = v.view_to_clip[14] > 0.0f ? -scale : scale;
    }
    const float* r = v.world_to_view_rotation;  // column-major: row 2 is r[2], r[6], r[10]
    return normalize(d3(r[2] * sign, r[6] * sign, r[10] * sign), d3(0, 0, 0));
}

}  // namespace vsm
}  // namespace ages

#endif
