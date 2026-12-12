// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The per-frame RANGE work and the read-backs. This file sequences the ported
// maths (epic/); it allocates nothing and writes only its item and that item's
// instance.
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {
namespace {

float ease(int32_t kind, float a)
{
    switch (kind) {
    case AGES_EASE_LINEAR: return a;
    case AGES_EASE_SINUSOIDAL: return 0.5f - 0.5f * dmath::cos(dmath::kPi * a);
    case AGES_EASE_QUAD_IN_OUT:
    case AGES_EASE_CUBIC_IN_OUT:
    case AGES_EASE_QUARTIC_IN_OUT:
    case AGES_EASE_QUINTIC_IN_OUT: {
        const int power = kind == AGES_EASE_QUAD_IN_OUT ? 2 : kind == AGES_EASE_CUBIC_IN_OUT ? 3
                          : kind == AGES_EASE_QUARTIC_IN_OUT ? 4 : 5;
        const float x = a < 0.5f ? 2.0f * a : 2.0f - 2.0f * a;
        float p = 1.0f;
        for (int i = 0; i < power; ++i) p *= x;
        return a < 0.5f ? 0.5f * p : 1.0f - 0.5f * p;
    }
    default: return a * a * (3.0f - 2.0f * a);  // cubic and hermite
    }
}

// 0..1 strength of a body's hit reaction now.
float react_envelope(const BodyRt& b)
{
    if (!b.react_active) return 0.0f;
    const float t = b.react_time;
    if (t < b.react_attack) return t / b.react_attack;
    if (t <= b.react_attack + b.react_hold) return 1.0f;
    if (!(b.react_release > 0.0f)) return 0.0f;
    const float e = 1.0f - (t - b.react_attack - b.react_hold) / b.react_release;
    return e > 0.0f ? e : 0.0f;
}

void advance(BodyRt& b, float dt)
{
    if (b.ramp_time < b.ramp_duration) {
        b.ramp_time += dt;
        const float a = b.ramp_time < b.ramp_duration ? b.ramp_time / b.ramp_duration : 1.0f;
        b.ramp_value = b.ramp_from + (b.ramp_to - b.ramp_from) * ease(b.ramp_ease, a);
    }
    if (b.react_active) {
        b.react_time += dt;
        if (b.react_time > b.react_attack + b.react_hold + b.react_release) b.react_active = 0;
    }
}

struct Commands {
    ages_phys_body_cmd* out;
    uint32_t count;

    // The caller checked the capacity (AGES_PHYSANIM_COMMANDS_PER_BODY).
    ages_phys_body_cmd& add(ages_phys_body body, int32_t kind)
    {
        ages_phys_body_cmd& c = out[count++];
        memset(&c, 0, sizeof(c));
        c.body = body;
        c.kind = kind;
        c.q = dmath::quat_identity();
        return c;
    }
    void vector(ages_phys_body body, int32_t kind, const ages_vec3& v, uint32_t flags = 0)
    {
        ages_phys_body_cmd& c = add(body, kind);
        c.v = v;
        c.flags = flags;
    }
    void integer(ages_phys_body body, int32_t kind, int32_t i, uint32_t mask = 0)
    {
        ages_phys_body_cmd& c = add(body, kind);
        c.i = i;
        c.mask = mask;
    }
    void transform(ages_phys_body body, int32_t kind, const ages_transform& t)
    {
        ages_phys_body_cmd& c = add(body, kind);
        c.p = t.pos;
        c.q = t.rot;
    }
};

bool nonzero(const ages_vec3& v) { return v.x != 0.0f || v.y != 0.0f || v.z != 0.0f; }

struct Frame {
    const AssetView& view;
    Instance& inst;
    ages_physanim_pre_item& item;
    ages_transform s2w;
    ages_vec3 gravity;  // SIM space
    epic::SpaceMotion motion;
    bool world_mode, reset, teleport;
};

void body_commands(Frame& f, uint32_t i, Commands& cmds)
{
    const ages_physanim_body_def& def = f.view.bodies[i];
    BodyRt& b = f.inst.bodies[i];
    const ages_phys_body handle = f.inst.body_handles[i];
    const ages_phys_body_state* state = f.item.body_states ? &f.item.body_states[i] : nullptr;
    const ages_transform bone = bone_in_sim(f.inst, f.item.component, f.item.pose_model, def.bone);

    advance(b, f.item.dt);

    const int32_t movement = b.modifier.movement == AGES_PHYSANIM_MOVEMENT_DEFAULT ? def.movement : b.modifier.movement;
    int32_t type = movement == AGES_PHYSANIM_MOVEMENT_KINEMATIC ? AGES_PHYS_BODY_KINEMATIC : AGES_PHYS_BODY_DYNAMIC;
    if (b.react_active && b.react_weight > 0.0f) type = AGES_PHYS_BODY_DYNAMIC;  // a hit frees a kinematic body
    const bool newly_simulated = type == AGES_PHYS_BODY_DYNAMIC && b.sent_type == AGES_PHYS_BODY_KINEMATIC;
    if (type != b.sent_type) cmds.integer(handle, AGES_PHYS_CMD_SET_TYPE, type);
    const int32_t ccd = (b.modifier.flags & AGES_PHYSANIM_MODIFIER_CCD) ? int32_t(AGES_PHYS_BODY_CCD) : 0;
    if (ccd != b.sent_ccd) cmds.integer(handle, AGES_PHYS_CMD_SET_FLAGS, ccd, AGES_PHYS_BODY_CCD);
    const int32_t group = (b.modifier.flags & AGES_PHYSANIM_MODIFIER_COLLISION) ? f.inst.desc.collision_group : -1;
    if (group != b.sent_group) cmds.integer(handle, AGES_PHYS_CMD_SET_COLLISION_GROUP, group);
    b.sent_type = type;
    b.sent_ccd = ccd;
    b.sent_group = group;

    if (f.reset) {
        cmds.transform(handle, AGES_PHYS_CMD_SET_TRANSFORM, bone);
        if (type == AGES_PHYS_BODY_DYNAMIC) {
            cmds.vector(handle, AGES_PHYS_CMD_SET_LINEAR_VELOCITY, dmath::v3(0, 0, 0));
            cmds.vector(handle, AGES_PHYS_CMD_SET_ANGULAR_VELOCITY, dmath::v3(0, 0, 0));
        }
    } else if (f.teleport && f.world_mode && state && f.inst.has_previous_component) {
        // Carry the body rigidly with the character.
        const ages_transform delta = rigid_mul(f.item.component, rigid_inverse(f.inst.previous_component));
        cmds.transform(handle, AGES_PHYS_CMD_SET_TRANSFORM, rigid_mul(delta, state->transform));
    }

    if (type == AGES_PHYS_BODY_KINEMATIC) {
        ages_transform target = bone;
        if (b.has_kinematic_target)
            target = epic::kinematic_target(b.modifier.kinematic_target_space, b.kinematic_target, bone, f.item.component,
                                            f.s2w);
        cmds.transform(handle, AGES_PHYS_CMD_SET_KINEMATIC_TARGET, target);
        b.impulse_pending = 0;
    } else {
        if (newly_simulated && b.has_previous && !f.reset && !f.teleport) {
            ages_vec3 linear, angular;
            epic::target_velocity(b.previous_bone, bone, f.item.dt, 1.0f, 1.0f, &linear, &angular);
            cmds.vector(handle, AGES_PHYS_CMD_SET_LINEAR_VELOCITY, linear);
            cmds.vector(handle, AGES_PHYS_CMD_SET_ANGULAR_VELOCITY, angular);
        }
        // World mode: phys applies gravity; local worlds have none.
        ages_vec3 linear = f.world_mode
                               ? epic::gravity_multiplier_acceleration(f.gravity, b.modifier.gravity_multiplier)
                               : dmath::scale(f.gravity, b.modifier.gravity_multiplier);
        ages_vec3 angular = dmath::v3(0, 0, 0);
        if (!f.world_mode && state) {
            const ages_vec3 com = dmath::add(
                state->transform.pos,
                dmath::quat_rotate(state->transform.rot, body_center_of_mass(f.view, i, f.inst.desc.scale)));
            ages_vec3 frame_linear, frame_angular;
            epic::space_body_acceleration(f.motion, f.inst.space, com, state->linear_velocity, def.linear_damping,
                                          def.angular_damping, &frame_linear, &frame_angular);
            linear = dmath::add(linear, frame_linear);
            angular = frame_angular;
        }
        if (nonzero(linear)) cmds.vector(handle, AGES_PHYS_CMD_ADD_FORCE, linear, AGES_PHYS_CMD_ACCELERATION);
        if (nonzero(angular)) cmds.vector(handle, AGES_PHYS_CMD_ADD_TORQUE, angular, AGES_PHYS_CMD_ACCELERATION);
        if (b.impulse_pending) {
            const ages_transform w2s = rigid_inverse(f.s2w);
            ages_phys_body_cmd& c = cmds.add(handle, AGES_PHYS_CMD_ADD_IMPULSE_AT);
            c.v = dmath::quat_rotate(w2s.rot, b.impulse);
            c.p = dmath::add(w2s.pos, dmath::quat_rotate(w2s.rot, b.impulse_point));
            b.impulse_pending = 0;
        }
    }
    b.previous_bone = bone;
    b.has_previous = 1;
}

void control_commands(Frame& f, uint32_t i)
{
    const ages_physanim_control_def& def = f.view.controls[i];
    ControlRt& rt = f.inst.controls[i];
    ages_physanim_control_data data = rt.data;
    const BodyRt& child = f.inst.bodies[uint32_t(def.child_body)];
    const float scale = 1.0f - react_envelope(child) * (1.0f - child.react_strength);
    if (child.react_active) {
        data.linear_strength *= scale;
        data.angular_strength *= scale;
    }

    epic::DriveParams params = {};
    const bool active = epic::drive_params(data, rt.multiplier, &params) && (data.flags & AGES_PHYSANIM_CONTROL_ENABLED);
    const ages_phys_joint joint = f.inst.joint_handles[f.view.n.joint_count + i];

    if (!rt.sent || rt.sent_flags != data.flags || rt.sent_active != uint32_t(active) ||
        memcmp(&rt.sent_params, &params, sizeof(params)) != 0) {
        ages_physanim_joint_update& u = f.item.out_joint_updates[f.item.joint_update_count++];
        u.joint = joint;
        control_joint_desc(f.view, f.inst, i, data, &u.desc);
        epic::fill_drive(data, params, active, &u.desc);
        rt.sent = 1;
        rt.sent_flags = data.flags;
        rt.sent_active = active;
        rt.sent_params = params;
    }
    if (!active) {
        rt.has_previous = 0;
        return;
    }

    const ages_vec3 point = (data.flags & AGES_PHYSANIM_CONTROL_CUSTOM_POINT)
                                ? dmath::scale(data.custom_control_point, f.inst.desc.scale)
                                : body_center_of_mass(f.view, uint32_t(def.child_body), f.inst.desc.scale);
    ages_transform frame0 = identity_transform();
    frame0.pos = point;
    const ages_transform frame1 = identity_transform();

    ages_transform animation = identity_transform();
    if (data.flags & AGES_PHYSANIM_CONTROL_USE_ANIMATION) {
        const ages_transform child_bone = bone_in_sim(f.inst, f.item.component, f.item.pose_model,
                                                      f.view.bodies[def.child_body].bone);
        ages_transform parent_bone = identity_transform();
        if (def.parent_body >= 0)
            parent_bone = bone_in_sim(f.inst, f.item.component, f.item.pose_model, f.view.bodies[def.parent_body].bone);
        animation = epic::animation_target(def.parent_body >= 0 ? &parent_bone : nullptr, frame1, child_bone, frame0);
    }
    // An animation target already carries the control point (frame0): the flag
    // only adds it to a purely explicit target.
    ages_vec3 position = rt.target_position;
    ages_vec3 offset = dmath::v3(0, 0, 0);
    if (rt.target_flags && !(data.flags & AGES_PHYSANIM_CONTROL_USE_ANIMATION))
        offset = dmath::quat_rotate(rt.target_orientation, point);
    position = dmath::add(position, offset);
    const ages_transform target = epic::compose_target(animation, position, rt.target_orientation);

    const float dt = rt.has_previous && !f.reset && !f.teleport ? f.item.dt : 0.0f;
    ages_vec3 linear, angular;
    epic::target_velocity(rt.previous_target, target, dt, data.linear_target_velocity_multiplier,
                          data.angular_target_velocity_multiplier, &linear, &angular);

    ages_phys_joint_target& out = f.item.out_targets[f.item.target_count++];
    memset(&out, 0, sizeof(out));
    out.joint = joint;
    out.mask = AGES_PHYS_TARGET_LINEAR_POSITION | AGES_PHYS_TARGET_LINEAR_VELOCITY | AGES_PHYS_TARGET_ANGULAR_POSITION |
               AGES_PHYS_TARGET_ANGULAR_VELOCITY;
    out.linear_position = target.pos;
    // Explicit velocities are given in the animation target's frame (identity
    // without animation), like the explicit position.
    const ages_vec3 explicit_linear =
        dmath::add(rt.target_velocity, dmath::cross(rt.target_angular_velocity, offset));
    out.linear_velocity = dmath::add(linear, dmath::quat_rotate(animation.rot, explicit_linear));
    out.angular_position = target.rot;
    out.angular_velocity = dmath::add(angular, dmath::quat_rotate(animation.rot, rt.target_angular_velocity));
    rt.previous_target = target;
    rt.has_previous = 1;
}

ages_result pre_one(ages_plugin_ctx* ctx, ages_physanim_pre_item& item)
{
    item.command_count = item.target_count = item.joint_update_count = 0;
    Instance* inst = find_instance(ctx, item.instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetView& v = view_of(ctx, *inst);
    if (!item.pose_model || !finite(item.component) || !finite(item.gravity) || !(item.dt > 0.0f) || !finite(item.dt))
        return AGES_ERR_INVALID_ARG;
    if (!inst->bodies_bound || (!inst->joints_bound && v.n.joint_count + v.n.control_count)) return AGES_ERR_STATE;
    if (item.command_capacity < v.n.body_count * AGES_PHYSANIM_COMMANDS_PER_BODY ||
        item.target_capacity < v.n.control_count || item.joint_update_capacity < v.n.control_count)
        return AGES_ERR_BUFFER_TOO_SMALL;
    if (!item.out_commands || (v.n.control_count && (!item.out_targets || !item.out_joint_updates)))
        return AGES_ERR_INVALID_ARG;

    Frame f = {v, *inst, item, sim_to_world(*inst, item.component, item.pose_model), item.gravity, {},
               inst->desc.sim_space == AGES_PHYSANIM_SPACE_WORLD,
               (item.flags & AGES_PHYSANIM_FRAME_RESET) != 0, (item.flags & AGES_PHYSANIM_FRAME_TELEPORT) != 0};
    if (!f.world_mode) {
        f.gravity = dmath::quat_rotate(dmath::quat_conjugate(f.s2w.rot), item.gravity);
        if (!inst->motion.valid || f.reset || f.teleport)
            epic::space_motion_init(&inst->motion, f.s2w);
        else
            epic::space_motion_update(&inst->motion, inst->space, ctx->host.space().up, f.s2w, item.dt, &f.motion);
    }
    Commands cmds = {item.out_commands, 0};
    for (uint32_t i = 0; i < v.n.body_count; ++i) body_commands(f, i, cmds);
    for (uint32_t i = 0; i < v.n.control_count; ++i) control_commands(f, i);
    item.command_count = cmds.count;
    inst->previous_component = item.component;
    inst->has_previous_component = 1;
    return AGES_OK;
}

ages_result post_one(ages_plugin_ctx* ctx, ages_physanim_post_item& item)
{
    Instance* inst = find_instance(ctx, item.instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetView& v = view_of(ctx, *inst);
    if (!item.pose_model || !item.body_states || !item.out_pose_model || !finite(item.component))
        return AGES_ERR_INVALID_ARG;
    if (!inst->bodies_bound) return AGES_ERR_STATE;

    // Read before blend_pose: out_pose_model may alias pose_model.
    ages_transform sim_to_model = identity_transform();
    if (inst->desc.sim_space == AGES_PHYSANIM_SPACE_WORLD) sim_to_model = rigid_inverse(item.component);
    else if (inst->desc.sim_space == AGES_PHYSANIM_SPACE_BONE) sim_to_model = item.pose_model[inst->desc.space_bone];

    const float alpha = item.alpha < 0.0f ? 0.0f : item.alpha > 1.0f ? 1.0f : item.alpha;
    for (uint32_t i = 0; i < v.n.body_count; ++i) {
        const ages_phys_body_state& state = item.body_states[i];
        ages_transform t = state.transform;
        if (item.prev_body_states) {
            const ages_transform& p = item.prev_body_states[i].transform;
            t.pos = dmath::lerp(p.pos, t.pos, alpha);
            const float sign = p.rot.x * t.rot.x + p.rot.y * t.rot.y + p.rot.z * t.rot.z + p.rot.w * t.rot.w < 0.0f
                                   ? -1.0f : 1.0f;
            const float a = (1.0f - alpha) * sign;
            t.rot = dmath::quat_normalize(ages_quat{p.rot.x * a + t.rot.x * alpha, p.rot.y * a + t.rot.y * alpha,
                                                    p.rot.z * a + t.rot.z * alpha, p.rot.w * a + t.rot.w * alpha});
        }
        inst->scratch_body[i] = rigid_mul(sim_to_model, t);

        const BodyRt& b = inst->bodies[i];
        float w = 0.0f;
        if (b.sent_type == AGES_PHYS_BODY_DYNAMIC || (b.modifier.flags & AGES_PHYSANIM_MODIFIER_UPDATE_FROM_SIMULATION))
            w = b.modifier.physics_blend_weight * b.ramp_value;
        const float hit = b.react_weight * react_envelope(b);
        if (hit > w) w = hit;
        w = w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
        // A kinematic body with no target of its own IS the animation, one or two
        // physics steps late: its bone keeps the animation, and its state only
        // serves as the frame its simulated children are measured in (weight < 0).
        if (b.sent_type == AGES_PHYS_BODY_KINEMATIC && !b.has_kinematic_target && hit <= 0.0f && w > 0.0f) w = -1.0f;
        if (state.flags & AGES_PHYS_STATE_DISABLED) w = 0.0f;
        inst->scratch_weight[i] = w;
    }
    epic::blend_pose(v.parents, v.n.bone_count, item.pose_model, inst->body_of_bone.data(), inst->scratch_body.data(),
                     inst->scratch_weight.data(), inst->scratch_local.data(), item.out_pose_model);
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL pre_range(ages_plugin_ctx* ctx, ages_physanim_pre_item* items, uint32_t begin, uint32_t end)
{
    if (!ctx || (begin < end && !items) || begin > end) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        items[i].result = pre_one(ctx, items[i]);
        if (first == AGES_OK) first = items[i].result;
    }
    return first;
}

ages_result AGES_CALL post_range(ages_plugin_ctx* ctx, ages_physanim_post_item* items, uint32_t begin, uint32_t end)
{
    if (!ctx || (begin < end && !items) || begin > end) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        items[i].result = post_one(ctx, items[i]);
        if (first == AGES_OK) first = items[i].result;
    }
    return first;
}

ages_result AGES_CALL instance_recovery(ages_plugin_ctx* ctx, ages_physanim_instance id, const ages_transform* component,
                                        const ages_phys_body_state* states, uint32_t count, ages_physanim_recovery* out)
{
    if (!ctx || !component || !states || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYSANIM_RECOVERY_VERSION) return AGES_ERR_VERSION;
    const Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetView& v = view_of(ctx, *inst);
    if (count != v.n.body_count) return AGES_ERR_INVALID_ARG;

    // No pose here: bone mode takes the space bone from the reference pose.
    const ages_transform s2w = sim_to_world(*inst, *component, v.ref_model);
    const ages_transform root = rigid_mul(s2w, states[0].transform);
    const ages_space& space = ctx->host.space();
    const ages_quat ref = dmath::quat_conjugate(v.ref_model[v.bodies[0].bone].rot);
    const ages_vec3 front = dmath::quat_rotate(root.rot, dmath::quat_rotate(ref, space.forward));
    const ages_vec3 head = dmath::quat_rotate(root.rot, dmath::quat_rotate(ref, space.up));

    out->up_dot = dmath::dot(front, space.up);
    ages_vec3 heading = front;
    if (dmath::dot(head, space.up) > 0.7f) {
        out->facing = AGES_PHYSANIM_FACING_UPRIGHT;
    } else if (out->up_dot > 0.5f) {
        out->facing = AGES_PHYSANIM_FACING_UP;
        heading = dmath::scale(head, -1.0f);  // on its back: stand up facing the feet
    } else if (out->up_dot < -0.5f) {
        out->facing = AGES_PHYSANIM_FACING_DOWN;
        heading = head;
    } else {
        out->facing = AGES_PHYSANIM_FACING_SIDE;
    }
    heading = dmath::sub(heading, dmath::scale(space.up, dmath::dot(heading, space.up)));
    heading = dmath::normalize(heading, space.forward);
    const float angle = dmath::atan2(dmath::dot(dmath::cross(space.forward, heading), space.up),
                                     dmath::dot(space.forward, heading));
    out->root = identity_transform();
    out->root.rot = dmath::quat_axis_angle(space.up, angle);
    out->root.pos = root.pos;
    out->root_velocity = dmath::quat_rotate(s2w.rot, states[0].linear_velocity);
    float fastest = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float speed = dmath::length(states[i].linear_velocity);
        if (speed > fastest) fastest = speed;
    }
    out->max_body_speed = fastest;
    return AGES_OK;
}

ages_result AGES_CALL instance_controls(ages_plugin_ctx* ctx, ages_physanim_instance id, ages_physanim_control_state* out,
                                        uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    const Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetView& v = view_of(ctx, *inst);
    *out_count = v.n.control_count;
    if (capacity < v.n.control_count || (v.n.control_count && !out)) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < v.n.control_count; ++i) {
        const ages_physanim_control_def& def = v.controls[i];
        const ControlRt& rt = inst->controls[i];
        const BodyRt& child = inst->bodies[uint32_t(def.child_body)];
        ages_physanim_control_state s = {};
        s.name_id = def.name_id;
        s.parent_body = def.parent_body;
        s.child_body = def.child_body;
        s.data = rt.data;
        if (child.react_active) {
            const float scale = 1.0f - react_envelope(child) * (1.0f - child.react_strength);
            s.data.linear_strength *= scale;
            s.data.angular_strength *= scale;
        }
        s.target = rt.previous_target;
        out[i] = s;
    }
    return AGES_OK;
}

}  // namespace physanim
}  // namespace ages
