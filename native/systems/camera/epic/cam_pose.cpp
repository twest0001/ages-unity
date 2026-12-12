// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Core/CameraPose.cpp,
//             Private/Math/CameraPoseMath.cpp, Private/Math/CameraNodeSpaceMath.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Rotations are {yaw, pitch, roll} about the host's own axes (ages_space), so no
// engine's rotator convention is assumed: yaw turns forward toward right, pitch
// looks up, roll drops the right side.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::clampf;
using ages::camera::datan;
using ages::camera::dasin;
using ages::camera::lerpf;
using ages::camera::wrap_pi;

namespace {

// +angle about `axis` that carries `from` toward `to`, whatever the handedness:
// the right-hand-rule sign is that of dot(axis, cross(from, to)).
ages_quat turn(ages_vec3 axis, ages_vec3 from, ages_vec3 to, float angle)
{
    const float sign = dm::dot(axis, dm::cross(from, to)) >= 0.0f ? 1.0f : -1.0f;
    return dm::quat_axis_angle(axis, angle * sign);
}

float effective_fov_y(const ages_camera_pose& p)
{
    if ((p.flags & AGES_CAMERA_POSE_PHYSICAL) && p.focal_length_mm > 0.0f) {
        return 2.0f * datan(p.sensor_height_mm / (2.0f * p.focal_length_mm));
    }
    return p.fov_y;
}

}  // namespace

ages_quat ages_camera_epic_quat_from_rotation(const ages_space* space, ages_vec3 ypr)
{
    const ages_quat yaw = turn(space->up, space->forward, space->right, ypr.x);
    const ages_quat pitch = turn(space->right, space->forward, space->up, ypr.y);
    // Roll drops the right side: it carries right toward -up.
    const ages_quat roll = turn(space->forward, space->right, dm::scale(space->up, -1.0f), ypr.z);
    return dm::quat_normalize(dm::quat_mul(yaw, dm::quat_mul(pitch, roll)));
}

ages_vec3 ages_camera_epic_rotation_from_quat(const ages_space* space, ages_quat q)
{
    const ages_vec3 f = dm::quat_rotate(q, space->forward);
    const ages_vec3 r = dm::quat_rotate(q, space->right);
    const float fu = clampf(dm::dot(f, space->up), -1.0f, 1.0f);
    const float ff = dm::dot(f, space->forward);
    const float fr = dm::dot(f, space->right);
    ages_vec3 out = {0.0f, dasin(fu), 0.0f};
    if (ff * ff + fr * fr > 1.0e-10f) {
        out.x = dm::atan2(fr, ff);
    } else {
        // Looking straight up or down: take yaw from the right vector.
        out.x = dm::atan2(-dm::dot(r, space->forward), dm::dot(r, space->right));
    }
    // Roll: angle of the real right vector against the unrolled one.
    const ages_quat unrolled = ages_camera_epic_quat_from_rotation(space, ages_vec3{out.x, out.y, 0.0f});
    const ages_vec3 r0 = dm::quat_rotate(unrolled, space->right);
    const ages_vec3 u0 = dm::quat_rotate(unrolled, space->up);
    out.z = dm::atan2(-dm::dot(r, u0), dm::dot(r, r0));
    return out;
}

ages_vec3 ages_camera_epic_to_host(const ages_space* space, ages_quat frame, ages_vec3 ruf)
{
    const ages_vec3 local = dm::add(dm::add(dm::scale(space->right, ruf.x), dm::scale(space->up, ruf.y)),
                                    dm::scale(space->forward, ruf.z));
    return dm::quat_rotate(frame, local);
}

void ages_camera_epic_pose_default(const ages_space* space, ages_camera_pose* out)
{
    const float cm = space->meters_per_unit > 0.0f ? 0.01f / space->meters_per_unit : 0.01f;
    *out = ages_camera_pose{};
    out->rotation = dm::quat_identity();
    out->fov_y = 60.0f * ages::camera::kDegToRad;  // our default, not the engine's
    out->aperture = 2.8f;
    out->focus_distance = 0.0f;
    out->sensor_width_mm = 24.89f;
    out->sensor_height_mm = 18.67f;
    out->shutter_speed = 60.0f;
    out->iso = 100.0f;
    out->near_clip = 10.0f * cm;
    out->far_clip = 100000.0f * cm;
    out->ortho_width = 512.0f * cm;
}

// Location and lens values lerp linearly; rotation per yaw/pitch/roll along the
// shortest arc; booleans flip at half way. Focal length lerps only when both
// sides use it, otherwise the effective field of view does.
void ages_camera_epic_pose_lerp(const ages_space* space, ages_camera_pose* from, const ages_camera_pose* to, float t,
                                float aspect)
{
    (void)aspect;
    if (!(t > 0.0f)) return;
    if (t >= 1.0f) {
        *from = *to;
        return;
    }
    const ages_vec3 a = ages_camera_epic_rotation_from_quat(space, from->rotation);
    const ages_vec3 b = ages_camera_epic_rotation_from_quat(space, to->rotation);
    const ages_vec3 r = {a.x + wrap_pi(b.x - a.x) * t, a.y + wrap_pi(b.y - a.y) * t, a.z + wrap_pi(b.z - a.z) * t};

    const bool from_physical = (from->flags & AGES_CAMERA_POSE_PHYSICAL) && from->focal_length_mm > 0.0f;
    const bool to_physical = (to->flags & AGES_CAMERA_POSE_PHYSICAL) && to->focal_length_mm > 0.0f;
    const float fov_a = effective_fov_y(*from);
    const float fov_b = effective_fov_y(*to);

    from->position = dm::lerp(from->position, to->position, t);
    from->rotation = ages_camera_epic_quat_from_rotation(space, r);
    from->target_distance = lerpf(from->target_distance, to->target_distance, t);
    from->aperture = lerpf(from->aperture, to->aperture, t);
    from->focus_distance = lerpf(from->focus_distance, to->focus_distance, t);
    from->sensor_width_mm = lerpf(from->sensor_width_mm, to->sensor_width_mm, t);
    from->sensor_height_mm = lerpf(from->sensor_height_mm, to->sensor_height_mm, t);
    from->shutter_speed = lerpf(from->shutter_speed, to->shutter_speed, t);
    from->iso = lerpf(from->iso, to->iso, t);
    from->near_clip = lerpf(from->near_clip, to->near_clip, t);
    from->far_clip = lerpf(from->far_clip, to->far_clip, t);
    from->ortho_width = lerpf(from->ortho_width, to->ortho_width, t);
    from->overscan = lerpf(from->overscan, to->overscan, t);

    uint32_t flags = from->flags;
    if (t >= 0.5f) flags = to->flags;
    if (from_physical && to_physical) {
        from->focal_length_mm = lerpf(from->focal_length_mm, to->focal_length_mm, t);
        from->fov_y = effective_fov_y(*from);
        flags |= AGES_CAMERA_POSE_PHYSICAL;
    } else {
        from->fov_y = lerpf(fov_a, fov_b, t);
        from->focal_length_mm = 0.0f;
        flags &= ~static_cast<uint32_t>(AGES_CAMERA_POSE_PHYSICAL);
    }
    from->flags = flags;
    from->active_rig = to->active_rig;  // the newest rig, as the header says
}
