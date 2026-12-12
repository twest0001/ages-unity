// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/XPBDCorotatedConstraints.cpp
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Deformable/MuscleActivationConstraints.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Muscle contraction and inflation as rest-shape edits
// (ModifyDmInverseFromMuscleLength, ModifyDmInverseSaveFromInflationVolumeScale).
// Mathematical order: dm_inv' = dm_inv * (V D V^T), V = fiber basis (columns).
#include "ages/flesh/solver.hpp"

#include "src/fmath.hpp"

namespace ages {
namespace flesh {
namespace {

Mat3 stretch_rest(const Mat3& dm_inv, const Mat3& fiber, float along, float across)
{
    Mat3 vd = fiber;
    for (int r = 0; r < 3; ++r) {
        vd.m[r][0] *= along;
        vd.m[r][1] *= across;
        vd.m[r][2] *= across;
    }
    return mat3_mul(dm_inv, mat3_mul(vd, mat3_transpose(fiber)));
}

} // namespace

Mat3 muscle_dm_inv(const Mat3& dm_inv_rest, const Mat3& fiber, float length_ratio, float contraction_volume_scale)
{
    if (!(length_ratio > 0.0f && length_ratio < 1.0f)) return dm_inv_rest;
    return stretch_rest(dm_inv_rest, fiber, 1.0f / length_ratio,
                        pow_pos(length_ratio, contraction_volume_scale * 0.5f));
}

Mat3 inflate_dm_inv(const Mat3& dm_inv_rest, const Mat3& fiber, float inflation_volume_scale)
{
    if (!(inflation_volume_scale > 0.0f) || fabsolute(inflation_volume_scale - 1.0f) <= 1e-8f) return dm_inv_rest;
    return stretch_rest(dm_inv_rest, fiber, 1.0f, 1.0f / fsqrt(inflation_volume_scale));
}

float length_based_activation(float length_ratio, float threshold)
{
    if (!(length_ratio < 1.0f) || !(threshold < 1.0f)) return 0.0f;
    const float level = (1.0f - length_ratio) / (1.0f - threshold);
    return level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
}

} // namespace flesh
} // namespace ages
