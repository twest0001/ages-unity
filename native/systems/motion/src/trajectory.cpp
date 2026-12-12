// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A critically damped spring pulls the velocity towards the desired velocity:
//   v(t) = g + e0 (1 + w t) exp(-w t),  e0 = v0 - g, starting acceleration 0
// and its integral is the position:
//   x(t) = x0 + g t + (2 e0 / w)(1 - exp(-w t)) - e0 t exp(-w t)
// Facing uses the same decay on the rotation vector of the facing error.
// A half-life h is the time for the difference to halve: (1 + w h) exp(-w h) = 1/2,
// so w h = 1.678346990.
#include "src/trajectory.hpp"

#include "src/mathx.hpp"

namespace ages {
namespace motion {

namespace {
constexpr float kHalvingProduct = 1.67834699f;
constexpr uint32_t kMaxSamples = 4096;
}  // namespace

ages_result trajectory_predict(const ages_trajectory_predict_desc* desc, ages_trajectory_sample* out)
{
    if (!desc || desc->size < sizeof(ages_trajectory_predict_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_TRAJECTORY_PREDICT_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->sample_count > kMaxSamples || (desc->sample_count && !out)) return AGES_ERR_INVALID_ARG;
    if (!(desc->sample_dt > 0.0f) || !mathx::finitef(desc->sample_dt)) return AGES_ERR_INVALID_ARG;
    if (!mathx::finite3(desc->position) || !mathx::finite3(desc->velocity) || !mathx::finite3(desc->desired_velocity))
        return AGES_ERR_INVALID_ARG;

    const float velocity_h = desc->velocity_half_life > 0.0f ? desc->velocity_half_life : 0.2f;
    const float facing_h = desc->facing_half_life > 0.0f ? desc->facing_half_life : 0.1f;
    const float w = kHalvingProduct / velocity_h;
    const float wf = kHalvingProduct / facing_h;

    const ages_vec3 goal = desc->desired_velocity;
    const ages_vec3 e0 = dmath::sub(desc->velocity, goal);
    const ages_quat target = dmath::quat_normalize(desc->desired_facing);
    const ages_quat facing = dmath::quat_normalize(desc->facing);
    const ages_quat error = mathx::quat_near(dmath::quat_mul(facing, dmath::quat_conjugate(target)),
                                             dmath::quat_identity());
    const ages_vec3 error_rv = mathx::quat_to_rotation_vector(error);

    for (uint32_t k = 0; k < desc->sample_count; ++k) {
        const float t = float(k + 1) * desc->sample_dt;
        const float decay = mathx::exp(-w * t);
        ages_vec3 p = dmath::add(desc->position, dmath::scale(goal, t));
        p = dmath::add(p, dmath::scale(e0, 2.0f / w * (1.0f - decay) - t * decay));
        const float facing_decay = (1.0f + wf * t) * mathx::exp(-wf * t);
        out[k].position = p;
        out[k].time = t;
        out[k].facing = dmath::quat_normalize(dmath::quat_mul(
            mathx::quat_from_rotation_vector(dmath::scale(error_rv, facing_decay)), target));
    }
    return AGES_OK;
}

}  // namespace motion
}  // namespace ages
