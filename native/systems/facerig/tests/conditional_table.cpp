// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The GUI -> raw piecewise-linear table, and its best-effort inverse.
#include "ages/epic/ages_facerig_epic.h"
#include "synthetic_rig.hpp"

namespace {

void rows_directly()
{
    // out = 2 * in - 0.5 on [0, 1], clamped to [0, 1].
    const ages_facerig_map_row ramp[] = {{0, 0, 0.0f, 1.0f, 2.0f, -0.5f}};
    const float ins[] = {0.5f, 0.1f, 0.9f, 1.5f, -0.1f};
    const float expect[] = {0.5f, 0.0f, 1.0f, 0.0f, 0.0f};
    for (int i = 0; i < 5; ++i) {
        float out = 9.0f;
        ages_facerig_epic_map_forward(ramp, 1, &ins[i], &out, 1);
        CHECK_NEAR(out, expect[i], 0.0);
    }
    // After a hit, later consecutive rows with the same (input, output) are skipped...
    const ages_facerig_map_row run[] = {{0, 0, 0.0f, 0.5f, 1.0f, 0.0f}, {0, 0, 0.25f, 1.0f, 1.0f, 0.0f}};
    float in = 0.4f, out = 0.0f;
    ages_facerig_epic_map_forward(run, 2, &in, &out, 1);
    CHECK_NEAR(out, 0.4, 1e-7);
    in = 0.75f;  // misses the first row, hits the second
    ages_facerig_epic_map_forward(run, 2, &in, &out, 1);
    CHECK_NEAR(out, 0.75, 1e-7);
    // ...but not when another row sits between them.
    const ages_facerig_map_row split[] = {
        {0, 0, 0.0f, 1.0f, 0.5f, 0.0f}, {0, 1, 0.0f, 1.0f, 1.0f, 0.0f}, {0, 0, 0.0f, 1.0f, 0.25f, 0.0f}};
    float two[2] = {};
    in = 0.8f;
    ages_facerig_epic_map_forward(split, 3, &in, two, 2);
    CHECK_NEAR(two[0], 0.6, 1e-6);
    CHECK_NEAR(two[1], 0.8, 1e-6);
}

void through_the_api()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    CHECK(p.add(1, p.cook(rig.desc())) == AGES_OK);
    const ages_facerig_instance h = p.create(1);
    test::Output out(p.info(1));

    const float cases[][2] = {{0.7f, 0.4f}, {0.0f, -0.3f}, {1.0f, 0.0f}, {0.25f, -1.0f}};
    for (const auto& c : cases) {
        const float jaw = c[0], brow = c[1];
        out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, c);
        CHECK(out.result == AGES_OK);
        const std::vector<float> raw = p.values(h, AGES_FACERIG_STAGE_RAW);
        CHECK(raw.size() == 3);
        CHECK_NEAR(raw[0], jaw, 1e-6);
        CHECK_NEAR(raw[1], brow > 0 ? brow : 0.0f, 1e-6);
        CHECK_NEAR(raw[2], brow < 0 ? -brow : 0.0f, 1e-6);

        // Write the same raw values and ask for the GUI that makes them.
        CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_RAW_CONTROL, nullptr, raw.data(), 3) == AGES_OK);
        float gui[2] = {9, 9};
        uint32_t n = 0;
        CHECK(p.api->raw_to_gui(p.ctx, h, gui, 2, &n) == AGES_OK);
        CHECK(n == 2);
        CHECK_NEAR(gui[0], jaw, 1e-6);
        CHECK_NEAR(gui[1], brow, 1e-6);
    }

    // A raw write after a GUI write keeps the other GUI-derived values.
    const float gui[2] = {0.6f, 0.2f};
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_GUI_CONTROL, nullptr, gui, 2) == AGES_OK);
    p.set(h, AGES_FACERIG_KIND_RAW_CONTROL, 2, 0.5f);
    const std::vector<float> raw = p.values(h, AGES_FACERIG_STAGE_RAW);
    CHECK_NEAR(raw[0], 0.6, 1e-6);
    CHECK_NEAR(raw[1], 0.2, 1e-6);
    CHECK_NEAR(raw[2], 0.5, 1e-6);
}

}  // namespace

int main()
{
    test::section("conditional table rows", rows_directly);
    test::section("GUI to raw and back through the API", through_the_api);
    CHECK(test::g_live == 0);
    return test::done();
}
