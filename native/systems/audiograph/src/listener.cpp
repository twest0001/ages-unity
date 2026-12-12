// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// listener_relative (DESIGN section 9): a world position as listener-relative angles,
// in whatever space the host declared.
#include "ages/core/dmath.hpp"
#include "src/api.hpp"

namespace ages {
namespace ag {

ages_result AGES_CALL listener_relative(ages_plugin_ctx* ctx, const ages_ag_listener_query* queries, uint32_t count,
                                        ages_ag_listener_result* out_results)
{
    if (!ctx || (count && (!queries || !out_results))) return AGES_ERR_INVALID_ARG;
    const ages_space& space = ctx->host.space();
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ag_listener_query& q = queries[i];
        const ages_quat rot = dmath::quat_normalize(q.listener.rot);
        // The offset in the listener's own frame.
        const ages_vec3 d = dmath::quat_rotate(dmath::quat_conjugate(rot), dmath::sub(q.source, q.listener.pos));
        const float right = dmath::dot(d, space.right), front = dmath::dot(d, space.forward);
        const float up = dmath::dot(d, space.up);
        float azimuth = dmath::atan2(front, right); // 0 right, pi/2 front
        if (azimuth < 0.0f) azimuth += dmath::kTwoPi;
        ages_ag_listener_result& r = out_results[i];
        r.azimuth = azimuth;
        r.elevation = dmath::atan2(up, dmath::sqrt(right * right + front * front));
        r.distance = dmath::length(d);
        r.distance_m = r.distance * space.meters_per_unit;
    }
    return AGES_OK;
}

} // namespace ag
} // namespace ages
