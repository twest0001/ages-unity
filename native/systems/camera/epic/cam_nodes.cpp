// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Nodes/Common/{Offset,SetLocation,SetRotation,BoomArm,DampenPosition,DampenRotation,
//             LensParameters,Filmback,ClippingPlanes,Orthographic,BodyParameters,AutoFocus}CameraNode.cpp,
//           Private/Nodes/Input/AutoRotateInput2DCameraNode.cpp,
//             Private/Nodes/Attach/AttachToPlayerPawnCameraNode.cpp, Private/Math/CameraNodeSpaceMath.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Offsets are {right, up, forward} (the source uses {forward, right, up}).
//
// Node state:
//   DAMPEN_POSITION  u[0] started; f[0-2] x forward/lateral/vertical, f[3-5] x',
//                    f[6-8] previous location, f[9-11] previous lag
//   DAMPEN_ROTATION  u[0] started; f[0-2] x yaw/pitch/roll, f[3-5] x', f[6-8] previous rotation
//   BOOM_ARM         u[0] started; f[0] cumulative pull, f[1-3] last pivot, f[4-11] interpolator

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::datan;
using ages::camera::wrap_pi;

namespace {

float* xyz(float* f, int at) { return f + at; }
ages_vec3 load(const float* f) { return ages_vec3{f[0], f[1], f[2]}; }
void store(float* f, ages_vec3 v) { f[0] = v.x; f[1] = v.y; f[2] = v.z; }

ages_quat control_quat(const ages_camera_epic_node_context* nc)
{
    return ages_camera_epic_quat_from_rotation(nc->space, *nc->control_rotation);
}

// The rotation of an offset space (identity for the world).
ages_quat space_frame(const ages_camera_epic_node_context* nc, const ages_camera_pose* pose, int32_t space)
{
    switch (space) {
    case AGES_CAMERA_SPACE_CAMERA: return pose->rotation;
    case AGES_CAMERA_SPACE_PIVOT: return nc->context->pivot.rot;
    case AGES_CAMERA_SPACE_CONTROL: return control_quat(nc);
    default: return dm::quat_identity();
    }
}

void offset(const ages_camera_node* node, const ages_camera_epic_node_context* nc, ages_camera_pose* pose)
{
    const int32_t space = node->i[0];
    const ages_quat frame = space_frame(nc, pose, space);
    pose->position = dm::add(pose->position, ages_camera_epic_to_host(nc->space, frame, load(&node->p[0])));
    const ages_quat delta = ages_camera_epic_quat_from_rotation(nc->space, load(&node->p[3]));
    if (space == AGES_CAMERA_SPACE_CAMERA) {
        pose->rotation = dm::quat_mul(pose->rotation, delta);
    } else {  // rotate in the space's frame: frame * delta * frame^-1 * rotation
        pose->rotation = dm::quat_mul(dm::quat_mul(frame, dm::quat_mul(delta, dm::quat_conjugate(frame))), pose->rotation);
    }
    pose->rotation = dm::quat_normalize(pose->rotation);
}

void set_location(const ages_camera_node* node, const ages_camera_epic_node_context* nc, ages_camera_pose* pose)
{
    const int32_t space = node->i[0];
    const ages_vec3 local = ages_camera_epic_to_host(nc->space, space_frame(nc, pose, space), load(&node->p[0]));
    if (space == AGES_CAMERA_SPACE_CAMERA) pose->position = dm::add(pose->position, local);
    else if (space == AGES_CAMERA_SPACE_WORLD) pose->position = local;
    else pose->position = dm::add(nc->context->pivot.pos, local);
}

void set_rotation(const ages_camera_node* node, const ages_camera_epic_node_context* nc, ages_camera_pose* pose)
{
    const ages_quat r = ages_camera_epic_quat_from_rotation(nc->space, load(&node->p[0]));
    pose->rotation = dm::quat_normalize(dm::quat_mul(space_frame(nc, pose, node->i[0]), r));
}

void boom_arm(const ages_camera_node* node, ages_camera_epic_node_context* nc, ages_camera_epic_node_state* state,
              ages_camera_pose* pose)
{
    ages_vec3 angles = {nc->control_rotation->x, nc->control_rotation->y, 0.0f};
    if (node->flags & AGES_CAMERA_BOOM_ADDITIVE_ROTATION) {
        const ages_vec3 base = ages_camera_epic_rotation_from_quat(nc->space, pose->rotation);
        angles = ages_vec3{base.x + angles.x, base.y + angles.y, base.z};
    }
    const ages_quat rot = ages_camera_epic_quat_from_rotation(nc->space, angles);
    const ages_vec3 pivot = pose->position;
    const ages_vec3 boom = load(&node->p[0]);
    ages_vec3 position = dm::add(pivot, ages_camera_epic_to_host(nc->space, rot, boom));

    // The "pull": how far the pivot has moved along the arm. The interpolator
    // brings it back to zero, which gives the rubber-band effect.
    const float length = dm::length(boom);
    if (node->i[0] != AGES_CAMERA_INTERP_NONE && length > 0.0f) {
        const ages_vec3 forward = dm::quat_rotate(rot, nc->space->forward);
        const bool first = (nc->flags & AGES_CAMERA_EPIC_FIRST_FRAME) != 0 || state->u[0] == 0;
        ages_camera_epic_interp interp;
        __builtin_memcpy(&interp, &state->f[4], sizeof(interp));
        if (first) {
            ages_camera_epic_interp_init(&interp, node->i[0], node->p[5], node->p[6], node->p[7]);
            state->f[0] = 0.0f;
            state->u[0] = 1;
        } else if (!(nc->flags & AGES_CAMERA_EPIC_CUT)) {
            const float pull_this_frame = dm::dot(dm::sub(pivot, load(&state->f[1])), forward);
            float pull = state->f[0] + pull_this_frame;
            ages_camera_epic_interp_reset(&interp, pull, 0.0f);
            pull = ages_camera_epic_interp_run(&interp, nc->dt, 0);
            if (pull < 0.0f && node->p[3] > 0.0f) pull = pull < -length * node->p[3] ? -length * node->p[3] : pull;
            else if (pull > 0.0f && node->p[4] > 0.0f) pull = pull > length * node->p[4] ? length * node->p[4] : pull;
            position = dm::sub(position, dm::scale(forward, pull));
            state->f[0] = pull;
        } else {  // camera cut: reuse last frame's pull
            position = dm::sub(position, dm::scale(forward, state->f[0]));
        }
        store(xyz(state->f, 1), pivot);
        __builtin_memcpy(&state->f[4], &interp, sizeof(interp));
    }

    pose->position = position;
    pose->rotation = rot;
    nc->joint_pivot = pivot;
    nc->has_joint = 1;
}

void dampen_position(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                     ages_camera_epic_node_state* state, ages_camera_pose* pose)
{
    const ages_vec3 target = pose->position;
    ages_vec3 next = target;
    const bool first = (nc->flags & AGES_CAMERA_EPIC_FIRST_FRAME) != 0 || state->u[0] == 0;
    const float meters = nc->space->meters_per_unit > 0.0f ? nc->space->meters_per_unit : 1.0f;
    if (!first && (nc->flags & AGES_CAMERA_EPIC_CUT)) {
        next = dm::sub(target, load(&state->f[9]));
    } else if (!first && !(nc->dt > 0.0f)) {
        next = load(&state->f[6]);
    } else if (!first) {
        const ages_quat frame = space_frame(nc, pose, node->i[0]);
        const ages_vec3 axes[3] = {dm::quat_rotate(frame, nc->space->forward), dm::quat_rotate(frame, nc->space->right),
                                   dm::quat_rotate(frame, nc->space->up)};
        const ages_vec3 previous = load(&state->f[6]);
        const ages_vec3 lag = dm::sub(target, previous);
        next = previous;
        for (int i = 0; i < 3; ++i) {
            const float distance = dm::dot(lag, axes[i]);
            // The damper works in metres.
            ages_camera_epic_critical_damper(node->p[i], &state->f[i], &state->f[3 + i],
                                             distance * meters - state->f[i], nc->dt);
            next = dm::add(next, dm::scale(axes[i], distance - state->f[i] / meters));
        }
        store(xyz(state->f, 9), dm::sub(target, next));
    }
    state->u[0] = 1;
    store(xyz(state->f, 6), next);
    pose->position = next;
}

void dampen_rotation(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                     ages_camera_epic_node_state* state, ages_camera_pose* pose)
{
    const ages_vec3 ideal = ages_camera_epic_rotation_from_quat(nc->space, pose->rotation);
    ages_vec3 next = ideal;
    const bool first = (nc->flags & AGES_CAMERA_EPIC_FIRST_FRAME) != 0 || state->u[0] == 0;
    if (!first) {
        if (!(nc->flags & AGES_CAMERA_EPIC_CUT) && nc->dt > 0.0f) {
            const ages_vec3 previous = load(&state->f[6]);
            const float delta[3] = {wrap_pi(previous.x - ideal.x), wrap_pi(previous.y - ideal.y),
                                    wrap_pi(previous.z - ideal.z)};
            for (int i = 0; i < 3; ++i) {
                ages_camera_epic_critical_damper(node->p[i], &state->f[i], &state->f[3 + i], delta[i] - state->f[i],
                                                 nc->dt);
            }
        }
        next = ages_vec3{ideal.x + state->f[0], ideal.y + state->f[1], ideal.z + state->f[2]};
        pose->rotation = ages_camera_epic_quat_from_rotation(nc->space, next);
    }
    state->u[0] = 1;
    store(xyz(state->f, 6), next);
}

void lens(const ages_camera_node* node, const ages_camera_epic_node_context* nc, ages_camera_pose* pose)
{
    const float* p = node->p;
    const uint32_t f = node->flags;
    if (f & AGES_CAMERA_LENS_SENSOR) {
        pose->sensor_width_mm = p[4];
        pose->sensor_height_mm = p[5];
    }
    if (f & AGES_CAMERA_LENS_FOV) {
        float fov = p[0];
        if (nc->fov_axis == AGES_CAMERA_FOV_HORIZONTAL && nc->aspect > 0.0f) {
            float s, c;
            dm::sincos(fov * 0.5f, &s, &c);
            if (c > 1.0e-6f) fov = 2.0f * datan(s / c / nc->aspect);
        }
        pose->fov_y = fov;
        pose->focal_length_mm = 0.0f;
        pose->flags &= ~static_cast<uint32_t>(AGES_CAMERA_POSE_PHYSICAL);
    }
    if ((f & AGES_CAMERA_LENS_FOCAL) && p[1] > 0.0f) {
        pose->focal_length_mm = p[1];
        pose->flags |= AGES_CAMERA_POSE_PHYSICAL;
    }
    if ((pose->flags & AGES_CAMERA_POSE_PHYSICAL) && pose->focal_length_mm > 0.0f) {
        pose->fov_y = 2.0f * datan(pose->sensor_height_mm / (2.0f * pose->focal_length_mm));
    }
    if (f & AGES_CAMERA_LENS_APERTURE) pose->aperture = p[2];
    if (f & AGES_CAMERA_LENS_FOCUS) pose->focus_distance = p[3];
    if (f & AGES_CAMERA_LENS_CLIP) {
        pose->near_clip = p[6];
        pose->far_clip = p[7];
    }
    if (f & AGES_CAMERA_LENS_ORTHO) {
        pose->ortho_width = p[8];
        if (p[8] > 0.0f) pose->flags |= AGES_CAMERA_POSE_ORTHOGRAPHIC;
        else pose->flags &= ~static_cast<uint32_t>(AGES_CAMERA_POSE_ORTHOGRAPHIC);
    }
    if (f & AGES_CAMERA_LENS_EXPOSURE) {
        pose->shutter_speed = p[9];
        pose->iso = p[10];
    }
    if (f & AGES_CAMERA_LENS_OVERSCAN) pose->overscan = p[11];
}

// AutoRotateInput2DCameraNode: when the control rotation has been left alone for
// a while, turn it toward the pivot's forward or the direction of movement.
// State: u[0] started, u[1] rotating; f[0-1] last yaw/pitch, f[2] wait left,
// f[3-10] interpolator.
void auto_rotate(const ages_camera_node* node, ages_camera_epic_node_context* nc, ages_camera_epic_node_state* state)
{
    constexpr float kSnap = 0.5f * ages::camera::kDegToRad;
    const bool yaw = (node->flags & 1u) != 0, pitch = (node->flags & 2u) != 0;
    ages_vec3* control = nc->control_rotation;
    float* f = state->f;
    const auto deactivate = [&] {
        if (state->u[1]) {
            state->u[1] = 0;
            f[2] = node->p[0];
        }
    };
    if (!state->u[0] || (nc->flags & AGES_CAMERA_EPIC_FIRST_FRAME)) {
        state->u[0] = 1;
        state->u[1] = 0;
        f[0] = control->x;
        f[1] = control->y;
        f[2] = node->p[0];
    }
    const float yaw_change = ages::camera::absf(wrap_pi(control->x - f[0]));
    const float pitch_change = ages::camera::absf(control->y - f[1]);
    f[0] = control->x;
    f[1] = control->y;
    if (!yaw && !pitch) return deactivate();
    if ((yaw && yaw_change > 0.0f && yaw_change >= node->p[1]) || (pitch && pitch_change > 0.0f && pitch_change >= node->p[1]))
        return deactivate();

    ages_vec3 direction = dm::quat_rotate(nc->context->pivot.rot, nc->space->forward);
    if (node->i[1] == AGES_CAMERA_AUTO_ROTATE_VELOCITY) {
        if (!(dm::length_sq(nc->context->velocity) > 1.0e-8f)) return deactivate();
        direction = dm::normalize(nc->context->velocity);
    }
    const float target_yaw = dm::atan2(dm::dot(direction, nc->space->right), dm::dot(direction, nc->space->forward));
    const float target_pitch = ages::camera::dasin(dm::dot(direction, nc->space->up));
    const float delta_yaw = yaw ? wrap_pi(target_yaw - control->x) : 0.0f;
    const float delta_pitch = pitch ? wrap_pi(target_pitch - control->y) : 0.0f;
    if (ages::camera::absf(delta_yaw) < kSnap && ages::camera::absf(delta_pitch) < kSnap) return deactivate();

    if (f[2] > 0.0f) {
        f[2] -= nc->dt;
        if (f[2] > 0.0f) return;
    }

    // Interpolate the length of the remaining (yaw, pitch) vector down to zero.
    ages_camera_epic_interp interp;
    __builtin_memcpy(&interp, &f[3], sizeof(interp));
    if (!state->u[1]) {
        ages_camera_epic_interp_init(&interp, node->i[0], node->p[2], node->p[3], node->p[4]);
        state->u[1] = 1;
    }
    const float magnitude = dm::sqrt(delta_yaw * delta_yaw + delta_pitch * delta_pitch);
    ages_camera_epic_interp_reset(&interp, magnitude, 0.0f);
    const float left = ages_camera_epic_interp_run(&interp, nc->dt, 0);
    __builtin_memcpy(&f[3], &interp, sizeof(interp));
    const float done = 1.0f - left / magnitude;
    control->x = wrap_pi(control->x + delta_yaw * done);
    control->y += delta_pitch * done;
    f[0] = control->x;  // our own change must not count as input
    f[1] = control->y;
    if (left < 1.0e-4f) deactivate();
}

// AutoFocusCameraNode: focus on the target distance, damped (p0 = 0: at once).
// State: u[0] started; f[0-1] the damper, f[2] the last focus distance.
void auto_focus(const ages_camera_node* node, const ages_camera_epic_node_context* nc, ages_camera_epic_node_state* state,
                ages_camera_pose* pose)
{
    const float target = pose->target_distance > 0.0f ? pose->target_distance
                                                      : dm::distance(pose->position, nc->context->pivot.pos);
    float* f = state->f;
    if (!state->u[0] || (nc->flags & (AGES_CAMERA_EPIC_FIRST_FRAME | AGES_CAMERA_EPIC_CUT))) {
        state->u[0] = 1;
        f[0] = f[1] = 0.0f;
        f[2] = target;
    } else if (nc->dt > 0.0f) {
        ages_camera_epic_critical_damper(node->p[0], &f[0], &f[1], (target - f[2]) - f[0], nc->dt);
        f[2] = target - f[0];
    }
    pose->focus_distance = f[2];
}

}  // namespace

void ages_camera_epic_bind_node(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                ages_camera_node* out)
{
    *out = *node;
    for (uint32_t b = 0; b < node->bind_count && b < 4; ++b) {
        const ages_camera_epic_variable* v = ages_camera_epic_find_variable(
            nc->context, nc->view_variables, nc->view_variable_count, node->bind_variable[b]);
        if (v == nullptr) continue;
        uint32_t n = 1;
        if (v->type == AGES_CAMERA_VAR_VEC2) n = 2;
        if (v->type == AGES_CAMERA_VAR_VEC3 || v->type == AGES_CAMERA_VAR_ROTATION) n = 3;
        for (uint32_t i = 0; i < n && node->bind_slot[b] + i < 24; ++i) out->p[node->bind_slot[b] + i] = v->value[i];
    }
}

void ages_camera_epic_run_node(const ages_camera_node* authored, ages_camera_epic_node_context* nc,
                               ages_camera_epic_node_state* state, ages_camera_pose* pose)
{
    ages_camera_node node;
    ages_camera_epic_bind_node(authored, nc, &node);
    switch (node.type) {
    case AGES_CAMERA_NODE_OFFSET: offset(&node, nc, pose); break;
    case AGES_CAMERA_NODE_SET_LOCATION: set_location(&node, nc, pose); break;
    case AGES_CAMERA_NODE_SET_ROTATION: set_rotation(&node, nc, pose); break;
    case AGES_CAMERA_NODE_ATTACH:
        if (node.flags & AGES_CAMERA_ATTACH_LOCATION) {
            pose->position = dm::add(nc->context->pivot.pos,
                                     ages_camera_epic_to_host(nc->space, nc->context->pivot.rot, load(&node.p[0])));
        }
        if (node.flags & AGES_CAMERA_ATTACH_ROTATION) pose->rotation = nc->context->pivot.rot;
        break;
    case AGES_CAMERA_NODE_BOOM_ARM: boom_arm(&node, nc, state, pose); break;
    case AGES_CAMERA_NODE_INPUT_ROTATE: ages_camera_epic_input_rotate(&node, nc); break;
    case AGES_CAMERA_NODE_DAMPEN_POSITION: dampen_position(&node, nc, state, pose); break;
    case AGES_CAMERA_NODE_DAMPEN_ROTATION: dampen_rotation(&node, nc, state, pose); break;
    case AGES_CAMERA_NODE_LENS: lens(&node, nc, pose); break;
    case AGES_CAMERA_NODE_FRAMING_DOLLY:
    case AGES_CAMERA_NODE_FRAMING_PANNING: ages_camera_epic_run_framing(&node, nc, state, pose); break;
    case AGES_CAMERA_NODE_SHAKE: ages_camera_epic_run_shake_node(&node, nc, state, pose); break;
    case AGES_CAMERA_NODE_AUTO_ROTATE: auto_rotate(&node, nc, state); break;
    case AGES_CAMERA_NODE_AUTO_FOCUS: auto_focus(&node, nc, state, pose); break;
    // COLLISION_PUSH is run by the stack.
    default: break;
    }
}
