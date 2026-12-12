// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Whole-pose maths on arrays of ages_transform (skeleton order, parents[i] < i).
// None of these allocate. "out may alias" means out == that input exactly.
//
// Additive poses: identity is rotation identity, translation 0, scale 1.
//   apply: rot = nlerp(identity, d.rot, w) * base.rot
//          pos = base.pos + w * d.pos
//          scale = base.scale * lerp(1, d.scale, w)
#ifndef AGES_ANIMCORE_POSE_HPP
#define AGES_ANIMCORE_POSE_HPP

#include <stdint.h>

#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {

// model may alias local.
void local_to_model(const int32_t* parents, uint32_t count, const ages_transform* local, ages_transform* model);
// local may alias model.
void model_to_local(const int32_t* parents, uint32_t count, const ages_transform* model, ages_transform* local);

// out = blend(a, b, w * mask[i]); mask may be null (all 1). out may alias a or b.
void blend_poses(const ages_transform* a, const ages_transform* b, float w, const float* mask,
                 uint32_t count, ages_transform* out);
// out = base + additive * w * mask[i]. out may alias base.
void apply_additive(const ages_transform* base, const ages_transform* additive, float w, const float* mask,
                    uint32_t count, ages_transform* out);
// out = the delta d with apply_additive(base, d, 1) == pose. out may alias pose.
void make_additive(const ages_transform* pose, const ages_transform* base, uint32_t count, ages_transform* out);
void pose_set_identity(ages_transform* pose, uint32_t count);
void normalize_rotations(ages_transform* pose, uint32_t count);

}  // namespace anim
}  // namespace ages

#endif
