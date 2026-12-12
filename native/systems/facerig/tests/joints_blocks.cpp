// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The 4-wide block layout gives the same bits as a plain row-major product.
#include "ages/epic/ages_facerig_epic.h"
#include "synthetic_rig.hpp"

namespace {

void against_reference()
{
    test::Random rng(7);
    for (uint32_t rows = 1; rows <= 13; ++rows)
        for (uint32_t cols = 0; cols <= 17; ++cols) {
            const uint32_t inputs_count = 24, joints = 4;
            std::vector<float> inputs(inputs_count), values(rows * cols);
            for (float& v : inputs) v = rng.range(-1.0f, 2.0f);
            for (float& v : values) v = rng.range(-3.0f, 3.0f);
            std::vector<uint16_t> in(cols), out(rows);
            for (uint16_t& i : in) i = uint16_t(rng.below(inputs_count));
            for (uint32_t r = 0; r < rows; ++r) out[r] = uint16_t((r * 7u) % (joints * 9u));
            std::vector<float> blocks(size_t(ages_facerig_epic_block_value_count(rows, cols)) + 1u);
            ages_facerig_epic_block_values(values.data(), rows, cols, blocks.data());

            for (uint32_t used = 0; used <= rows; ++used) {
                const uint16_t lod_rows = uint16_t(used);
                ages_facerig_epic_joint_group g = {};
                g.row_count = rows;
                g.col_count = cols;
                g.padded_row_count = (rows + 3u) & ~3u;
                g.lod_row_counts = &lod_rows;
                g.input_indices = in.data();
                g.output_indices = out.data();
                g.values = blocks.data();
                ages_facerig_epic_rig rig = {};
                rig.lod_count = 1;
                rig.joint_count = joints;
                rig.joint_group_count = 1;
                rig.joint_groups = &g;

                std::vector<float> got(joints * 9u, 0.0f), expect(joints * 9u, 0.0f);
                ages_facerig_epic_joints(&rig, 0, inputs.data(), got.data());
                for (uint32_t r = 0; r < used; ++r) {
                    float acc = 0.0f;
                    for (uint32_t c = 0; c < cols; ++c) acc += values[r * cols + c] * inputs[in[c]];
                    expect[out[r]] = acc;
                }
                CHECK(memcmp(got.data(), expect.data(), got.size() * sizeof(float)) == 0);
            }
        }
}

// Hand values for the small rig: jaw_open 0.5, brow_up 1 -> corrective 0.25.
void small_rig_values()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    CHECK(p.add(1, p.cook(rig.desc())) == AGES_OK);
    const ages_facerig_instance h = p.create(1);
    test::Output out(p.info(1));
    const float raw[3] = {0.5f, 1.0f, 0.4f};
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    CHECK(out.result == AGES_OK);
    // jaw ty = -0.02 * 0.5 - 0.004 * 0.25; jaw tz = 0.003 * 0.5 + 0.001 * 0.25
    CHECK_NEAR(out.joints[1].pos.y, -0.011, 1e-7);
    CHECK_NEAR(out.joints[1].pos.z, 0.00175, 1e-7);
    CHECK_NEAR(out.joints[2].pos.y, 0.003, 1e-7);
    // jaw rx = 0.4 * 0.5 + 0.1 * 0.25 = 0.225 rad
    CHECK_NEAR(out.joints[1].rot.x, sin(0.1125), 1e-6);
    CHECK_NEAR(out.joints[1].rot.w, cos(0.1125), 1e-6);
    // head rz = 0.05 * 0.5 + 0.02 * 0.25 = 0.03 rad
    CHECK_NEAR(out.joints[0].rot.z, sin(0.015), 1e-6);
    // brow rz = 0.3 * 1 - 0.2 * 0.4 = 0.22; brow sx delta = 0.1 * 1 + 0.05 * 0.4 = 0.12
    CHECK_NEAR(out.joints[2].rot.z, sin(0.11), 1e-6);
    CHECK_NEAR(out.joints[2].scale.x, 0.12, 1e-6);
    CHECK_NEAR(out.joints[2].scale.y, 0.0, 0.0);
    CHECK_NEAR(out.blends[0], 0.5, 1e-7);
    CHECK_NEAR(out.maps[0], 0.5 * 1.0 + 0.25 * 0.4, 1e-6);

    // Composed = neutral with the delta. brow neutral is 90 degrees about X.
    test::Output composed(p.info(1));
    composed.evaluate(p, h, AGES_FACERIG_FRAME_OUTPUT_COMPOSED);
    CHECK_NEAR(composed.joints[1].pos.y, -0.1 - 0.011, 1e-6);
    CHECK_NEAR(composed.joints[2].scale.x, 1.12, 1e-6);
    const double s = sqrt(0.5), sz = sin(0.11), cz = cos(0.11);
    // (s, 0, 0, s) * (0, 0, sz, cz)
    CHECK_NEAR(composed.joints[2].rot.x, s * cz, 1e-6);
    CHECK_NEAR(composed.joints[2].rot.y, -s * sz, 1e-6);
    CHECK_NEAR(composed.joints[2].rot.z, s * sz, 1e-6);
    CHECK_NEAR(composed.joints[2].rot.w, s * cz, 1e-6);
}

}  // namespace

int main()
{
    test::section("joint blocks equal the row-major product", against_reference);
    test::section("small rig joint values", small_rig_values);
    CHECK(test::g_live == 0);
    return test::done();
}
