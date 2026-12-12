// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Correctives: min(1, weight product * product of clamped inputs).
#include "synthetic_rig.hpp"

namespace {

void run(float weight_scale)
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    rig.terms[0].weight = weight_scale;  // product of weights = weight_scale * 0.5
    CHECK(p.add(1, p.cook(rig.desc())) == AGES_OK);
    const ages_facerig_instance h = p.create(1);
    test::Output out(p.info(1));
    const float values[] = {-2.0f, 0.0f, 0.2f, 0.5f, 0.8f, 1.0f, 3.0f};
    for (float a : values)
        for (float b : values) {
            const float raw[3] = {a, b, 0.0f};
            out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
            const std::vector<float> c = p.values(h, AGES_FACERIG_STAGE_CORRECTIVE);
            CHECK(c.size() == 1);
            const double ca = a < 0 ? 0 : (a > 1 ? 1 : a), cb = b < 0 ? 0 : (b > 1 ? 1 : b);
            double expect = double(weight_scale) * 0.5 * ca * cb;
            if (expect > 1.0) expect = 1.0;
            CHECK_NEAR(c[0], expect, 1e-6);
            // The corrective drives blend shape 1.
            CHECK_NEAR(out.blends[1], expect, 1e-6);
        }
}

void plain() { run(1.0f); }
void clamped() { run(8.0f); }

}  // namespace

int main()
{
    test::section("correctives", plain);
    test::section("correctives with weights above one", clamped);
    CHECK(test::g_live == 0);
    return test::done();
}
