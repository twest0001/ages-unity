// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A test ragdoll shared by the integration and determinism tests: a vertical
// chain hanging down from a kinematic root, cooked through the public table.
#ifndef AGES_PHYSANIM_TEST_RIG_HPP
#define AGES_PHYSANIM_TEST_RIG_HPP

#include "../../phys/tests/solver_common.hpp"
#include "ages/ages_physanim.h"

namespace rig {

using test::add;
using test::identity;
using test::mul;
using test::v3;

constexpr uint32_t kMaxBodies = 5;
constexpr float kLink = 0.3f;  // metres between bones

inline ages_transform xform(ages_vec3 pos, ages_quat rot = ages_quat{0, 0, 0, 1})
{
    ages_transform t = {};
    t.rot = rot;
    t.pos = pos;
    t.scale = v3(1, 1, 1);
    return t;
}

struct Chain {
    uint32_t count = 0;
    int32_t parents[kMaxBodies] = {};
    ages_transform ref[kMaxBodies] = {};
    uint32_t names[kMaxBodies] = {};
    ages_physanim_body_def bodies[kMaxBodies] = {};
    ages_physanim_shape_def shapes[kMaxBodies] = {};
    ages_physanim_joint_def joints[kMaxBodies] = {};
    ages_physanim_control_def controls[kMaxBodies] = {};
    uint32_t joint_count = 0, control_count = 0;

    // `top` metres above the origin along ages_space.up.
    Chain(const ages_space& space, uint32_t bone_count, float top) : count(bone_count)
    {
        const float m = 1.0f / space.meters_per_unit;
        for (uint32_t i = 0; i < count; ++i) {
            parents[i] = int32_t(i) - 1;
            ref[i] = xform(mul(space.up, (top - kLink * float(i)) * m));
            names[i] = 10 + i;
            ages_physanim_body_def& b = bodies[i];
            b.bone = int32_t(i);
            b.movement = i == 0 ? AGES_PHYSANIM_MOVEMENT_KINEMATIC : AGES_PHYSANIM_MOVEMENT_SIMULATED;
            b.first_shape = i;
            b.shape_count = 1;
            b.mass = 1.0f;
            b.physics_blend_weight = 1.0f;
            b.gravity_multiplier = 1.0f;
            ages_physanim_shape_def& s = shapes[i];
            s.local = xform(v3(0, 0, 0));
            s.geom = AGES_PHYS_GEOM_SPHERE;
            s.radius = 0.06f * m;
        }
    }
    // Ball joints between neighbours.
    void add_joints()
    {
        for (uint32_t i = 1; i < count; ++i) {
            ages_physanim_joint_def& j = joints[joint_count++];
            j.child_body = int32_t(i);
            j.parent_body = int32_t(i - 1);
            j.frame_child = xform(v3(0, 0, 0));
            j.frame_parent = xform(add(ref[i].pos, mul(ref[i - 1].pos, -1.0f)));
            for (int k = 0; k < 3; ++k) {
                j.linear_motion[k] = AGES_PHYS_MOTION_LOCKED;
                j.angular_motion[k] = AGES_PHYS_MOTION_FREE;
            }
        }
    }
    void add_control(int32_t parent, int32_t child, float linear, float angular)
    {
        ages_physanim_control_def& c = controls[control_count++];
        c.name_id = 100 + uint32_t(child);
        c.parent_body = parent;
        c.child_body = child;
        c.data.flags = AGES_PHYSANIM_CONTROL_ENABLED | AGES_PHYSANIM_CONTROL_USE_ANIMATION |
                       AGES_PHYSANIM_CONTROL_ACCELERATION;
        c.data.linear_strength = linear;
        c.data.linear_damping_ratio = 1.0f;
        c.data.angular_strength = angular;
        c.data.angular_damping_ratio = 1.0f;
    }
    ages_physanim_ragdoll_desc desc() const
    {
        ages_physanim_ragdoll_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_PHYSANIM_RAGDOLL_DESC_VERSION;
        d.bone_count = d.body_count = d.shape_count = count;
        d.joint_count = joint_count;
        d.control_count = control_count;
        d.filter.block_mask = ~0ull;
        d.filter.overlap_mask = ~0ull;
        d.parents = parents;
        d.ref_model = ref;
        d.bone_name_ids = names;
        d.bodies = bodies;
        d.shapes = shapes;
        d.joints = joints;
        d.controls = controls;
        return d;
    }
};

inline void register_chain(const ages_physanim_api* api, ages_plugin_ctx* ctx, ages_asset_id id, const Chain& chain)
{
    test::Blob blob;
    const ages_physanim_ragdoll_desc d = chain.desc();
    CHECK_OK(api->ragdoll_cook(ctx, &d, &blob.writer));
    CHECK_OK(api->asset_register(ctx, id, blob.data, blob.size, 0));
}

inline ages_physanim_instance create(const ages_physanim_api* api, ages_plugin_ctx* ctx, ages_asset_id asset, int32_t space)
{
    ages_physanim_instance_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_PHYSANIM_INSTANCE_DESC_VERSION;
    d.ragdoll = asset;
    d.sim_space = space;
    d.scale = 1.0f;
    ages_physanim_instance out = {};
    CHECK_OK(api->instance_create(ctx, &d, &out));
    return out;
}

}  // namespace rig

#endif
