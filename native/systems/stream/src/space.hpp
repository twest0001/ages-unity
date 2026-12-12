// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Ground-plane projection from ages_space: (u, v, h) = (p.right, p.forward, p.up).
// The three axes are signed basis axes, so projecting a box is a component pick
// and is exact.
#ifndef AGES_STREAM_SPACE_HPP
#define AGES_STREAM_SPACE_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

struct Space {
    // For u, v, h: which host component, and its sign.
    int32_t axis[3];
    float sign[3];

    static bool basis_axis(ages_vec3 a, int32_t* axis_out, float* sign_out)
    {
        const float c[3] = {a.x, a.y, a.z};
        int32_t found = -1;
        for (int32_t i = 0; i < 3; ++i) {
            if (c[i] == 1.0f || c[i] == -1.0f) {
                if (found >= 0) return false;
                found = i;
            } else if (c[i] != 0.0f) {
                return false;
            }
        }
        if (found < 0) return false;
        *axis_out = found;
        *sign_out = c[found];
        return true;
    }

    // False unless right, forward and up are three different signed basis axes.
    bool init(const ages_space& s)
    {
        if (!basis_axis(s.right, &axis[0], &sign[0]) || !basis_axis(s.forward, &axis[1], &sign[1]) ||
            !basis_axis(s.up, &axis[2], &sign[2]))
            return false;
        return axis[0] != axis[1] && axis[0] != axis[2] && axis[1] != axis[2];
    }

    static float component(ages_vec3 v, int32_t i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

    void to_ground(ages_vec3 p, float out[3]) const
    {
        for (int i = 0; i < 3; ++i) out[i] = component(p, axis[i]) * sign[i];
    }

    void box_to_ground(const ages_stream_aabb& b, float out_min[3], float out_max[3]) const
    {
        for (int i = 0; i < 3; ++i) {
            const float a = component(b.min, axis[i]) * sign[i];
            const float c = component(b.max, axis[i]) * sign[i];
            out_min[i] = a < c ? a : c;
            out_max[i] = a < c ? c : a;
        }
    }
};

}  // namespace stream
}  // namespace ages

#endif
