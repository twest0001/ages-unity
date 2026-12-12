// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/pose.hpp"

namespace ages {
namespace anim {

void local_to_model(const int32_t* parents, uint32_t count, const ages_transform* local, ages_transform* model)
{
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t p = parents[i];
        const Transform l = Transform::from(local[i]);
        model[i] = p < 0 ? l.to_ages() : (l * Transform::from(model[p])).to_ages();
    }
}

void model_to_local(const int32_t* parents, uint32_t count, const ages_transform* model, ages_transform* local)
{
    // Children come after parents, so walking backwards keeps every parent intact
    // when local aliases model.
    for (uint32_t i = count; i-- > 0;) {
        const int32_t p = parents[i];
        const Transform m = Transform::from(model[i]);
        local[i] = p < 0 ? m.to_ages() : m.relative_to(Transform::from(model[p])).to_ages();
    }
}

void blend_poses(const ages_transform* a, const ages_transform* b, float w, const float* mask, uint32_t count,
                 ages_transform* out)
{
    for (uint32_t i = 0; i < count; ++i) {
        const float t = mask ? w * mask[i] : w;
        out[i] = transform_blend(Transform::from(a[i]), Transform::from(b[i]), t).to_ages();
    }
}

void apply_additive(const ages_transform* base, const ages_transform* additive, float w, const float* mask,
                    uint32_t count, ages_transform* out)
{
    const ages_vec3 one = {1.0f, 1.0f, 1.0f};
    for (uint32_t i = 0; i < count; ++i) {
        const float t = mask ? w * mask[i] : w;
        const Transform b = Transform::from(base[i]);
        const Transform d = Transform::from(additive[i]);
        const ages_quat q = quat_nlerp(quat_identity(), d.q, t);
        out[i] = Transform(quat_normalize(q * b.q), b.t + d.t * t, b.s * dmath::lerp(one, d.s, t)).to_ages();
    }
}

void make_additive(const ages_transform* pose, const ages_transform* base, uint32_t count, ages_transform* out)
{
    for (uint32_t i = 0; i < count; ++i) {
        const Transform p = Transform::from(pose[i]);
        const Transform b = Transform::from(base[i]);
        out[i] = Transform(quat_normalize(p.q * quat_inverse(b.q)), p.t - b.t, p.s * safe_recip(b.s)).to_ages();
    }
}

void pose_set_identity(ages_transform* pose, uint32_t count)
{
    const ages_transform identity = Transform().to_ages();
    for (uint32_t i = 0; i < count; ++i) pose[i] = identity;
}

void normalize_rotations(ages_transform* pose, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) pose[i].rot = quat_normalize(pose[i].rot);
}

}  // namespace anim
}  // namespace ages
