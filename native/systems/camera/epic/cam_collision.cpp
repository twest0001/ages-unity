// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Nodes/Collision/CollisionPushCameraNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The sweep itself is the host's: collision_query describes it, collision_apply
// is UpdatePushFactor with the answer.
//
// Node state: f[0] last push, f[1] last damped push, u[0] direction (0 pushing,
// 1 pulling), f[2-9] push interpolator, f[10-17] pull interpolator.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;

namespace {
constexpr float kSmallNumber = 1e-8f;  // UE_SMALL_NUMBER
}

extern "C" uint32_t ages_camera_epic_collision_query(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                                     const ages_camera_pose* pose, ages_camera_query* out)
{
    const float radius = node->p[0];
    if (!(radius > 0.0f) || !nc->context) return 0;

    ages_vec3 safe = nc->context->pivot.pos;
    if (node->i[0] == AGES_CAMERA_COLLISION_SAFE_JOINT && nc->has_joint) safe = nc->joint_pivot;

    ages_quat frame = dm::quat_identity();
    switch (node->i[1]) {
    case AGES_CAMERA_SPACE_CAMERA: frame = pose->rotation; break;
    case AGES_CAMERA_SPACE_PIVOT: frame = nc->context->pivot.rot; break;
    case AGES_CAMERA_SPACE_CONTROL: frame = ages_camera_epic_quat_from_rotation(nc->space, *nc->control_rotation); break;
    default: break;
    }
    safe = dm::add(safe, ages_camera_epic_to_host(nc->space, frame, ages_vec3{node->p[1], node->p[2], node->p[3]}));

    if (!(dm::distance(safe, pose->position) > 1e-4f)) return 0;
    out->start = safe;
    out->end = pose->position;
    out->radius = radius;
    out->mask = node->query_mask;
    return 1;
}

extern "C" float ages_camera_epic_collision_apply(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                                  ages_camera_epic_node_state* state, uint32_t found_hit, float push,
                                                  ages_vec3 safe_position, ages_camera_pose* pose)
{
    const float current = found_hit ? ages::camera::clampf(push, 0.0f, 1.0f) : 0.0f;
    float last = state->f[0];
    float last_damped = state->f[1];

    // Not pushed last frame and no reason to push now.
    if (!found_hit && last_damped < kSmallNumber) {
        state->u[0] = 0;
        state->f[0] = state->f[1] = 0.0f;
        return 0.0f;
    }

    uint32_t direction = state->u[0];
    if (last < current) direction = 0;
    else if (last > current) direction = 1;

    const int base = direction == 0 ? 2 : 10;
    const int32_t type = direction == 0 ? node->i[2] : node->i[3];
    const float* abc = &node->p[direction == 0 ? 4 : 7];

    ages_camera_epic_interp interp;
    __builtin_memcpy(&interp, &state->f[base], sizeof(interp));
    if (interp.type != type) ages_camera_epic_interp_init(&interp, type, abc[0], abc[1], abc[2]);
    interp.a = abc[0];
    interp.b = abc[1];
    interp.c = abc[2];
    ages_camera_epic_interp_reset(&interp, last_damped, current);
    const uint32_t cut = (nc->flags & (AGES_CAMERA_EPIC_FIRST_FRAME | AGES_CAMERA_EPIC_CUT)) != 0;
    const float damped = ages_camera_epic_interp_run(&interp, nc->dt, cut);
    __builtin_memcpy(&state->f[base], &interp, sizeof(interp));

    if (damped > 0.0f) pose->position = dm::lerp(pose->position, safe_position, damped);

    state->f[0] = current;
    state->f[1] = damped;
    state->u[0] = direction;
    return damped;
}
