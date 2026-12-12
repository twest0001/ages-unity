// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Developer/MeshUtilities/Private/MeshDistanceFieldUtilities.cpp
//             (BuildSignedDistanceField, FSparseMeshDistanceFieldAsyncTask::DoWork)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_sdf_epic.h"

namespace {

int32_t round_clamp(float v, int32_t lo, int32_t hi)
{
    const float r = __builtin_floorf(v + 0.5f);
    if (!(r > float(lo))) return lo;
    return r > float(hi) ? hi : int32_t(r);
}

}  // namespace

extern "C" ages_result ages_sdf_epic_plan_layout(const float mesh_min[3], const float mesh_max[3],
                                                 const ages_sdf_bake_settings* settings, int32_t mostly_two_sided,
                                                 ages_sdf_epic_layout* out)
{
    float center[3], extent[3];
    for (int a = 0; a < 3; ++a) {
        center[a] = (mesh_min[a] + mesh_max[a]) * 0.5f;
        extent[a] = (mesh_max[a] - mesh_min[a]) * 0.5f;
        if (!(extent[a] > settings->min_half_extent)) extent[a] = settings->min_half_extent;  // planes get thickness
    }

    const uint32_t per_mesh = settings->resolution_scale <= 1.0f ? settings->max_resolution / 2u : settings->max_resolution;
    uint32_t max_blocks = (per_mesh + AGES_SDF_UNIQUE_BRICK_SIZE / 2u) / AGES_SDF_UNIQUE_BRICK_SIZE;
    if (max_blocks > AGES_SDF_MAX_INDIRECTION - 1u) max_blocks = AGES_SDF_MAX_INDIRECTION - 1u;
    if (max_blocks < 1u) max_blocks = 1u;
    const float voxels_per_unit = settings->voxels_per_unit * settings->resolution_scale;
    const float unique = float(AGES_SDF_UNIQUE_BRICK_SIZE);

    // Two-sided meshes: one voxel of room for the gradient at the surface. (UE
    // truncates its quarter-voxel term to an integer zero; kept as UE behaves.)
    if (mostly_two_sided) {
        float grow[3];
        for (int a = 0; a < 3; ++a) {
            const float size = extent[a] * 2.0f;
            const int32_t dims = round_clamp(size * voxels_per_unit / unique, 1, int32_t(max_blocks));
            grow[a] = size / (float(dims) * unique);
        }
        for (int a = 0; a < 3; ++a) extent[a] += grow[a];
    }

    float max_extent = extent[0];
    if (extent[1] > max_extent) max_extent = extent[1];
    if (extent[2] > max_extent) max_extent = extent[2];
    if (!(max_extent > 0.0f) || !(max_extent < 1e18f)) return AGES_ERR_INVALID_ARG;
    out->local_to_volume_scale = 1.0f / max_extent;
    out->_pad0 = 0;

    int32_t mip0[3];
    for (int a = 0; a < 3; ++a) {
        out->bounds_min[a] = center[a] - extent[a];
        out->bounds_max[a] = center[a] + extent[a];
        mip0[a] = round_clamp(extent[a] * 2.0f * voxels_per_unit / unique, 1, int32_t(max_blocks));
    }

    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        ages_sdf_epic_mip_layout& mip = out->mips[m];
        float voxel_sq = 0.0f;
        for (int a = 0; a < 3; ++a) {
            const int32_t dims = (mip0[a] + (1 << m) - 1) >> m;
            mip.dims[a] = dims;
            const float size = extent[a] * 2.0f;
            // One voxel of border around the object for gradients.
            const float texel = size / (float(dims) * unique - 2.0f * float(AGES_SDF_OBJECT_BORDER));
            mip.volume_bounds_min[a] = out->bounds_min[a] - texel;
            mip.volume_bounds_max[a] = out->bounds_max[a] + texel;
            const float indirection_voxel = (size + 2.0f * texel) / float(dims);
            const float volume_voxel = indirection_voxel * out->local_to_volume_scale / unique;
            voxel_sq += volume_voxel * volume_voxel;

            const float voxels = float(dims) * unique;
            const float uv_min = float(AGES_SDF_OBJECT_BORDER) / voxels;
            const float uv_size = (voxels - 2.0f * float(AGES_SDF_OBJECT_BORDER)) / voxels;
            const float volume_extent = extent[a] * out->local_to_volume_scale;
            const float uv_scale = uv_size / (2.0f * volume_extent);
            mip.volume_to_indirection_scale[a] = uv_scale * float(dims);
            mip.volume_to_indirection_add[a] = (volume_extent * uv_scale + uv_min) * float(dims);
        }
        const float max_encoded = ages::dmath::sqrt(voxel_sq) * float(AGES_SDF_BAND_VOXELS);
        mip.trace_distance = max_encoded / out->local_to_volume_scale;
        mip.encode_scale = 2.0f * max_encoded;
        mip.encode_bias = -max_encoded;
    }
    return AGES_OK;
}

extern "C" int32_t ages_sdf_epic_sample_brick(const ages_sdf_epic_layout* layout, uint32_t mip_index,
                                              const int32_t brick[3],
                                              const float directions[AGES_SDF_EPIC_DIRECTION_COUNT][3],
                                              const ages_sdf_epic_geometry* geometry,
                                              uint8_t out_voxels[AGES_SDF_BRICK_BYTES])
{
    const ages_sdf_epic_mip_layout& mip = layout->mips[mip_index];
    float voxel_size[3], brick_min[3];
    for (int a = 0; a < 3; ++a) {
        const float indirection_voxel = (mip.volume_bounds_max[a] - mip.volume_bounds_min[a]) / float(mip.dims[a]);
        voxel_size[a] = indirection_voxel / float(AGES_SDF_UNIQUE_BRICK_SIZE);
        brick_min[a] = mip.volume_bounds_min[a] + float(brick[a]) * indirection_voxel;
    }
    const float trace = mip.trace_distance;
    const float pullback = 1.0e-4f * trace;  // hit triangles the voxel sits on
    uint32_t lo = 255u, hi = 0u;

    for (uint32_t v = 0; v < AGES_SDF_BRICK_BYTES; ++v) {
        const uint32_t xi = v & 7u, yi = (v >> 3) & 7u, zi = v >> 6;
        const float p[3] = {brick_min[0] + float(xi) * voxel_size[0], brick_min[1] + float(yi) * voxel_size[1],
                            brick_min[2] + float(zi) * voxel_size[2]};
        float distance = trace;
        const float closest = geometry->closest_distance(geometry->user, p, trace);
        if (closest <= trace) {
            distance = closest;
            uint32_t hits = 0, back_hits = 0;
            for (uint32_t s = 0; s < AGES_SDF_EPIC_DIRECTION_COUNT; ++s) {
                const float* d = directions[s];
                const float origin[3] = {p[0] - pullback * d[0], p[1] - pullback * d[1], p[2] - pullback * d[2]};
                // From the pulled-back origin to voxel + trace * d, as t in [0, 1].
                const float length = trace + pullback;
                const float dir[3] = {d[0] * length, d[1] * length, d[2] * length};
                ages_sdf_epic_hit hit;
                if (!geometry->first_hit(geometry->user, origin, dir, &hit)) continue;
                ++hits;
                if (hit.back_face && !hit.two_sided) ++back_hits;
            }
            // Inside when more than a quarter of all directions leave through a back face.
            if (hits > 0 && float(back_hits) > 0.25f * float(AGES_SDF_EPIC_DIRECTION_COUNT)) distance = -distance;
        }
        const float volume_distance = distance * layout->local_to_volume_scale;
        const float rescaled = (volume_distance - mip.encode_bias) / mip.encode_scale;
        float q = __builtin_floorf(rescaled * 255.0f + 0.5f);
        q = q < 0.0f ? 0.0f : q > 255.0f ? 255.0f : q;
        const uint32_t byte = uint32_t(q);
        out_voxels[v] = uint8_t(byte);
        if (byte < lo) lo = byte;
        if (byte > hi) hi = byte;
    }
    return (lo < 255u && hi > 0u) ? 1 : 0;
}
