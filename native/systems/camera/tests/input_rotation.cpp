// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "camera_test.hpp"

int main()
{
    test::section("look input is a rate, pitch is limited and yaw wraps", [] {
        ages_camera_epic_context context = {};
        ages_camera_epic_variable look = {};
        look.id = ages_name_id(AGES_CAMERA_VARNAME_LOOK_INPUT);
        look.type = AGES_CAMERA_VAR_VEC2;
        look.value[0] = 1.0f;
        look.value[1] = 1.0f;
        ages_vec3 control = {0.0f, 0.0f, 0.0f};
        ages_camera_epic_node_context nc = {};
        nc.context = &context;
        nc.view_variables = &look;
        nc.view_variable_count = 1;
        nc.control_rotation = &control;
        nc.dt = 0.5f;
        ages_camera_node node = {};
        node.type = AGES_CAMERA_NODE_INPUT_ROTATE;
        node.p[0] = 2.0f; // yaw rad/s
        node.p[1] = 2.0f;
        node.p[2] = -0.5f;
        node.p[3] = 0.5f;
        ages_camera_epic_input_rotate(&node, &nc);
        CHECK_NEAR(control.x, 1.0, 1e-6);
        CHECK_NEAR(control.y, 0.5, 1e-6);
        control.x = 3.0f;
        ages_camera_epic_input_rotate(&node, &nc);
        CHECK_NEAR(control.x, 4.0 - 2.0 * M_PI, 1e-5);
    });
    return test::done();
}
