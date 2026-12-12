// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Strands droop under gravity and shaking without stretching; roots stay attached.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx;
        const std::vector<ages_hair_debug_point> rest = fx.points();
        float worst = 0.0f;
        for (int i = 0; i < 240; ++i) {
            fx.transform.pos.y = 3.0f * sinf((float)i * 0.15f); // cm
            fx.step();
            const std::vector<ages_hair_debug_point> now = fx.points();
            for (uint32_t k = 0u; k < fx.guide_points; ++k) {
                if (k % test::kPoints == 0u) {
                    CHECK(test::length(now[k].position, rest[k].position) < 1e-2f);
                    continue;
                }
                const float a = test::length(now[k].position, now[k - 1u].position);
                const float b = test::length(rest[k].position, rest[k - 1u].position);
                const float error = fabsf(a - b) / b;
                if (error > worst) worst = error;
            }
        }
        printf("  worst segment length error %.3f %%\n", (double)(worst * 100.0f));
        CHECK(worst < 0.05f);
        // The tips ended below where they started.
        float drop = 0.0f;
        const std::vector<ages_hair_debug_point> now = fx.points();
        for (uint32_t k = test::kPoints - 1u; k < fx.guide_points; k += test::kPoints)
            drop += rest[k].position.z - now[k].position.z;
        CHECK(drop > 0.0f);
    }
    return test::done("inextensible");
}
