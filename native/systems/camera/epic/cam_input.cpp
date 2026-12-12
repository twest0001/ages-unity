// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Nodes/Input/{Input2D,InputAccumulator2D,DrivenControlRotation}CameraNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Look input accumulates into a control rotation, from a host variable instead
// of an input action.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

using ages::camera::clampf;
using ages::camera::wrap_pi;

void ages_camera_epic_input_rotate(const ages_camera_node* node, ages_camera_epic_node_context* nc)
{
    const uint32_t id = node->i[0] != 0 ? static_cast<uint32_t>(node->i[0])
                                        : ages_name_id(AGES_CAMERA_VARNAME_LOOK_INPUT);
    const ages_camera_epic_variable* input =
        ages_camera_epic_find_variable(nc->context, nc->view_variables, nc->view_variable_count, id);

    float yaw = input ? input->value[0] : 0.0f;
    float pitch = input ? input->value[1] : 0.0f;
    if (!(node->flags & AGES_CAMERA_INPUT_ABSOLUTE)) {
        yaw *= node->p[0] * nc->dt;
        pitch *= node->p[1] * nc->dt;
    } else if (!(nc->dt > 0.0f)) {
        yaw = pitch = 0.0f;
    }
    if (node->flags & AGES_CAMERA_INPUT_INVERT_YAW) yaw = -yaw;
    if (node->flags & AGES_CAMERA_INPUT_INVERT_PITCH) pitch = -pitch;

    ages_vec3 r = *nc->control_rotation;
    r.x = wrap_pi(r.x + yaw);
    r.y += pitch;

    const float limit = 89.9f * ages::camera::kDegToRad;
    float pitch_min = -limit, pitch_max = limit;
    if (node->p[2] != node->p[3]) {
        pitch_min = clampf(node->p[2], -limit, limit);
        pitch_max = clampf(node->p[3], -limit, limit);
    }
    r.y = clampf(r.y, pitch_min, pitch_max);
    if (node->p[4] != node->p[5]) r.x = clampf(r.x, node->p[4], node->p[5]);
    *nc->control_rotation = r;
}
