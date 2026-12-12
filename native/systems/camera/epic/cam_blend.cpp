// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Core/BlendCameraNode.cpp and Private/Nodes/Blends/
//             {Pop,Linear,Smooth,Easing,Simple,LocationRotation,Orbit,Reverse}BlendCameraNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::clampf;
using ages::camera::dpow2;
using ages::camera::lerpf;

namespace {

float ease_in(int family, float t)
{
    switch (family) {
    case 0: return 1.0f - dm::cos(t * dm::kPi * 0.5f);             // sine
    case 1: return t * t;                                          // quad
    case 2: return t * t * t;                                      // cubic
    default: return t <= 0.0f ? 0.0f : dpow2(10.0f * (t - 1.0f));  // expo
    }
}

float simple_factor(int32_t type, int32_t easing, float t)
{
    switch (type) {
    case AGES_CAMERA_BLEND_LINEAR: return t;
    case AGES_CAMERA_BLEND_SMOOTH: return t * t * (3.0f - 2.0f * t);
    case AGES_CAMERA_BLEND_SMOOTHER: return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    case AGES_CAMERA_BLEND_EASING: return ages_camera_epic_easing(easing, t);
    default: return 1.0f;  // pop
    }
}

float time_factor(const ages_camera_blend* blend, float time)
{
    return blend->duration > 0.0f ? clampf(time / blend->duration, 0.0f, 1.0f) : 1.0f;
}

}  // namespace

float ages_camera_epic_easing(int32_t easing, float t)
{
    t = clampf(t, 0.0f, 1.0f);
    if (easing <= AGES_CAMERA_EASING_LINEAR || easing >= AGES_CAMERA_EASING_COUNT) return t;
    const int family = (easing - 1) / 3;
    const int mode = (easing - 1) % 3;  // 0 in, 1 out, 2 in-out
    if (mode == 0) return ease_in(family, t);
    if (mode == 1) return 1.0f - ease_in(family, 1.0f - t);
    return t < 0.5f ? 0.5f * ease_in(family, 2.0f * t) : 1.0f - 0.5f * ease_in(family, 2.0f - 2.0f * t);
}

float ages_camera_epic_blend_step(const ages_camera_blend* blend, float* time, float dt, uint32_t* out_finished)
{
    *time += dt;
    const bool finished = blend->type == AGES_CAMERA_BLEND_POP || *time >= blend->duration;
    if (finished && *time > blend->duration) *time = blend->duration > 0.0f ? blend->duration : 0.0f;
    *out_finished = finished ? 1u : 0u;

    if (finished) return 1.0f;
    const bool reverse = (blend->flags & AGES_CAMERA_BLEND_REVERSE) != 0;
    const float t = reverse ? 1.0f - time_factor(blend, *time) : time_factor(blend, *time);
    float factor;
    if (blend->type == AGES_CAMERA_BLEND_LOCATION_ROTATION) {
        const float l = ages_camera_epic_easing(blend->sub_location, t);
        const float r = ages_camera_epic_easing(blend->sub_rotation, t);
        factor = l < r ? l : r;  // "full" only when both are
    } else if (blend->type == AGES_CAMERA_BLEND_ORBIT) {
        factor = simple_factor(blend->sub_location, blend->easing, t);
    } else {
        factor = simple_factor(blend->type, blend->easing, t);
    }
    factor = clampf(factor, 0.0f, 1.0f);
    return reverse ? 1.0f - factor : factor;
}

void ages_camera_epic_blend_apply(const ages_space* space, const ages_camera_blend* blend, float factor, float time, float aspect,
                                  const ages_camera_epic_context* context, ages_camera_pose* into,
                                  const ages_camera_pose* entry_pose)
{
    if (factor >= 1.0f) {
        *into = *entry_pose;
        return;
    }
    const ages_camera_pose from = *into;
    ages_camera_epic_pose_lerp(space, into, entry_pose, factor, aspect);

    if (blend->type == AGES_CAMERA_BLEND_LOCATION_ROTATION) {
        const float t = time_factor(blend, time);
        const float l = ages_camera_epic_easing(blend->sub_location, t);
        const float r = ages_camera_epic_easing(blend->sub_rotation, t);
        ages_camera_pose rotated = from;
        ages_camera_epic_pose_lerp(space, &rotated, entry_pose, r, aspect);
        into->rotation = rotated.rotation;
        into->position = dm::lerp(from.position, entry_pose->position, l);
        return;
    }
    if (blend->type == AGES_CAMERA_BLEND_ORBIT && context != nullptr) {
        // Swing around the target instead of cutting through it: lerp the
        // direction and the distance from the pivot separately.
        ages_vec3 pivot = context->pivot.pos;
        if (context->target_count > 0 && context->targets != nullptr) pivot = context->targets[0].position;
        const ages_vec3 a = dm::sub(from.position, pivot);
        const ages_vec3 b = dm::sub(entry_pose->position, pivot);
        const ages_vec3 mixed = dm::lerp(dm::normalize(a), dm::normalize(b), factor);
        if (dm::length_sq(mixed) > 1.0e-8f) {
            const float distance = lerpf(dm::length(a), dm::length(b), factor);
            into->position = dm::add(pivot, dm::scale(dm::normalize(mixed), distance));
        }
    }
}
