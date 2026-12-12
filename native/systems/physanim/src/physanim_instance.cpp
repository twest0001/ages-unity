// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances and the spawn protocol (DESIGN section 4).
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {

Instance* find_instance(ages_plugin_ctx* ctx, ages_physanim_instance id)
{
    return ctx->instances.valid(id.id) ? ctx->instance_data[HandlePool::index(id.id)] : nullptr;
}

ages_transform sim_to_world(const Instance& inst, const ages_transform& component, const ages_transform* pose_model)
{
    switch (inst.desc.sim_space) {
    case AGES_PHYSANIM_SPACE_COMPONENT: return component;
    case AGES_PHYSANIM_SPACE_BONE: return rigid_mul(component, pose_model[inst.desc.space_bone]);
    default: return identity_transform();
    }
}

ages_transform bone_in_sim(const Instance& inst, const ages_transform& component, const ages_transform* pose_model,
                           int32_t bone)
{
    ages_transform b = pose_model[bone];
    b.scale = dmath::v3(1.0f, 1.0f, 1.0f);
    switch (inst.desc.sim_space) {
    case AGES_PHYSANIM_SPACE_COMPONENT: return b;
    case AGES_PHYSANIM_SPACE_BONE: return rigid_mul(rigid_inverse(pose_model[inst.desc.space_bone]), b);
    default: return rigid_mul(component, b);
    }
}

ages_vec3 body_center_of_mass(const AssetView& view, uint32_t body, float scale)
{
    const ages_physanim_body_def& def = view.bodies[body];
    if (def.flags & AGES_PHYSANIM_BODY_EXPLICIT_COM) return dmath::scale(def.center_of_mass, scale);
    ages_vec3 sum = dmath::v3(0, 0, 0);
    float total = 0.0f;
    for (uint32_t i = 0; i < def.shape_count; ++i) {
        const ages_physanim_shape_def& s = view.shapes[def.first_shape + i];
        ages_vec3 center = s.local.pos;
        float volume = 1.0f;
        const float r = s.radius;
        if (s.geom == AGES_PHYS_GEOM_SPHERE) {
            volume = 4.0f / 3.0f * dmath::kPi * r * r * r;
        } else if (s.geom == AGES_PHYS_GEOM_BOX) {
            volume = 8.0f * s.p0.x * s.p0.y * s.p0.z;  // AGES-AXIS-OK: shape-local extents
        } else if (s.geom == AGES_PHYS_GEOM_CAPSULE) {
            const ages_vec3 mid = dmath::scale(dmath::add(s.p0, s.p1), 0.5f);
            center = dmath::add(center, dmath::quat_rotate(s.local.rot, mid));
            volume = dmath::kPi * r * r * (dmath::distance(s.p0, s.p1) + 4.0f / 3.0f * r);
        }
        if (volume < 0.0f) volume = -volume;
        sum = dmath::add(sum, dmath::scale(center, volume));
        total += volume;
    }
    return total > 0.0f ? dmath::scale(sum, scale / total) : dmath::v3(0, 0, 0);
}

void default_space_settings(const ages_space& space, ages_physanim_space_settings* out)
{
    ages_physanim_space_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_PHYSANIM_SPACE_SETTINGS_VERSION;
    const float metre = 1.0f / space.meters_per_unit;  // one metre in host units
    s.world_alpha = s.velocity_scale_up = s.damping_alpha = 1.0f;
    s.max_linear_velocity = s.max_linear_acceleration = 10000.0f * metre;
    s.max_angular_velocity = s.max_angular_acceleration = 10000.0f;
    s.linear_acceleration_alpha = s.coriolis_alpha = s.centrifugal_alpha = s.euler_alpha = 1.0f;
    s.angular_acceleration_alpha = s.linear_velocity_alpha = s.angular_velocity_alpha = 1.0f;
    *out = s;
}

void reset_to_defaults(const AssetView& view, Instance& inst)
{
    for (uint32_t i = 0; i < inst.bodies.size(); ++i) {
        const ages_physanim_body_def& def = view.bodies[i];
        ages_physanim_modifier_data& m = inst.bodies[i].modifier;
        m.movement = def.movement;
        m.flags = AGES_PHYSANIM_MODIFIER_UPDATE_FROM_SIMULATION;
        if (!(def.flags & AGES_PHYSANIM_BODY_NO_COLLISION)) m.flags |= AGES_PHYSANIM_MODIFIER_COLLISION;
        m.gravity_multiplier = def.gravity_multiplier;
        m.physics_blend_weight = def.physics_blend_weight;
        m.kinematic_target_space = AGES_PHYSANIM_TARGET_OFFSET_IN_BONE;
    }
    for (uint32_t i = 0; i < inst.controls.size(); ++i) {
        ControlRt& c = inst.controls[i];
        c.data = view.controls[i].data;
        c.sent = 0;
        const ages_vec3 one = dmath::v3(1.0f, 1.0f, 1.0f);
        c.multiplier.linear_strength = c.multiplier.linear_damping_ratio = one;
        c.multiplier.linear_extra_damping = c.multiplier.max_force = one;
        c.multiplier.angular_strength = c.multiplier.angular_damping_ratio = 1.0f;
        c.multiplier.angular_extra_damping = c.multiplier.max_torque = 1.0f;
    }
}

void delete_instance(ages_plugin_ctx* ctx, Instance* inst) { ctx->host.destroy(inst); }

Instance* new_instance(ages_plugin_ctx* ctx, uint32_t asset_index)
{
    const AssetView& v = ctx->assets[asset_index]->view;
    Instance* inst = ctx->host.create<Instance>(ctx->host);
    if (!inst) return nullptr;
    inst->asset_index = asset_index;
    // resize zero-fills
    const bool ok = inst->bodies.resize(v.n.body_count) && inst->controls.resize(v.n.control_count) &&
                    inst->body_handles.resize(v.n.body_count) &&
                    inst->joint_handles.resize(v.n.joint_count + v.n.control_count) &&
                    inst->body_of_bone.resize(v.n.bone_count) && inst->scratch_body.resize(v.n.body_count) &&
                    inst->scratch_weight.resize(v.n.body_count) && inst->scratch_local.resize(v.n.bone_count);
    if (!ok) {
        delete_instance(ctx, inst);
        return nullptr;
    }
    for (uint32_t i = 0; i < v.n.bone_count; ++i) inst->body_of_bone[i] = -1;
    for (uint32_t i = 0; i < v.n.body_count; ++i) {
        inst->body_of_bone[uint32_t(v.bodies[i].bone)] = int32_t(i);
        BodyRt& b = inst->bodies[i];
        b.ramp_value = b.ramp_from = b.ramp_to = 1.0f;
        b.kinematic_target = identity_transform();
        b.previous_bone = identity_transform();
        b.sent_type = b.sent_ccd = b.sent_group = -1000;
    }
    for (uint32_t i = 0; i < v.n.control_count; ++i) {
        ControlRt& c = inst->controls[i];
        c.target_orientation = dmath::quat_identity();
        c.previous_target = identity_transform();
    }
    inst->previous_component = identity_transform();
    default_space_settings(ctx->host.space(), &inst->space);
    reset_to_defaults(v, *inst);
    return inst;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_physanim_instance_desc* desc,
                                      ages_physanim_instance* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->version != AGES_PHYSANIM_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    const int32_t asset = find_asset(ctx, desc->ragdoll);
    if (asset < 0) return AGES_ERR_NOT_FOUND;
    const AssetView& v = ctx->assets[uint32_t(asset)]->view;
    if (desc->sim_space < AGES_PHYSANIM_SPACE_WORLD || desc->sim_space > AGES_PHYSANIM_SPACE_BONE ||
        (desc->sim_space == AGES_PHYSANIM_SPACE_BONE &&
         (desc->space_bone < 0 || desc->space_bone >= int32_t(v.n.bone_count))) ||
        !(desc->scale > 0.0f) || !finite(desc->scale))
        return AGES_ERR_INVALID_ARG;
    if (ctx->instances.size() >= AGES_PHYSANIM_MAX_INSTANCES) return AGES_ERR_STATE;
    Instance* inst = new_instance(ctx, uint32_t(asset));
    if (!inst) return AGES_ERR_OUT_OF_MEMORY;
    inst->desc = *desc;
    inst->desc.size = sizeof(*desc);
    inst->desc.flags = 0;
    inst->desc._pad0 = 0;
    const uint64_t id = ctx->instances.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->instance_data.size() && !ctx->instance_data.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->instances.free(id);
        delete_instance(ctx, inst);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->instance_data[index] = inst;
    ++ctx->assets[uint32_t(asset)]->ref_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_physanim_instance id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    --ctx->assets[inst->asset_index]->ref_count;
    delete_instance(ctx, inst);
    ctx->instance_data[HandlePool::index(id.id)] = nullptr;
    ctx->instances.free(id.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_layout(ages_plugin_ctx* ctx, ages_physanim_instance id, ages_physanim_layout* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYSANIM_LAYOUT_VERSION) return AGES_ERR_VERSION;
    const Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetCounts& n = view_of(ctx, *inst).n;
    out->bone_count = n.bone_count;
    out->body_count = n.body_count;
    out->shape_count = n.shape_count;
    out->limit_joint_count = n.joint_count;
    out->control_count = n.control_count;
    out->joint_total = n.joint_count + n.control_count;
    out->disabled_pair_count = n.disabled_pair_count;
    out->command_capacity = n.body_count * AGES_PHYSANIM_COMMANDS_PER_BODY;
    return AGES_OK;
}

ages_result AGES_CALL instance_build_bodies(ages_plugin_ctx* ctx, ages_physanim_instance id, const ages_transform* component,
                                            const ages_transform* pose_model, ages_phys_body_desc* out_bodies,
                                            uint32_t body_capacity, ages_phys_shape_desc* out_shapes,
                                            uint32_t shape_capacity)
{
    if (!ctx || !component || !pose_model || !out_bodies || !out_shapes) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const AssetView& v = view_of(ctx, *inst);
    uint32_t shapes_needed = 0;
    for (uint32_t i = 0; i < v.n.body_count; ++i) shapes_needed += v.bodies[i].shape_count;
    if (body_capacity < v.n.body_count || shape_capacity < shapes_needed) return AGES_ERR_BUFFER_TOO_SMALL;

    const float s = inst->desc.scale;
    uint32_t at = 0;
    for (uint32_t i = 0; i < v.n.body_count; ++i) {
        const ages_physanim_body_def& def = v.bodies[i];
        const BodyRt& rt = inst->bodies[i];
        ages_phys_body_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_PHYS_BODY_DESC_VERSION;
        d.type = rt.modifier.movement == AGES_PHYSANIM_MOVEMENT_KINEMATIC ? AGES_PHYS_BODY_KINEMATIC
                                                                           : AGES_PHYS_BODY_DYNAMIC;
        d.flags = AGES_PHYS_BODY_INERTIA_CONDITIONING; // on by default for ragdoll bodies, as in the source
        if (rt.modifier.flags & AGES_PHYSANIM_MODIFIER_CCD) d.flags |= AGES_PHYS_BODY_CCD;
        d.transform = bone_in_sim(*inst, *component, pose_model, def.bone);
        d.linear_damping = def.linear_damping;
        d.angular_damping = def.angular_damping;
        if (def.mass > 0.0f) {
            d.flags |= AGES_PHYS_BODY_EXPLICIT_MASS;
            d.mass = def.mass * s * s * s;
        }
        if (def.flags & AGES_PHYSANIM_BODY_EXPLICIT_COM) {
            d.flags |= AGES_PHYS_BODY_EXPLICIT_COM;
            d.center_of_mass = body_center_of_mass(v, i, s);
        }
        d.collision_group = (rt.modifier.flags & AGES_PHYSANIM_MODIFIER_COLLISION) ? inst->desc.collision_group : -1;
        d.shape_count = def.shape_count;
        d.shapes = out_shapes + at;
        d.user = inst->desc.user;
        for (uint32_t k = 0; k < def.shape_count; ++k) {
            const ages_physanim_shape_def& in = v.shapes[def.first_shape + k];
            ages_phys_shape_desc out = {};
            out.local = in.local;
            out.local.pos = dmath::scale(in.local.pos, s);
            // Primitives carry their size in p0/radius/p1; hulls take the scale on the transform.
            if (in.geom == AGES_PHYS_GEOM_CONVEX) out.local.scale = dmath::scale(in.local.scale, s);
            out.geom = in.geom;
            out.flags = in.flags ? in.flags : (AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY);
            out.geometry_id = in.geometry_id;
            out.p0 = dmath::scale(in.p0, s);
            out.radius = in.radius * s;
            out.p1 = dmath::scale(in.p1, s);
            out.margin = in.geom == AGES_PHYS_GEOM_CONVEX ? in.margin : in.margin * s;
            out.material_id = in.material_id;
            out.filter = v.n.filter;
            out.user = inst->desc.user;
            out_shapes[at++] = out;
        }
        out_bodies[i] = d;
    }
    return AGES_OK;
}

ages_result AGES_CALL instance_bind_bodies(ages_plugin_ctx* ctx, ages_physanim_instance id, const ages_phys_body* bodies,
                                           uint32_t count)
{
    if (!ctx || !bodies) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (count != inst->body_handles.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (bodies[i].id == AGES_NULL_ID) return AGES_ERR_INVALID_HANDLE;
    memcpy(inst->body_handles.data(), bodies, count * sizeof(*bodies));
    inst->bodies_bound = 1;
    for (uint32_t i = 0; i < count; ++i) {
        BodyRt& b = inst->bodies[i];
        b.sent_type = b.sent_ccd = b.sent_group = -1000;
        b.has_previous = 0;
    }
    return AGES_OK;
}

void control_joint_desc(const AssetView& v, const Instance& inst, uint32_t control, const ages_physanim_control_data& data,
                        ages_phys_joint_desc* out)
{
    const ages_physanim_control_def& def = v.controls[control];
    const ages_vec3 point = (data.flags & AGES_PHYSANIM_CONTROL_CUSTOM_POINT)
                                ? dmath::scale(data.custom_control_point, inst.desc.scale)
                                : body_center_of_mass(v, uint32_t(def.child_body), inst.desc.scale);
    memset(out, 0, sizeof(*out));
    epic::init_control_joint(point, out);
    out->size = sizeof(*out);
    out->version = AGES_PHYS_JOINT_DESC_VERSION;
    out->body0 = inst.body_handles[uint32_t(def.child_body)];
    if (def.parent_body >= 0) out->body1 = inst.body_handles[uint32_t(def.parent_body)];
    out->user = inst.desc.user;
}

ages_result AGES_CALL instance_build_joints(ages_plugin_ctx* ctx, ages_physanim_instance id, ages_phys_joint_desc* out,
                                            uint32_t capacity)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!inst->bodies_bound) return AGES_ERR_STATE;
    const AssetView& v = view_of(ctx, *inst);
    if (capacity < v.n.joint_count + v.n.control_count) return AGES_ERR_BUFFER_TOO_SMALL;
    const float s = inst->desc.scale;
    for (uint32_t i = 0; i < v.n.joint_count; ++i) {
        const ages_physanim_joint_def& def = v.joints[i];
        ages_phys_joint_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_PHYS_JOINT_DESC_VERSION;
        d.body0 = inst->body_handles[uint32_t(def.child_body)];
        d.body1 = inst->body_handles[uint32_t(def.parent_body)];
        d.frame0 = def.frame_child;
        d.frame0.pos = dmath::scale(def.frame_child.pos, s);
        d.frame1 = def.frame_parent;
        d.frame1.pos = dmath::scale(def.frame_parent.pos, s);
        d.flags = def.flags;
        for (int k = 0; k < 3; ++k) {
            d.linear_motion[k] = def.linear_motion[k];
            d.angular_motion[k] = def.angular_motion[k];
        }
        d.linear_limit = def.linear_limit * s;
        d.angular_limits = def.angular_limits;
        d.stiffness = 1.0f;
        d.parent_inv_mass_scale = 1.0f;
        d.soft_twist_stiffness = def.soft_twist_stiffness;
        d.soft_twist_damping = def.soft_twist_damping;
        d.soft_swing_stiffness = def.soft_swing_stiffness;
        d.soft_swing_damping = def.soft_swing_damping;
        d.angular_drive_position = dmath::quat_identity();
        // A projected joint closes its whole linear error (UE's default alpha).
        if (def.flags & AGES_PHYS_JOINT_PROJECTION) d.linear_projection = 1.0f;
        d.user = inst->desc.user;
        out[i] = d;
    }
    for (uint32_t i = 0; i < v.n.control_count; ++i)
        control_joint_desc(v, *inst, i, inst->controls[i].data, &out[v.n.joint_count + i]);
    return AGES_OK;
}

ages_result AGES_CALL instance_bind_joints(ages_plugin_ctx* ctx, ages_physanim_instance id, const ages_phys_joint* joints,
                                           uint32_t count)
{
    if (!ctx || (count && !joints)) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!inst->bodies_bound) return AGES_ERR_STATE;
    if (count != inst->joint_handles.size()) return AGES_ERR_INVALID_ARG;
    if (count) memcpy(inst->joint_handles.data(), joints, count * sizeof(*joints));
    inst->joints_bound = 1;
    for (uint32_t i = 0; i < inst->controls.size(); ++i) inst->controls[i].sent = inst->controls[i].has_previous = 0;
    return AGES_OK;
}

ages_result AGES_CALL instance_disabled_pairs(ages_plugin_ctx* ctx, ages_physanim_instance id, ages_phys_body* out,
                                              uint32_t pair_capacity, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    const Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!inst->bodies_bound) return AGES_ERR_STATE;
    const AssetView& v = view_of(ctx, *inst);
    *out_count = v.n.disabled_pair_count;
    if (pair_capacity < v.n.disabled_pair_count || (v.n.disabled_pair_count && !out)) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint64_t i = 0; i < uint64_t(v.n.disabled_pair_count) * 2u; ++i) out[i] = inst->body_handles[v.disabled_pairs[i]];
    return AGES_OK;
}

ages_result AGES_CALL instance_unbind(ages_plugin_ctx* ctx, ages_physanim_instance id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = find_instance(ctx, id);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    inst->bodies_bound = inst->joints_bound = 0;
    inst->has_previous_component = 0;
    inst->motion.valid = 0;
    return AGES_OK;
}

}  // namespace physanim
}  // namespace ages
