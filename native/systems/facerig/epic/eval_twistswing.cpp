// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/joints/cpu/twistswing/TwistSwingJointsEvaluator.h; Public/tdm/Quat.h, Computations.h, Transforms.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Twist and swing joints: splits an input joint's rotation about one axis and
// writes weighted fractions of it as Euler angles. Like the source, every setup
// runs at every LOD and overwrites the rotation attributes it names.

#include "ages/epic/ages_facerig_epic.h"
#include "ages/core/dmath.hpp"

#include <stddef.h>

namespace dm = ages::dmath;

namespace {

ages_quat read_quat(const float* inputs, const uint16_t* at)
{
    return ages_quat{inputs[at[0]], inputs[at[1]], inputs[at[2]], inputs[at[3]]};
}

// The part of `q` that rotates about `axis`; identity when there is none.
ages_quat twist_of(ages_quat q, int32_t axis)
{
    ages_quat t{axis == 0 ? q.x : 0.0f, axis == 1 ? q.y : 0.0f, axis == 2 ? q.z : 0.0f, q.w};
    const float len_sq = t.x * t.x + t.y * t.y + t.z * t.z + t.w * t.w;
    if (len_sq == 0.0f) return dm::quat_identity();
    const float s = 1.0f / dm::sqrt(len_sq);
    return ages_quat{t.x * s, t.y * s, t.z * s, t.w * s};
}

ages_quat inverse(ages_quat q)
{
    const float s = 1.0f / (q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return ages_quat{-q.x * s, -q.y * s, -q.z * s, q.w * s};
}

ages_quat slerp(ages_quat a, ages_quat b, float t)
{
    float cos_theta = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (cos_theta < 0.0f) {
        b = ages_quat{-b.x, -b.y, -b.z, -b.w};
        cos_theta = -cos_theta;
    }
    float t1 = 1.0f - t, t2 = t;
    if (!(cos_theta > 1.0f - 1.1920929e-7f)) {
        const float theta = dm::atan2(dm::sqrt(1.0f - cos_theta * cos_theta), cos_theta);
        const float r = 1.0f / dm::sin(theta);
        t1 = dm::sin((1.0f - t) * theta) * r;
        t2 = dm::sin(t * theta) * r;
    }
    return ages_quat{a.x * t1 + b.x * t2, a.y * t1 + b.y * t2, a.z * t1 + b.z * t2, a.w * t1 + b.w * t2};
}

// The source's minimax arcsine, clamped to [-1, 1].
float fast_asin(float value)
{
    const float half_pi = 1.5707963050f;
    const bool nonnegative = value >= 0.0f;
    value = value < 0.0f ? -value : value;
    float omx = 1.0f - value;
    if (omx < 0.0f) omx = 0.0f;
    const float root = dm::sqrt(omx);
    float r = ((((((-0.0012624911f * value + 0.0066700901f) * value - 0.0170881256f) * value + 0.0308918810f)
                    * value - 0.0501743046f) * value + 0.0889789874f) * value - 0.2145988016f) * value + half_pi;
    r *= root;
    return nonnegative ? half_pi - r : r - half_pi;
}

// Radians; the inverse of ages_facerig_epic_euler_to_quat for the same sequence.
void quat_to_euler(ages_quat q, int32_t sequence, const int32_t sign[3], float out[3])
{
    const float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
    const float xx = q.x * x2, xy = q.x * y2, xz = q.x * z2;
    const float yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
    const float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
    // The source writes this limit as 0.99999999999, which is 1 in float.
    const float limit = 1.0f;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    switch (sequence) {
    case AGES_FACERIG_EPIC_SEQ_XZY: {
        const float s = xy + wz;
        az = fast_asin(s);
        if (__builtin_fabsf(s) < limit) {
            ax = dm::atan2(wx - yz, 1.0f - (xx + zz));
            ay = dm::atan2(wy - xz, 1.0f - (yy + zz));
        } else {
            ay = dm::atan2(xz + wy, 1.0f - (xx + yy));
        }
        break;
    }
    case AGES_FACERIG_EPIC_SEQ_YXZ: {
        const float s = yz + wx;
        ax = fast_asin(s);
        if (__builtin_fabsf(s) < limit) {
            ay = dm::atan2(wy - xz, 1.0f - (xx + yy));
            az = dm::atan2(wz - xy, 1.0f - (xx + zz));
        } else {
            az = dm::atan2(xy + wz, 1.0f - (yy + zz));
        }
        break;
    }
    case AGES_FACERIG_EPIC_SEQ_YZX: {
        const float s = xy - wz;
        az = fast_asin(-s);
        if (__builtin_fabsf(s) < limit) {
            ax = dm::atan2(yz + wx, 1.0f - (xx + zz));
            ay = dm::atan2(xz + wy, 1.0f - (yy + zz));
        } else {
            ax = dm::atan2(wx - yz, 1.0f - (xx + yy));
        }
        break;
    }
    case AGES_FACERIG_EPIC_SEQ_ZXY: {
        const float s = yz - wx;
        ax = fast_asin(-s);
        if (__builtin_fabsf(s) < limit) {
            ay = dm::atan2(xz + wy, 1.0f - (xx + yy));
            az = dm::atan2(xy + wz, 1.0f - (xx + zz));
        } else {
            ay = dm::atan2(wy - xz, 1.0f - (yy + zz));
        }
        break;
    }
    case AGES_FACERIG_EPIC_SEQ_ZYX: {
        const float s = xz + wy;
        ay = fast_asin(s);
        if (__builtin_fabsf(s) < limit) {
            ax = dm::atan2(wx - yz, 1.0f - (xx + yy));
            az = dm::atan2(wz - xy, 1.0f - (yy + zz));
        } else {
            ax = dm::atan2(yz + wx, 1.0f - (xx + zz));
        }
        break;
    }
    default: { // XYZ
        const float s = xz - wy;
        ay = fast_asin(-s);
        if (__builtin_fabsf(s) < limit) {
            ax = dm::atan2(yz + wx, 1.0f - (xx + yy));
            az = dm::atan2(xy + wz, 1.0f - (yy + zz));
        } else {
            az = dm::atan2(wz - xy, 1.0f - (xx + zz));
        }
        break;
    }
    }
    out[0] = ax * float(sign[0]);
    out[1] = ay * float(sign[1]);
    out[2] = az * float(sign[2]);
}

void write_rotation(const ages_facerig_epic_twist_swing_data& data, ages_quat q, uint32_t joint, float* attrs)
{
    float e[3];
    quat_to_euler(q, data.sequence, data.sign, e);
    const float unit = data.angle_unit_radians ? 1.0f : 180.0f / dm::kPi;
    float* out = attrs + size_t(joint) * AGES_FACERIG_JOINT_ATTRS + 3;
    out[0] = e[0] * unit;
    out[1] = e[1] * unit;
    out[2] = e[2] * unit;
}

}  // namespace

void ages_facerig_epic_twist_swing(const ages_facerig_epic_rig* rig, uint32_t lod,
                                   const float* inputs, float* attrs)
{
    (void)lod;
    const auto* data = static_cast<const ages_facerig_epic_twist_swing_data*>(rig->twist_swing);
    if (!data) return;
    for (uint32_t i = 0; i < data->setup_count; ++i) {
        const ages_facerig_epic_twist_setup& setup = data->setups[i];
        ages_quat inv_twist = dm::quat_identity();
        if (setup.swing_inputs) {
            const ages_quat input = read_quat(inputs, setup.swing_inputs);
            inv_twist = inverse(twist_of(input, setup.swing_axis));
            const ages_quat inv_swing = inverse(dm::quat_mul(input, inv_twist));
            for (uint32_t s = 0; s < setup.swing_count; ++s) {
                const ages_quat fraction = slerp(inv_swing, dm::quat_identity(), setup.swing_weights[s]);
                write_rotation(*data, dm::quat_mul(inv_twist, fraction), setup.swing_joints[s], attrs);
            }
        } else if (setup.twist_inputs) {
            // A twist-only setup takes the twist as it is, not inverted (as the
            // source does for its "from end" case).
            inv_twist = twist_of(read_quat(inputs, setup.twist_inputs), setup.twist_axis);
        }
        for (uint32_t t = 0; t < setup.twist_count; ++t) {
            const ages_quat q = slerp(inv_twist, dm::quat_identity(), setup.twist_weights[t]);
            write_rotation(*data, q, setup.twist_joints[t], attrs);
        }
    }
}
