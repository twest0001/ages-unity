// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Panning and dolly framing: a target starts at the ideal point, stays put
// inside the dead zone and is brought back once outside the soft zone.
#include "camera_test.hpp"

static float screen_x(const test::Host& host, const ages_camera_pose& pose, ages_vec3 target)
{
    float s, c;
    s = sinf(pose.fov_y * 0.5f);
    c = cosf(pose.fov_y * 0.5f);
    const ages_vec3 right = {1, 0, 0}, forward = {0, 0, 1};
    const auto rotate = [&](ages_vec3 v) {
        const ages_quat q = pose.rotation;
        const ages_vec3 t = {2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
        return ages_vec3{v.x + q.w * t.x + q.y * t.z - q.z * t.y, v.y + q.w * t.y + q.z * t.x - q.x * t.z,
                         v.z + q.w * t.z + q.x * t.y - q.y * t.x};
    };
    (void)host;
    const ages_vec3 r = rotate(right), f = rotate(forward);
    const ages_vec3 rel = {target.x - pose.position.x, target.y - pose.position.y, target.z - pose.position.z};
    const float x = rel.x * r.x + rel.y * r.y + rel.z * r.z, z = rel.x * f.x + rel.y * f.y + rel.z * f.z;
    return x / (z * 2.0f * (s / c) * (16.0f / 9.0f));
}

int main()
{
    for (int32_t type : {AGES_CAMERA_NODE_FRAMING_PANNING, AGES_CAMERA_NODE_FRAMING_DOLLY}) {
        test::section(type == AGES_CAMERA_NODE_FRAMING_DOLLY ? "dolly" : "panning", [type] {
            test::Host host;
            ages_camera_target target = {};
            target.position = {0, 0, 10};
            target.weight = 1.0f;
            ages_camera_epic_context context = {};
            context.targets = &target;
            context.target_count = 1;
            ages_camera_epic_node_context nc = {};
            nc.space = &host.space;
            nc.context = &context;
            nc.dt = 1.0f / 60.0f;
            nc.aspect = 16.0f / 9.0f;
            ages_camera_node node = {};
            node.type = type;
            node.flags = AGES_CAMERA_FRAMING_LATERAL | AGES_CAMERA_FRAMING_VERTICAL | AGES_CAMERA_FRAMING_INIT_IDEAL;
            for (int i = 2; i < 6; ++i) node.p[i] = 0.1f;
            for (int i = 6; i < 10; ++i) node.p[i] = 0.2f;
            node.p[10] = 8.0f;
            ages_camera_epic_node_state state = {};
            const auto run = [&] {
                ages_camera_pose pose = {};
                ages_camera_epic_pose_default(&host.space, &pose);
                ages_camera_epic_run_framing(&node, &nc, &state, &pose);
                return pose;
            };
            CHECK_NEAR(screen_x(host, run(), target.position), 0.0, 1e-3);
            target.position.x = 8.0f; // beyond the soft zone
            ages_camera_pose pose = run();
            CHECK(fabsf(screen_x(host, pose, target.position)) <= 0.31f);
            for (int i = 0; i < 600; ++i) pose = run();
            CHECK(fabsf(screen_x(host, pose, target.position)) <= 0.11f); // at least back in the dead zone
        });
    }
    return test::done();
}
