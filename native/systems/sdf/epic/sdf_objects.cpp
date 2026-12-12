// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/DistanceFieldObjectManagement.cpp (object upload: volume transforms,
//           volume extent, ExpandSurfaceDistance, two-sided sign, volume-to-world scale)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes: affine rows instead of FMatrix with large-world offsets; rotation,
 * position and scale instead of a primitive's matrix. */
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_sdf_epic.h"

extern "C" void ages_sdf_epic_pack_object(const ages_transform* mesh_to_world, const ages_sdf_asset_header* asset,
                                          ages_sdf_gpu_object* out)
{
    using namespace ages::dmath;
    const ages_transform& t = *mesh_to_world;
    const float to_volume = asset->local_to_volume_scale;
    // The finest mip's record follows the header in the blob.
    const ages_sdf_asset_mip* mip0 = reinterpret_cast<const ages_sdf_asset_mip*>(asset + 1);
    const ages_vec3 axes[3] = {quat_rotate(t.rot, v3(1, 0, 0)), quat_rotate(t.rot, v3(0, 1, 0)),
                               quat_rotate(t.rot, v3(0, 0, 1))};  // AGES-AXIS-OK: basis of the local frame
    const float scale[3] = {t.scale.x, t.scale.y, t.scale.z};  // AGES-AXIS-OK: per local axis
    float center[3], extent[3], expand_sq = 0.0f, scale_min = 0.0f;
    for (int a = 0; a < 3; ++a) {
        center[a] = (asset->bounds_min[a] + asset->bounds_max[a]) * 0.5f;
        extent[a] = (asset->bounds_max[a] - asset->bounds_min[a]) * 0.5f * to_volume;
        const float e = 0.25f * extent[a] / (float(mip0->dims[a]) * float(AGES_SDF_UNIQUE_BRICK_SIZE));
        expand_sq += e * e;
    }
    for (int i = 0; i < 3; ++i) {
        const ages_vec3 row = ages::dmath::scale(axes[i], to_volume / scale[i]);
        out->world_to_volume[i] = {row.x, row.y, row.z, -dot(row, t.pos) - center[i] * to_volume};  // AGES-AXIS-OK: components
    }
    const float pos[3] = {t.pos.x, t.pos.y, t.pos.z};  // AGES-AXIS-OK: components
    const float columns[3][3] = {{axes[0].x, axes[0].y, axes[0].z},   // AGES-AXIS-OK: components
                                 {axes[1].x, axes[1].y, axes[1].z},   // AGES-AXIS-OK: components
                                 {axes[2].x, axes[2].y, axes[2].z}};  // AGES-AXIS-OK: components
    for (int j = 0; j < 3; ++j) {
        float m[3], w = pos[j];
        for (int i = 0; i < 3; ++i) {
            m[i] = columns[i][j] * scale[i] / to_volume;
            w += columns[i][j] * scale[i] * center[i];
        }
        out->volume_to_world[j] = {m[0], m[1], m[2], w};
    }
    float world_scale[3];
    for (int a = 0; a < 3; ++a) {
        world_scale[a] = __builtin_fabsf(scale[a]) / to_volume;
        if (a == 0 || world_scale[a] < scale_min) scale_min = world_scale[a];
    }
    const float sign = (asset->flags & AGES_SDF_ASSET_MOSTLY_TWO_SIDED) ? -1.0f : 1.0f;
    out->volume_extent_bias = {extent[0], extent[1], extent[2], sign * ages::dmath::sqrt(expand_sq)};
    out->volume_scale = {world_scale[0], world_scale[1], world_scale[2], scale_min};
}
