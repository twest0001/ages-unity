// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared declarations of the physanim plugin (our own code). The ported maths it
// calls is declared in ages/epic/ages_physanim_epic.h (epic/, EULA).
#ifndef AGES_PHYSANIM_INTERNAL_HPP
#define AGES_PHYSANIM_INTERNAL_HPP

#include <string.h>

#include "ages/ages_physanim.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_physanim_epic.h"

namespace ages {
namespace physanim {

inline constexpr const char* kLog = "physanim";

// ---- ragdoll asset -----------------------------------------------------------

// Payload header of an 'ARAG' blob; the arrays follow in AssetView order, each
// padded to 8 bytes. Explicit fields only: no padding.
struct AssetCounts {
    uint64_t skeleton_hash;
    uint32_t bone_count, body_count, shape_count, joint_count;
    uint32_t control_count, profile_count, control_update_count, modifier_update_count;
    uint32_t disabled_pair_count, control_set_count, body_set_count, flags;
    ages_phys_filter filter;
};
static_assert(sizeof(AssetCounts) == 80, "no padding");

// The arrays of a ragdoll, either a cook desc's or a registered blob's.
struct AssetView {
    AssetCounts n;
    const int32_t* parents;
    const ages_transform* ref_model;
    const uint32_t* bone_name_ids;
    const ages_physanim_body_def* bodies;
    const ages_physanim_shape_def* shapes;
    const ages_physanim_joint_def* joints;
    const ages_physanim_control_def* controls;
    const uint32_t* control_set_names;
    const uint32_t* body_set_names;
    const ages_physanim_profile_def* profiles;
    const ages_physanim_control_update* control_updates;
    const ages_physanim_modifier_update* modifier_updates;
    const uint32_t* disabled_pairs;
};

struct Asset {
    ages_asset_id id;
    uint8_t* blob;  // our copy, 8-aligned
    uint64_t size;
    uint64_t content_hash;
    uint32_t ref_count;
    AssetView view;  // points into blob
};

// ---- instances ---------------------------------------------------------------

// Runtime state of one body. 4-byte fields only: written to state blobs as is.
struct BodyRt {
    ages_physanim_modifier_data modifier;
    // blend ramp (a multiplier on modifier.physics_blend_weight)
    float ramp_value, ramp_from, ramp_to, ramp_time, ramp_duration;
    int32_t ramp_ease;
    // hit reaction
    uint32_t react_active;
    float react_time, react_strength, react_weight, react_attack, react_hold, react_release;
    uint32_t impulse_pending;
    ages_vec3 impulse, impulse_point;
    // kinematic target
    uint32_t has_kinematic_target;
    ages_transform kinematic_target;
    // what phys currently has (-1 = not sent)
    int32_t sent_type, sent_ccd, sent_group;
    // last animated SIM-space bone transform
    uint32_t has_previous;
    ages_transform previous_bone;
};
static_assert(sizeof(BodyRt) % 4 == 0, "words");

struct ControlRt {
    ages_physanim_control_data data;
    ages_physanim_multiplier multiplier;
    uint32_t target_flags;  // APPLY_CONTROL_POINT
    ages_vec3 target_position, target_velocity, target_angular_velocity;
    ages_quat target_orientation;
    uint32_t has_previous;
    ages_transform previous_target;
    // last drive sent to phys
    uint32_t sent;  // 0: never
    uint32_t sent_flags;
    uint32_t sent_active;
    epic::DriveParams sent_params;
};
static_assert(sizeof(ControlRt) % 4 == 0, "words");

struct Instance {
    explicit Instance(Host host)
        : bodies(host), controls(host), body_handles(host), joint_handles(host), body_of_bone(host),
          scratch_body(host), scratch_weight(host), scratch_local(host)
    {
    }
    ages_physanim_instance_desc desc = {};
    ages_physanim_space_settings space = {};
    uint32_t asset_index = 0;
    uint32_t bodies_bound = 0;
    uint32_t joints_bound = 0;
    uint32_t has_previous_component = 0;
    ages_transform previous_component = {};
    epic::SpaceMotionState motion = {};
    Array<BodyRt> bodies;
    Array<ControlRt> controls;
    Array<ages_phys_body> body_handles;
    Array<ages_phys_joint> joint_handles;  // limit joints, then one per control
    Array<int32_t> body_of_bone;
    // post_range scratch (one instance appears once per batch)
    Array<ages_transform> scratch_body;
    Array<float> scratch_weight;
    Array<ages_transform> scratch_local;
};

}  // namespace physanim
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h)
        : host(h), assets(h), instances(h, AGES_PHYSANIM_MAX_INSTANCES), instance_data(h)
    {
    }
    ages::Host host;
    ages::Array<ages::physanim::Asset*> assets;  // sorted by id
    ages::HandlePool instances;
    ages::Array<ages::physanim::Instance*> instance_data;  // indexed by HandlePool::index
};

namespace ages {
namespace physanim {

// ---- small helpers -------------------------------------------------------------

inline bool finite(float f) { return __builtin_isfinite(f); }
inline bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
inline bool finite(const ages_quat& q) { return finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w); }
inline bool finite(const ages_transform& t) { return finite(t.rot) && finite(t.pos) && finite(t.scale); }

inline ages_transform identity_transform()
{
    ages_transform t = {};
    t.rot = dmath::quat_identity();
    t.scale = dmath::v3(1.0f, 1.0f, 1.0f);
    return t;
}
// Value checks shared by the cooker, asset_register and the setters.
inline bool data_finite(const ages_physanim_control_data& d)
{
    return finite(d.linear_strength) && finite(d.linear_damping_ratio) && finite(d.linear_extra_damping) &&
           finite(d.max_force) && finite(d.angular_strength) && finite(d.angular_damping_ratio) &&
           finite(d.angular_extra_damping) && finite(d.max_torque) && finite(d.linear_target_velocity_multiplier) &&
           finite(d.angular_target_velocity_multiplier) && finite(d.custom_control_point);
}
inline bool modifier_valid(const ages_physanim_modifier_data& d)
{
    return finite(d.gravity_multiplier) && finite(d.physics_blend_weight) &&
           d.movement >= AGES_PHYSANIM_MOVEMENT_DEFAULT && d.movement <= AGES_PHYSANIM_MOVEMENT_SIMULATED &&
           d.kinematic_target_space >= AGES_PHYSANIM_TARGET_WORLD &&
           d.kinematic_target_space <= AGES_PHYSANIM_TARGET_IGNORE;
}
// Rigid composition and inverse (scale ignored, result scale 1).
inline ages_transform rigid_mul(const ages_transform& a, const ages_transform& b)
{
    ages_transform out = identity_transform();
    out.rot = dmath::quat_normalize(dmath::quat_mul(a.rot, b.rot));
    out.pos = dmath::add(a.pos, dmath::quat_rotate(a.rot, b.pos));
    return out;
}
inline ages_transform rigid_inverse(const ages_transform& a)
{
    ages_transform out = identity_transform();
    out.rot = dmath::quat_conjugate(a.rot);
    out.pos = dmath::scale(dmath::quat_rotate(out.rot, a.pos), -1.0f);
    return out;
}

Instance* find_instance(ages_plugin_ctx* ctx, ages_physanim_instance id);
// Index into ctx->assets, or -1.
int32_t find_asset(const ages_plugin_ctx* ctx, ages_asset_id id);
inline const AssetView& view_of(const ages_plugin_ctx* ctx, const Instance& inst)
{
    return ctx->assets[inst.asset_index]->view;
}
// SIM-space transform of the frame the instance's bodies live in, in the world.
ages_transform sim_to_world(const Instance& inst, const ages_transform& component, const ages_transform* pose_model);
// SIM-space transform of an animated bone.
ages_transform bone_in_sim(const Instance& inst, const ages_transform& component, const ages_transform* pose_model, int32_t bone);
// Body-local centre of mass at the instance's scale (explicit, or shape weighted).
ages_vec3 body_center_of_mass(const AssetView& view, uint32_t body, float scale);
void reset_to_defaults(const AssetView& view, Instance& inst);
void default_space_settings(const ages_space& space, ages_physanim_space_settings* out);

// asset (physanim_asset.cpp)
ages_result AGES_CALL ragdoll_cook(ages_plugin_ctx*, const ages_physanim_ragdoll_desc*, const ages_writer*);
ages_result AGES_CALL asset_register(ages_plugin_ctx*, ages_asset_id, const void*, uint64_t, uint32_t);
ages_result AGES_CALL asset_unregister(ages_plugin_ctx*, ages_asset_id);
ages_result AGES_CALL ragdoll_info(ages_plugin_ctx*, ages_asset_id, ages_physanim_ragdoll_info*);
void free_assets(ages_plugin_ctx*);

// instances and spawn (physanim_instance.cpp)
ages_result AGES_CALL instance_create(ages_plugin_ctx*, const ages_physanim_instance_desc*, ages_physanim_instance*);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx*, ages_physanim_instance);
ages_result AGES_CALL instance_layout(ages_plugin_ctx*, ages_physanim_instance, ages_physanim_layout*);
ages_result AGES_CALL instance_build_bodies(ages_plugin_ctx*, ages_physanim_instance, const ages_transform*,
                                            const ages_transform*, ages_phys_body_desc*, uint32_t, ages_phys_shape_desc*,
                                            uint32_t);
ages_result AGES_CALL instance_bind_bodies(ages_plugin_ctx*, ages_physanim_instance, const ages_phys_body*, uint32_t);
ages_result AGES_CALL instance_build_joints(ages_plugin_ctx*, ages_physanim_instance, ages_phys_joint_desc*, uint32_t);
ages_result AGES_CALL instance_bind_joints(ages_plugin_ctx*, ages_physanim_instance, const ages_phys_joint*, uint32_t);
ages_result AGES_CALL instance_disabled_pairs(ages_plugin_ctx*, ages_physanim_instance, ages_phys_body*, uint32_t, uint32_t*);
ages_result AGES_CALL instance_unbind(ages_plugin_ctx*, ages_physanim_instance);
Instance* new_instance(ages_plugin_ctx*, uint32_t asset_index);  // arrays sized, defaults applied
void delete_instance(ages_plugin_ctx*, Instance*);
// A control joint's desc without its drive.
void control_joint_desc(const AssetView&, const Instance&, uint32_t control, const ages_physanim_control_data&,
                        ages_phys_joint_desc*);

// control (physanim_control.cpp)
ages_result AGES_CALL space_settings_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_space_settings*);
ages_result AGES_CALL controls_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_control_update*, uint32_t);
ages_result AGES_CALL multipliers_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_multiplier_update*, uint32_t);
ages_result AGES_CALL modifiers_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_modifier_update*, uint32_t);
ages_result AGES_CALL control_targets_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_control_target*, uint32_t);
ages_result AGES_CALL kinematic_targets_set(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_kinematic_target*, uint32_t);
ages_result AGES_CALL profile_apply(ages_plugin_ctx*, ages_physanim_instance, uint32_t);
ages_result AGES_CALL blend(ages_plugin_ctx*, ages_physanim_instance, uint32_t, uint32_t, float, float, int32_t);
ages_result AGES_CALL react(ages_plugin_ctx*, ages_physanim_instance, const ages_physanim_react_desc*);
void apply_control_update(const AssetView&, Instance&, const ages_physanim_control_update&, bool* found);
void apply_modifier_update(const AssetView&, Instance&, const ages_physanim_modifier_update&, bool* found);

// frame (physanim_frame.cpp)
ages_result AGES_CALL pre_range(ages_plugin_ctx*, ages_physanim_pre_item*, uint32_t, uint32_t);
ages_result AGES_CALL post_range(ages_plugin_ctx*, ages_physanim_post_item*, uint32_t, uint32_t);
ages_result AGES_CALL instance_recovery(ages_plugin_ctx*, ages_physanim_instance, const ages_transform*,
                                        const ages_phys_body_state*, uint32_t, ages_physanim_recovery*);
ages_result AGES_CALL instance_controls(ages_plugin_ctx*, ages_physanim_instance, ages_physanim_control_state*, uint32_t,
                                        uint32_t*);

// state (physanim_state.cpp)
ages_result AGES_CALL state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL state_load(ages_plugin_ctx*, const void*, uint64_t);

}  // namespace physanim
}  // namespace ages

#endif
