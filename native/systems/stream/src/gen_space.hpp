// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// gen_space.hpp - ground-plane projection for generation (DESIGN.md 5.1):
// u = p . right, v = p . forward, h = p . up, each a signed basis axis, so the
// projection of an axis-aligned box is a component pick and is exact.
#ifndef AGES_STREAM_GEN_SPACE_HPP
#define AGES_STREAM_GEN_SPACE_HPP

#include "ages/ages_stream.h"
#include "epic/gen_cells.hpp"

namespace ages {
namespace stream {

struct GroundSpace {
    int axis[3];     // host component of u, v, h
    float sign[3];  // +1 or -1
};

// False unless right, forward and up are three different signed basis axes.
inline bool ground_space_init(GroundSpace* out, const ages_space& space)
{
    const ages_vec3 dirs[3] = {space.right, space.forward, space.up};
    unsigned used = 0;
    for (int i = 0; i < 3; ++i) {
        const float c[3] = {dirs[i].x, dirs[i].y, dirs[i].z};
        int found = -1;
        for (int k = 0; k < 3; ++k) {
            if (c[k] == 0.0f) continue;
            if (found >= 0 || (c[k] != 1.0f && c[k] != -1.0f)) return false;
            found = k;
        }
        if (found < 0 || (used & (1u << found))) return false;
        used |= 1u << found;
        out->axis[i] = found;
        out->sign[i] = c[found];
    }
    return true;
}

// Adding 0 turns -0 into +0, so output bytes don't depend on the input order.
inline void ground_point(const GroundSpace& s, ages_vec3 p, double out[3])
{
    const float c[3] = {p.x, p.y, p.z};
    for (int i = 0; i < 3; ++i) out[i] = double(s.sign[i] * c[s.axis[i]]) + 0.0;
}

inline GroundBox ground_box(const GroundSpace& s, const ages_stream_aabb& box)
{
    double a[3], b[3];
    ground_point(s, box.min, a);
    ground_point(s, box.max, b);
    GroundBox out;
    for (int i = 0; i < 3; ++i) {
        out.min[i] = s.sign[i] > 0.0f ? a[i] : b[i];
        out.max[i] = s.sign[i] > 0.0f ? b[i] : a[i];
    }
    return out;
}

inline ages_stream_aabb host_box(const GroundSpace& s, const GroundBox& box)
{
    float lo[3], hi[3];
    for (int i = 0; i < 3; ++i) {
        const int k = s.axis[i];
        lo[k] = float(s.sign[i] > 0.0f ? box.min[i] : -box.max[i]) + 0.0f;
        hi[k] = float(s.sign[i] > 0.0f ? box.max[i] : -box.min[i]) + 0.0f;
    }
    return ages_stream_aabb{{lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}};
}

}  // namespace stream
}  // namespace ages

#endif
