// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hair falling onto a sphere ends up on its surface, not inside.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx;
        ages_hair_collider c = {};
        c.type = AGES_HAIR_COLLIDER_SPHERE;
        c.radius = 6.0f; // cm
        c.a = {12.0f, 3.0f, test::kHeight - 8.0f};
        c.rot = {0, 0, 0, 1};
        fx.colliders.push_back(c);
        // The default bend stiffness holds the groomed shape; soften it so the strands fall.
        ages_hair_params soft = fx.params();
        soft.bend_stiffness_gpa = 1e-5f;
        CHECK(fx.api->instance_set_params(fx.ctx, fx.inst, &soft) == AGES_OK);
        uint32_t contacts = 0u;
        for (int i = 0; i < 180; ++i) {
            fx.step();
            contacts += fx.stats.contact_count;
        }
        CHECK(contacts > 0u);
        for (const ages_hair_debug_point& p : fx.points()) CHECK(test::length(p.position, c.a) > c.radius - 0.2f);
    }
    return test::done("collision_no_penetration");
}
