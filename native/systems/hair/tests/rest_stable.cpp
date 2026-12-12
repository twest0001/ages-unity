// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// With no gravity, wind or motion a groom keeps its rest shape.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx;
        ages_hair_params p = fx.params();
        p.gravity_m_s2[0] = p.gravity_m_s2[1] = p.gravity_m_s2[2] = 0.0f;
        CHECK(fx.api->instance_set_params(fx.ctx, fx.inst, &p) == AGES_OK);
        for (int i = 0; i < 120; ++i) fx.step();
        for (const ages_hair_gpu_guide_delta& d : fx.deltas)
            CHECK(fabsf(d.delta[0]) < 1e-2f && fabsf(d.delta[1]) < 1e-2f && fabsf(d.delta[2]) < 1e-2f);
    }
    return test::done("rest_stable");
}
