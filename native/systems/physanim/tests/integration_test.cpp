// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// physanim driving the real phys library, both loaded through the loader and
// connected by this host (DESIGN section 4). Run once per space: "unity" (Y up,
// left-handed) or "cli" (Z up, right-handed).
#include <string.h>

#include "ages/ages_loader.h"
#include "physanim_rig.hpp"

using namespace rig;

namespace {

struct Libs {
    ages_loader_binding phys = {}, anim = {};
    const ages_phys_api* p = nullptr;
    const ages_physanim_api* a = nullptr;
    ages_space space = {};
    ages_asset_id next_asset = 1;

    float m() const { return 1.0f / space.meters_per_unit; }
};

struct Sim {
    Libs& l;
    Chain chain;
    int32_t mode;
    ages_phys_world world = {};
    ages_physanim_instance inst = {};
    ages_phys_body bodies[kMaxBodies] = {};
    ages_phys_body_state states[kMaxBodies] = {};
    ages_transform component, pose[kMaxBodies], out[kMaxBodies];
    ages_vec3 gravity;

    Sim(Libs& libs, const Chain& c, int32_t sim_space) : l(libs), chain(c), mode(sim_space)
    {
        component = xform(v3(0, 0, 0));
        memcpy(pose, chain.ref, sizeof(pose));
        gravity = mul(l.space.up, -9.81f * l.m());

        ages_phys_world_desc wd = {};
        wd.size = sizeof(wd);
        wd.version = AGES_PHYS_WORLD_DESC_VERSION;
        wd.flags = AGES_PHYS_WORLD_EXPLICIT_GRAVITY;
        wd.gravity = mode == AGES_PHYSANIM_SPACE_WORLD ? gravity : v3(0, 0, 0);
        wd.collision_cull_distance = -1;
        CHECK_OK(l.p->world_create(l.phys.ctx, &wd, &world));

        const ages_asset_id asset = l.next_asset++;
        register_chain(l.a, l.anim.ctx, asset, chain);
        inst = create(l.a, l.anim.ctx, asset, mode);

        ages_phys_body_desc descs[kMaxBodies];
        ages_phys_shape_desc shapes[kMaxBodies];
        CHECK_OK(l.a->instance_build_bodies(l.anim.ctx, inst, &component, pose, descs, kMaxBodies, shapes, kMaxBodies));
        CHECK_OK(l.p->bodies_create(l.phys.ctx, world, descs, chain.count, bodies));
        CHECK_OK(l.a->instance_bind_bodies(l.anim.ctx, inst, bodies, chain.count));
        const uint32_t joint_total = chain.joint_count + chain.control_count;
        ages_phys_joint_desc jd[2 * kMaxBodies];
        ages_phys_joint joints[2 * kMaxBodies];
        CHECK_OK(l.a->instance_build_joints(l.anim.ctx, inst, jd, 2 * kMaxBodies));
        for (uint32_t i = 0; i < joint_total; ++i) CHECK_OK(l.p->joint_create(l.phys.ctx, world, &jd[i], &joints[i]));
        CHECK_OK(l.a->instance_bind_joints(l.anim.ctx, inst, joints, joint_total));
        CHECK_OK(l.p->bodies_get_state(l.phys.ctx, world, bodies, chain.count, states));
    }
    ~Sim()
    {
        CHECK_OK(l.a->instance_destroy(l.anim.ctx, inst));
        CHECK_OK(l.p->world_destroy(l.phys.ctx, world));
    }
    void frame(float dt = 1.0f / 60.0f)
    {
        ages_phys_body_cmd cmds[kMaxBodies * AGES_PHYSANIM_COMMANDS_PER_BODY];
        ages_phys_joint_target targets[kMaxBodies];
        ages_physanim_joint_update updates[kMaxBodies];
        ages_physanim_pre_item pre = {};
        pre.instance = inst;
        pre.dt = dt;
        pre.component = component;
        pre.gravity = gravity;
        pre.pose_model = pose;
        pre.body_states = states;
        pre.out_commands = cmds;
        pre.out_targets = targets;
        pre.out_joint_updates = updates;
        pre.command_capacity = chain.count * AGES_PHYSANIM_COMMANDS_PER_BODY;
        pre.target_capacity = pre.joint_update_capacity = chain.control_count;
        CHECK_OK(l.a->pre_range(l.anim.ctx, &pre, 0, 1));

        CHECK_OK(l.p->bodies_apply(l.phys.ctx, world, cmds, pre.command_count));
        for (uint32_t i = 0; i < pre.joint_update_count; ++i)
            CHECK_OK(l.p->joint_set(l.phys.ctx, world, updates[i].joint, &updates[i].desc));
        if (pre.target_count) CHECK_OK(l.p->joints_set_targets(l.phys.ctx, world, targets, pre.target_count));
        const ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, dt, 1, 0, 0};
        CHECK_OK(l.p->world_step(l.phys.ctx, world, &step));
        CHECK_OK(l.p->bodies_get_state(l.phys.ctx, world, bodies, chain.count, states));

        ages_physanim_post_item post = {};
        post.instance = inst;
        post.alpha = 1.0f;
        post.component = component;
        post.pose_model = pose;
        post.body_states = states;
        post.out_pose_model = out;
        CHECK_OK(l.a->post_range(l.anim.ctx, &post, 0, 1));
    }
    // Metres along a host axis from the origin of SIM space.
    float along(uint32_t body, ages_vec3 axis) const { return test::dot(states[body].transform.pos, axis) / l.m(); }
};

float distance_m(const Libs& l, ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 d = add(a, mul(b, -1.0f));
    return sqrtf(test::dot(d, d)) / l.m();
}

void kinematic_root_leads(Libs& l)
{
    Chain c(l.space, 5, 3.0f);
    c.add_joints();
    Sim s(l, c, AGES_PHYSANIM_SPACE_WORLD);
    for (int f = 1; f <= 120; ++f) {
        const float x = (f < 60 ? float(f) / 60.0f : 1.0f) * l.m();
        for (uint32_t i = 0; i < c.count; ++i) s.pose[i].pos = add(c.ref[i].pos, mul(l.space.right, x));
        s.frame();
    }
    CHECK(s.along(0, l.space.right) > 0.98f);
    CHECK(s.along(4, l.space.right) > 0.5f);
    for (uint32_t i = 1; i < c.count; ++i)
        CHECK_NEAR(distance_m(l, s.states[i].transform.pos, s.states[i - 1].transform.pos), kLink, 0.03);
}

void world_control_holds(Libs& l)
{
    Chain c(l.space, 1, 2.0f);
    c.bodies[0].movement = AGES_PHYSANIM_MOVEMENT_SIMULATED;
    c.add_control(-1, 0, 5.0f, 5.0f);
    Sim s(l, c, AGES_PHYSANIM_SPACE_WORLD);
    for (int f = 0; f < 180; ++f) s.frame();
    CHECK(distance_m(l, s.states[0].transform.pos, c.ref[0].pos) < 0.02f);
}

// A rotation of `angle` about `axis`.
ages_quat axis_angle(ages_vec3 axis, float angle)
{
    const float s = sinf(0.5f * angle);
    return ages_quat{axis.x * s, axis.y * s, axis.z * s, cosf(0.5f * angle)};
}
ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const ages_vec3 t = mul(v3(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x), 2.0f);
    return add(add(v, mul(t, q.w)), v3(u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x));
}

void parent_controls_track_swing(Libs& l)
{
    Chain c(l.space, 5, 3.0f);
    c.add_joints();
    for (int32_t i = 1; i < 5; ++i) c.add_control(i - 1, i, 0.0f, 12.0f);
    Sim s(l, c, AGES_PHYSANIM_SPACE_WORLD);
    float worst = 0.0f;
    for (int f = 1; f <= 240; ++f) {
        const ages_quat q = axis_angle(l.space.forward, 0.4f * sinf(float(f) * 0.05f));
        for (uint32_t i = 1; i < c.count; ++i) {
            const ages_vec3 arm = add(c.ref[i].pos, mul(c.ref[1].pos, -1.0f));
            s.pose[i] = xform(add(c.ref[1].pos, rotate(q, arm)), q);
        }
        s.frame();
        const float error = distance_m(l, s.states[4].transform.pos, s.pose[4].pos);
        if (f > 60 && error > worst) worst = error;
    }
    CHECK(worst < 0.15f);
}

void blend_out_is_exact(Libs& l)
{
    Chain c(l.space, 5, 3.0f);
    c.add_joints();
    Sim s(l, c, AGES_PHYSANIM_SPACE_WORLD);
    for (int f = 0; f < 10; ++f) s.frame();
    CHECK_OK(l.a->blend(l.anim.ctx, s.inst, 0, AGES_PHYSANIM_UPDATE_TARGET_ALL, 0.0f, 0.0f, AGES_EASE_LINEAR));
    s.frame();
    CHECK(memcmp(s.out, s.pose, c.count * sizeof(ages_transform)) == 0);
}

// A character accelerating along `right` leaves the chain's tip behind, whether
// the bodies live in the world or in the component's own space.
void local_matches_world(Libs& l)
{
    float lag[2];
    const int32_t modes[2] = {AGES_PHYSANIM_SPACE_WORLD, AGES_PHYSANIM_SPACE_COMPONENT};
    for (int k = 0; k < 2; ++k) {
        Chain c(l.space, 5, 3.0f);
        c.add_joints();
        Sim s(l, c, modes[k]);
        float x = 0.0f;
        for (int f = 1; f <= 40; ++f) {
            const float t = float(f) / 60.0f;
            x = 3.0f * t * t * l.m();
            s.component.pos = mul(l.space.right, x);
            s.frame();
        }
        lag[k] = s.along(4, l.space.right) - (k == 0 ? x / l.m() : 0.0f);
    }
    CHECK(lag[0] < -0.02f);
    CHECK(lag[1] < -0.02f);
}

// The shortest rotation taking unit vector a onto unit vector b (not opposite).
ages_quat between(ages_vec3 a, ages_vec3 b)
{
    ages_quat q = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 1.0f + test::dot(a, b)};
    const float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return ages_quat{q.x / n, q.y / n, q.z / n, q.w / n};
}

void recovery_facing(Libs& l)
{
    Chain c(l.space, 5, 3.0f);
    c.add_joints();
    Sim s(l, c, AGES_PHYSANIM_SPACE_WORLD);
    const ages_vec3 up = l.space.up, forward = l.space.forward;
    const struct {
        ages_quat rot;
        int32_t facing;
    } cases[] = {{between(forward, up), AGES_PHYSANIM_FACING_UP},
                 {between(forward, mul(up, -1.0f)), AGES_PHYSANIM_FACING_DOWN},
                 {between(up, l.space.right), AGES_PHYSANIM_FACING_SIDE},
                 {identity(), AGES_PHYSANIM_FACING_UPRIGHT}};
    for (const auto& k : cases) {
        s.states[0].transform.rot = k.rot;
        ages_physanim_recovery r = {};
        r.size = sizeof(r);
        r.version = AGES_PHYSANIM_RECOVERY_VERSION;
        CHECK_OK(l.a->instance_recovery(l.anim.ctx, s.inst, &s.component, s.states, c.count, &r));
        CHECK(r.facing == k.facing);
    }
}

ages_loader_binding open_library(const char* name, const char* path, ages_loader_plugin** plugin)
{
    CHECK_OK(ages_loader_open(name, path, plugin));
    ages_loader_binding b = {};
    b.size = sizeof(b);
    CHECK_OK(ages_loader_get(*plugin, &b));
    return b;
}

}  // namespace

int main(int argc, char** argv)
{
    Libs l;
    l.space = argc > 1 && !strcmp(argv[1], "cli") ? test::space_cli() : test::space_unity();
    test::Host host(l.space);
    ages_loader_config config = {};
    config.size = sizeof(config);
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.host = host.get();
    CHECK_OK(ages_loader_init(&config));

    ages_loader_plugin* phys = nullptr;
    ages_loader_plugin* anim = nullptr;
    l.phys = open_library("phys", AGES_PHYS_LIB, &phys);
    l.anim = open_library("physanim", AGES_PHYSANIM_LIB, &anim);
    l.p = static_cast<const ages_phys_api*>(l.phys.api);
    l.a = static_cast<const ages_physanim_api*>(l.anim.api);

    kinematic_root_leads(l);
    world_control_holds(l);
    parent_controls_track_swing(l);
    blend_out_is_exact(l);
    local_matches_world(l);
    recovery_facing(l);

    CHECK_OK(ages_loader_close(anim));
    CHECK_OK(ages_loader_close(phys));
    printf("AGES-PASS physanim integration (%s)\n", argc > 1 ? argv[1] : "unity");
    return 0;
}
