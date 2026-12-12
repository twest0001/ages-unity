// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Pose drivers through rig_cook: raw 0 is a scalar, raw 1 a multiplier, raw 2..5
// a quaternion; two poses write pose controls 6 and 7 with weights 1 and 2.
#include "facerig_test.hpp"

#include <math.h>

namespace {

const float kQuarter = 1.57079633f;

struct Driver {
    const char* names[6] = {"x", "gain", "qx", "qy", "qz", "qw"};
    float defaults[6] = {0, 1, 0, 0, 0, 1};
    uint16_t scalar_input[1] = {0};
    uint16_t quat_inputs[4] = {2, 3, 4, 5};
    uint16_t pose_list[2] = {0, 1};
    float scalar_targets[2] = {0, 1};
    float quat_targets[8] = {0, 0, 0, 1, 0.70710678f, 0, 0, 0.70710678f};
    uint16_t gain[1] = {1};
    uint16_t out0[1] = {6}, out1[1] = {7};
    float w0[1] = {1}, w1[1] = {2};
    ages_facerig_pose poses[2] = {};
    ages_facerig_pose_solver solver = {};
    uint32_t lods[2] = {1, 0};

    Driver()
    {
        poses[0] = {1.0f, 0, 1, 0, nullptr, out0, w0};
        poses[1] = {1.0f, 0, 1, 0, nullptr, out1, w1};
        solver.input_count = 1;
        solver.pose_count = 2;
        solver.inputs = scalar_input;
        solver.poses = pose_list;
        solver.targets = scalar_targets;
        solver.weight_function = AGES_FACERIG_KERNEL_LINEAR;
        solver.radius = 1.0f;
    }
    void quaternion(uint8_t method, uint8_t axis)
    {
        solver.input_count = 4;
        solver.inputs = quat_inputs;
        solver.targets = quat_targets;
        solver.distance_method = method;
        solver.twist_axis = axis;
        solver.radius = kQuarter;
    }
    ages_facerig_rig_desc desc()
    {
        ages_facerig_rig_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_FACERIG_RIG_DESC_VERSION;
        d.lod_count = 2;
        d.raw_count = 6;
        d.raw_names = names;
        d.raw_defaults = defaults;
        d.pose_control_count = 2;
        d.pose_solver_count = 1;
        d.driver_pose_count = 2;
        d.pose_solvers = &solver;
        d.poses = poses;
        d.lod_pose_solver_counts = lods;
        return d;
    }
};

// Cooks the driver, evaluates raw = {x, gain, quaternion} and checks both controls.
void check(Driver& driver, float x, float gain, float angle, float expect0, float expect1, uint32_t lod = 0)
{
    test::Plugin p;
    CHECK(p.add(1, p.cook(driver.desc())) == AGES_OK);
    const ages_facerig_instance h = p.create(1, lod);
    test::Output out(p.info(1));
    const float raw[6] = {x, gain, float(sin(angle * 0.5f)), 0, 0, float(cos(angle * 0.5f))};
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    const std::vector<float> pose = p.values(h, AGES_FACERIG_STAGE_POSE);
    CHECK(pose.size() == 2);
    if (pose.size() != 2) return;
    CHECK_NEAR(pose[0], expect0, 1e-3);
    CHECK_NEAR(pose[1], expect1, 1e-3);
}

void euclidean()
{
    Driver d;
    check(d, 0.25f, 1, 0, 0.75f, 0.5f);
    check(d, 0.25f, 1, 0, 0.0f, 0.0f, 1); // LOD 1 runs no solver
    d.solver.radius = 2.0f;               // sum 1.5, scaled back to 1
    check(d, 0.5f, 1, 0, 0.5f, 1.0f);
}

void automatic_radius()
{
    Driver d;
    d.scalar_targets[1] = 2.0f;
    d.solver.radius = 0.0f;
    d.solver.automatic_radius = 1;
    check(d, 0.5f, 1, 0, 0.75f, 0.5f);
}

void pose_scale_and_multiplier()
{
    Driver d;
    d.poses[0].scale = 0.5f;
    d.poses[1].input_count = 1;
    d.poses[1].inputs = d.gain;
    check(d, 0.25f, 0.5f, 0, 0.375f, 0.25f);
}

void gaussian()
{
    Driver d;
    d.solver.weight_function = AGES_FACERIG_KERNEL_GAUSSIAN;
    check(d, 1.0f, 1, 0, 0.268941f, 1.462117f);
    d.solver.solver_type = AGES_FACERIG_POSE_INTERPOLATIVE; // exact at each target
    check(d, 0.0f, 1, 0, 1.0f, 0.0f);
    check(d, 1.0f, 1, 0, 0.0f, 2.0f);
}

void angular()
{
    const uint8_t methods[3][2] = {{AGES_FACERIG_DISTANCE_QUATERNION, 0},
                                   {AGES_FACERIG_DISTANCE_TWIST, 0},
                                   {AGES_FACERIG_DISTANCE_SWING, 1}};
    for (const auto& m : methods) {
        Driver d;
        d.quaternion(m[0], m[1]);
        check(d, 0, 1, 0.0f, 1.0f, 0.0f);
        check(d, 0, 1, kQuarter * 0.5f, 0.5f, 1.0f);
    }
}

void defaults()
{
    Driver d;
    d.quaternion(AGES_FACERIG_DISTANCE_QUATERNION, 0);
    test::Plugin p;
    CHECK(p.add(1, p.cook(d.desc())) == AGES_OK);
    const ages_facerig_rig_info info = p.info(1);
    CHECK(info.pose_count == 2);
    CHECK((info.flags & AGES_FACERIG_RIG_HAS_POSE_DRIVERS) != 0);
    const ages_facerig_instance h = p.create(1);
    test::Output out(info);
    out.evaluate(p, h); // nothing set: w starts at 1, so the identity pose is active
    const std::vector<float> pose = p.values(h, AGES_FACERIG_STAGE_POSE);
    CHECK(pose.size() == 2);
    if (pose.size() == 2) CHECK_NEAR(pose[0], 1.0, 1e-3);
}

void rejected()
{
    test::Plugin p;
    auto fails = [&p](Driver& d) {
        test::Bytes out;
        const ages_writer w = {&out, test::write_bytes};
        const ages_facerig_rig_desc desc = d.desc();
        return p.api->rig_cook(p.ctx, &desc, &w) == AGES_ERR_INVALID_ARG && out.empty();
    };
    Driver output;
    output.out0[0] = 0; // not a pose control
    CHECK(fails(output));
    Driver groups;
    groups.solver.distance_method = AGES_FACERIG_DISTANCE_QUATERNION; // one input is no quaternion
    CHECK(fails(groups));
    Driver radius;
    radius.solver.radius = 0.0f;
    CHECK(fails(radius));
    Driver pose;
    pose.pose_list[1] = 2;
    CHECK(fails(pose));
}

}  // namespace

int main()
{
    test::section("euclidean distances", euclidean);
    test::section("automatic radius", automatic_radius);
    test::section("pose scale and multiplier", pose_scale_and_multiplier);
    test::section("gaussian, additive and interpolative", gaussian);
    test::section("quaternion, twist and swing distances", angular);
    test::section("quaternion defaults", defaults);
    test::section("bad descriptions", rejected);
    CHECK(test::g_live == 0);
    return test::done();
}
