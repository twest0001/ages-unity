// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Twist/swing evaluator, called directly: no description or blob carries setups yet.
#include "facerig_test.hpp"

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_facerig_epic.h"

namespace dm = ages::dmath;

namespace {

const float kDeg = dm::kPi / 180.0f;
const uint16_t kQuat[4] = {0, 1, 2, 3};
const uint16_t kJoints[3] = {0, 1, 2};
const float kWeights[3] = {0.0f, 0.5f, 1.0f};

ages_quat about(float x, float y, float z, float degrees)
{
    return dm::quat_axis_angle(dm::v3(x, y, z), degrees * kDeg);
}

// Runs one setup over three output joints; attrs is [3 joints * 9].
void run(ages_facerig_epic_twist_setup setup, ages_quat input, int radians, int sequence,
         const int32_t sign[3], float* attrs)
{
    ages_facerig_epic_twist_swing_data data = {};
    data.setup_count = 1;
    data.angle_unit_radians = radians;
    data.sequence = sequence;
    for (int i = 0; i < 3; ++i) data.sign[i] = sign[i];
    data.setups = &setup;
    ages_facerig_epic_rig rig = {};
    rig.twist_swing = &data;
    const float inputs[4] = {input.x, input.y, input.z, input.w};
    for (int i = 0; i < 27; ++i) attrs[i] = 7.0f; // translation and scale must stay
    ages_facerig_epic_twist_swing(&rig, 0, inputs, attrs);
}

ages_facerig_epic_twist_setup twist_half()
{
    ages_facerig_epic_twist_setup s = {};
    s.twist_count = 3;
    s.twist_inputs = kQuat;
    s.twist_weights = kWeights;
    s.twist_joints = kJoints;
    return s;
}

ages_facerig_epic_twist_setup swing_half()
{
    ages_facerig_epic_twist_setup s = {};
    s.swing_count = 3;
    s.swing_inputs = kQuat;
    s.swing_weights = kWeights;
    s.swing_joints = kJoints;
    return s;
}

void expect(const float* attrs, int joint, float x, float y, float z)
{
    CHECK_NEAR(attrs[joint * 9 + 3], x, 2e-2);
    CHECK_NEAR(attrs[joint * 9 + 4], y, 2e-2);
    CHECK_NEAR(attrs[joint * 9 + 5], z, 2e-2);
    CHECK(attrs[joint * 9 + 0] == 7.0f);
    CHECK(attrs[joint * 9 + 8] == 7.0f);
}

const int32_t kPlus[3] = {1, 1, 1};

void twist_only()
{
    float attrs[27];
    run(twist_half(), about(1, 0, 0, 60), 0, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus, attrs);
    expect(attrs, 0, 60, 0, 0);
    expect(attrs, 1, 30, 0, 0);
    expect(attrs, 2, 0, 0, 0);
    run(twist_half(), about(1, 0, 0, 60), 1, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus, attrs);
    expect(attrs, 0, 60 * kDeg, 0, 0);
    const int32_t minus_x[3] = {-1, 1, 1};
    run(twist_half(), about(1, 0, 0, 60), 0, AGES_FACERIG_EPIC_SEQ_XYZ, minus_x, attrs);
    expect(attrs, 0, -60, 0, 0);
}

void swing_only()
{
    float attrs[27];
    run(swing_half(), about(0, 0, 1, 90), 0, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus, attrs);
    expect(attrs, 0, 0, 0, -90);
    expect(attrs, 1, 0, 0, -45);
    expect(attrs, 2, 0, 0, 0);
}

void merged()
{
    ages_facerig_epic_twist_setup s = swing_half();
    const ages_quat input = dm::quat_mul(about(0, 0, 1, 40), about(1, 0, 0, 60));
    float attrs[27];
    run(s, input, 0, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus, attrs);
    expect(attrs, 2, -60, 0, 0); // swing fully removed: the inverted twist alone
    s.twist_count = 3;
    s.twist_inputs = kQuat;
    s.twist_weights = kWeights;
    s.twist_joints = kJoints;
    run(s, input, 0, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus, attrs); // twist writes the same joints last
    expect(attrs, 0, -60, 0, 0);
    expect(attrs, 1, -30, 0, 0);
}

// A swing weight of 0 outputs the inverse of the input, so every sequence's Euler
// extraction must rebuild it through euler_to_quat.
void every_sequence()
{
    const int32_t signs[2][3] = {{1, 1, 1}, {-1, 1, -1}};
    const float angles[][3] = {{10, 20, 30}, {-50, 15, 40}, {35, -45, -25}};
    for (const auto& sign : signs)
        for (int seq = AGES_FACERIG_EPIC_SEQ_XYZ; seq <= AGES_FACERIG_EPIC_SEQ_ZYX; ++seq)
            for (const auto& a : angles) {
                const ages_quat input = ages_facerig_epic_euler_to_quat(
                    a[0] * kDeg, a[1] * kDeg, a[2] * kDeg, AGES_FACERIG_EPIC_SEQ_XYZ, kPlus);
                float attrs[27];
                run(swing_half(), input, 1, seq, sign, attrs);
                const ages_quat got = ages_facerig_epic_euler_to_quat(attrs[3], attrs[4], attrs[5], seq, sign);
                const ages_quat want = dm::quat_conjugate(input);
                const float d = got.x * want.x + got.y * want.y + got.z * want.z + got.w * want.w;
                CHECK_NEAR(d < 0 ? -d : d, 1.0, 1e-5);
            }
}

}  // namespace

int main()
{
    test::section("twist only", twist_only);
    test::section("swing only", swing_only);
    test::section("twist and swing from one joint", merged);
    test::section("Euler output in every sequence", every_sequence);
    return test::done();
}
