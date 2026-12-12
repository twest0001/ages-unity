// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Public/tdm/Quat.h, CoordSys.h; RigLogicModule/Private/AnimNode_RigLogic.cpp (composition order)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Euler angles to quaternions, and the change of basis from the rig file's axes
// and units into the host's ages_space.

#include "ages/epic/ages_facerig_epic.h"
#include "ages/core/dmath.hpp"

namespace dm = ages::dmath;

namespace {

ages_vec3 direction(const ages_space& space, int32_t dir)
{
    switch (dir) {
    case AGES_FACERIG_DIR_LEFT: return dm::scale(space.right, -1.0f);
    case AGES_FACERIG_DIR_RIGHT: return space.right;
    case AGES_FACERIG_DIR_UP: return space.up;
    case AGES_FACERIG_DIR_DOWN: return dm::scale(space.up, -1.0f);
    case AGES_FACERIG_DIR_FRONT: return space.forward;
    case AGES_FACERIG_DIR_BACK: return dm::scale(space.forward, -1.0f);
    default: return dm::v3(0.0f, 0.0f, 0.0f);
    }
}

ages_vec3 rotate_basis(const float m[9], ages_vec3 v)
{
    return dm::v3(m[0] * v.x + m[3] * v.y + m[6] * v.z,
                  m[1] * v.x + m[4] * v.y + m[7] * v.z,
                  m[2] * v.x + m[5] * v.y + m[8] * v.z);
}

ages_vec3 permute_basis(const float m[9], ages_vec3 v)
{
    float a[9];
    for (int i = 0; i < 9; ++i) a[i] = m[i] < 0.0f ? -m[i] : m[i];
    return rotate_basis(a, v);
}

ages_quat quat_to_host(const ages_facerig_epic_basis& b, ages_quat q)
{
    const ages_vec3 v = dm::scale(rotate_basis(b.m, dm::v3(q.x, q.y, q.z)), b.det);
    return ages_quat{v.x, v.y, v.z, q.w};
}

}  // namespace

ages_result ages_facerig_epic_basis_init(const ages_space* space, int32_t axis_x, int32_t axis_y,
                                         int32_t axis_z, int32_t translation_unit_cm,
                                         int32_t angle_unit_radians, int32_t sequence,
                                         const int32_t sign[3], ages_facerig_epic_basis* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = ages_facerig_epic_basis{};
    if (!space) { // authored rigs: already in host space, host units, radians, XYZ
        out->m[0] = out->m[4] = out->m[8] = 1.0f;
        out->det = out->unit_scale = out->angle_scale = 1.0f;
        out->sequence = AGES_FACERIG_EPIC_SEQ_XYZ;
        out->sign[0] = out->sign[1] = out->sign[2] = 1;
        return AGES_OK;
    }
    if (!sign || sequence < AGES_FACERIG_EPIC_SEQ_XYZ || sequence > AGES_FACERIG_EPIC_SEQ_ZYX) return AGES_ERR_INVALID_ARG;
    if (!(space->meters_per_unit > 0.0f)) return AGES_ERR_INVALID_ARG;
    const ages_vec3 c0 = direction(*space, axis_x);
    const ages_vec3 c1 = direction(*space, axis_y);
    const ages_vec3 c2 = direction(*space, axis_z);
    const float det = dm::dot(c0, dm::cross(c1, c2));
    if (!(det > 0.5f || det < -0.5f)) return AGES_ERR_CORRUPT_DATA; // repeated or unknown axes
    out->m[0] = c0.x; out->m[1] = c0.y; out->m[2] = c0.z;
    out->m[3] = c1.x; out->m[4] = c1.y; out->m[5] = c1.z;
    out->m[6] = c2.x; out->m[7] = c2.y; out->m[8] = c2.z;
    out->det = det > 0.0f ? 1.0f : -1.0f;
    out->unit_scale = (translation_unit_cm ? 0.01f : 1.0f) / space->meters_per_unit;
    out->angle_scale = angle_unit_radians ? 1.0f : dm::kPi / 180.0f;
    out->sequence = sequence;
    for (int i = 0; i < 3; ++i) {
        if (sign[i] != 1 && sign[i] != -1) return AGES_ERR_CORRUPT_DATA;
        out->sign[i] = sign[i];
    }
    return AGES_OK;
}

ages_quat ages_facerig_epic_euler_to_quat(float x, float y, float z, int32_t sequence,
                                          const int32_t sign[3])
{
    const ages_quat q[3] = {
        dm::quat_axis_angle(dm::v3(1.0f, 0.0f, 0.0f), x * float(sign[0])),
        dm::quat_axis_angle(dm::v3(0.0f, 1.0f, 0.0f), y * float(sign[1])),
        dm::quat_axis_angle(dm::v3(0.0f, 0.0f, 1.0f), z * float(sign[2])),
    };
    // Sequence "abc" is q_c * q_b * q_a.
    static const uint8_t order[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    const uint8_t* o = order[sequence >= 0 && sequence < 6 ? sequence : 0];
    return dm::quat_mul(q[o[2]], dm::quat_mul(q[o[1]], q[o[0]]));
}

void ages_facerig_epic_joint_delta(const ages_facerig_epic_basis* basis, const float attrs[9],
                                   ages_transform* out)
{
    const ages_vec3 t = rotate_basis(basis->m, dm::v3(attrs[0], attrs[1], attrs[2]));
    out->pos = dm::scale(t, basis->unit_scale);
    const float a = basis->angle_scale;
    out->rot = quat_to_host(*basis, ages_facerig_epic_euler_to_quat(attrs[3] * a, attrs[4] * a, attrs[5] * a,
                                                                    basis->sequence, basis->sign));
    out->scale = permute_basis(basis->m, dm::v3(attrs[6], attrs[7], attrs[8]));
    out->_pad0 = out->_pad1 = 0.0f;
}

void ages_facerig_epic_neutral(const ages_facerig_epic_basis* basis, const ages_transform* source,
                               ages_transform* out)
{
    ages_transform r = {};
    r.pos = dm::scale(rotate_basis(basis->m, source->pos), basis->unit_scale);
    r.rot = quat_to_host(*basis, source->rot);
    r.scale = permute_basis(basis->m, source->scale);
    *out = r;
}

void ages_facerig_epic_compose(const ages_transform* neutral, const ages_transform* delta,
                               ages_transform* out)
{
    ages_transform r = {};
    r.pos = dm::add(neutral->pos, delta->pos);
    r.rot = dm::quat_mul(neutral->rot, delta->rot);
    r.scale = dm::add(neutral->scale, delta->scale);
    *out = r;
}
