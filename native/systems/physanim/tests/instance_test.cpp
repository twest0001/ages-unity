// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances and the spawn protocol: sizes, call order, handles and scale.
#include <string.h>

#include "physanim_rig.hpp"

using namespace rig;

int main()
{
    test::Host host(test::space_unity());
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    const ages_physanim_api* api = static_cast<const ages_physanim_api*>(desc->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK_OK(desc->init(host.get(), &ctx));

    Chain chain(test::space_unity(), 4, 2.0f);
    chain.add_joints();
    for (int32_t i = 1; i < 4; ++i) chain.add_control(i - 1, i, 2.0f, 4.0f);
    register_chain(api, ctx, 1, chain);

    ages_physanim_instance_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_PHYSANIM_INSTANCE_DESC_VERSION;
    d.ragdoll = 2;
    d.scale = 1.0f;
    ages_physanim_instance inst = {};
    CHECK(api->instance_create(ctx, &d, &inst) == AGES_ERR_NOT_FOUND);
    d.ragdoll = 1;
    d.scale = 0.0f;
    CHECK(api->instance_create(ctx, &d, &inst) == AGES_ERR_INVALID_ARG);
    d.scale = 2.0f;
    CHECK_OK(api->instance_create(ctx, &d, &inst));
    CHECK(api->asset_unregister(ctx, 1) == AGES_ERR_STATE);

    ages_physanim_layout layout = {};
    layout.size = sizeof(layout);
    layout.version = AGES_PHYSANIM_LAYOUT_VERSION;
    CHECK_OK(api->instance_layout(ctx, inst, &layout));
    CHECK(layout.bone_count == 4 && layout.body_count == 4 && layout.shape_count == 4);
    CHECK(layout.limit_joint_count == 3 && layout.control_count == 3 && layout.joint_total == 6);
    CHECK(layout.command_capacity == 4 * AGES_PHYSANIM_COMMANDS_PER_BODY);

    const ages_transform component = xform(v3(0, 0, 0));
    ages_phys_body_desc bodies[4];
    ages_phys_shape_desc shapes[4];
    CHECK(api->instance_build_bodies(ctx, inst, &component, chain.ref, bodies, 3, shapes, 4) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK_OK(api->instance_build_bodies(ctx, inst, &component, chain.ref, bodies, 4, shapes, 4));
    // The pose already includes the scale; masses and shapes take it here.
    CHECK_NEAR(bodies[1].mass, 8.0f, 1e-5);
    CHECK_NEAR(shapes[1].radius, 0.12f, 1e-6);
    CHECK_NEAR(bodies[1].transform.pos.y, chain.ref[1].pos.y, 1e-6);

    ages_phys_joint_desc joint_descs[6];
    CHECK(api->instance_build_joints(ctx, inst, joint_descs, 6) == AGES_ERR_STATE);

    ages_phys_body_cmd cmds[4 * AGES_PHYSANIM_COMMANDS_PER_BODY];
    ages_phys_joint_target targets[3];
    ages_physanim_joint_update updates[3];
    ages_physanim_pre_item pre = {};
    pre.instance = inst;
    pre.dt = 1.0f / 60.0f;
    pre.component = component;
    pre.pose_model = chain.ref;
    pre.out_commands = cmds;
    pre.out_targets = targets;
    pre.out_joint_updates = updates;
    pre.command_capacity = 4 * AGES_PHYSANIM_COMMANDS_PER_BODY;
    pre.target_capacity = pre.joint_update_capacity = 3;
    CHECK(api->pre_range(ctx, &pre, 0, 1) == AGES_ERR_STATE);
    CHECK(pre.result == AGES_ERR_STATE && pre.command_count == 0);

    ages_phys_body handles[4];
    for (uint32_t i = 0; i < 4; ++i) handles[i].id = (uint64_t(1) << 32) | (i + 1);
    CHECK(api->instance_bind_bodies(ctx, inst, handles, 3) == AGES_ERR_INVALID_ARG);
    CHECK_OK(api->instance_bind_bodies(ctx, inst, handles, 4));
    CHECK_OK(api->instance_build_joints(ctx, inst, joint_descs, 6));
    CHECK(joint_descs[0].body0.id == handles[1].id && joint_descs[0].body1.id == handles[0].id);
    CHECK(joint_descs[3].flags & AGES_PHYS_JOINT_DISABLED);  // a control joint before its drive

    CHECK_OK(api->instance_destroy(ctx, inst));
    CHECK(api->instance_destroy(ctx, inst) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->instance_layout(ctx, inst, &layout) == AGES_ERR_INVALID_HANDLE);
    CHECK_OK(api->asset_unregister(ctx, 1));

    desc->shutdown(ctx);
    CHECK(host.live.load() == 0);
    printf("AGES-PASS physanim instance\n");
    return 0;
}
