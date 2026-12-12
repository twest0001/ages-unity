// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Linear blend skinning on the CPU: the bone matrices the GPU reads, and the
// reference the GPU kernels are tested against. RANGE: no allocation, no logs.

#include <string.h>

#include "ages/core/dmath.hpp"
#include "src/internal/ages_deform_model.h"

namespace ages {
namespace deform {
namespace {

// a * b for 3x4 affine matrices (the implied last row is 0 0 0 1).
ages_deform_affine mul(const ages_deform_affine& a, const ages_deform_affine& b)
{
    ages_deform_affine r;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) {
            float v = a.m[row * 4] * b.m[column] + a.m[row * 4 + 1] * b.m[4 + column] +
                      a.m[row * 4 + 2] * b.m[8 + column];
            if (column == 3) v += a.m[row * 4 + 3];
            r.m[row * 4 + column] = v;
        }
    }
    return r;
}

}  // namespace

ages_result rt_skin_matrices(const ages_deform_skin_job& job, uint32_t begin, uint32_t end)
{
    if (begin > end || end > job.count) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    if (!job.bones || !job.inverse_bind || !job.out_matrices) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_deform_affine skin = mul(job.bones[i], job.inverse_bind[i]);
        job.out_matrices[i] = job.root_inverse ? mul(*job.root_inverse, skin) : skin;
    }
    return AGES_OK;
}

ages_result rt_skin_reference(const ages_deform_reference_job& job, uint32_t begin, uint32_t end)
{
    if (begin > end || end > job.vertex_count) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    const uint32_t k = job.influences_per_vertex;
    if (!job.positions || !job.bone_indices || !job.bone_weights || !job.matrices || !job.out_positions || !k ||
        k > AGES_DEFORM_MAX_INFLUENCES || (job.out_normals && !job.normals))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t v = begin; v < end; ++v) {
        float m[12] = {};
        for (uint32_t i = 0; i < k; ++i) {
            const uint32_t bone = job.bone_indices[v * k + i];
            if (bone >= job.bone_count) return AGES_ERR_INVALID_ARG;
            for (int c = 0; c < 12; ++c) m[c] += job.matrices[bone].m[c] * job.bone_weights[v * k + i];
        }
        const ages_vec3 p = job.positions[v];
        job.out_positions[v] = ages_vec3{m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3],
                                         m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                                         m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
        if (!job.out_normals) continue;
        const ages_vec3 n = job.normals[v];
        ages_vec3 out = {m[0] * n.x + m[1] * n.y + m[2] * n.z, m[4] * n.x + m[5] * n.y + m[6] * n.z,
                         m[8] * n.x + m[9] * n.y + m[10] * n.z};
        const float length = dmath::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
        if (length > 0.0f) {
            out.x /= length;
            out.y /= length;
            out.z /= length;
        }
        job.out_normals[v] = out;
    }
    return AGES_OK;
}

}  // namespace deform
}  // namespace ages
