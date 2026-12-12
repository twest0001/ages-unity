// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Auto rotate and auto focus, driven through run_node.
#include "camera_test.hpp"

int main()
{
    test::section("auto rotate waits, then turns the control rotation to the pivot's forward", [] {
        test::Host host;
        ages_camera_epic_context context = {};
        context.pivot.rot = {0, 0, 0, 1};
        ages_vec3 control = {1.0f, 0.0f, 0.0f};
        ages_camera_epic_node_context nc = {};
        nc.space = &host.space;
        nc.context = &context;
        nc.control_rotation = &control;
        nc.dt = 0.1f;
        ages_camera_node node = {};
        node.type = AGES_CAMERA_NODE_AUTO_ROTATE;
        node.flags = 1;
        node.p[0] = 0.5f; // wait
        node.p[1] = 0.1f; // threshold
        ages_camera_epic_node_state state = {};
        ages_camera_pose pose = {};
        for (int i = 0; i < 4; ++i) ages_camera_epic_run_node(&node, &nc, &state, &pose);
        CHECK(control.x == 1.0f);
        for (int i = 0; i < 3; ++i) ages_camera_epic_run_node(&node, &nc, &state, &pose);
        CHECK_NEAR(control.x, 0.0, 1e-4); // no interpolator: at once
    });
    test::section("auto focus without damping is the target distance", [] {
        test::Host host;
        ages_camera_epic_context context = {};
        ages_camera_epic_node_context nc = {};
        nc.space = &host.space;
        nc.context = &context;
        nc.dt = 0.1f;
        ages_camera_node node = {};
        node.type = AGES_CAMERA_NODE_AUTO_FOCUS;
        ages_camera_epic_node_state state = {};
        ages_camera_pose pose = {};
        pose.target_distance = 4.0f;
        ages_camera_epic_run_node(&node, &nc, &state, &pose);
        pose.target_distance = 7.0f;
        ages_camera_epic_run_node(&node, &nc, &state, &pose);
        CHECK_NEAR(pose.focus_distance, 7.0, 1e-5);
    });
    return test::done();
}
