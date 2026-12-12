// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A character capsule sweeping down onto a stair edge from the side: `normal` is
// the separation normal, `impact_normal` the tread (the face most against the
// sweep), as the movement system's step-up needs.
#include "solver_common.hpp"

using namespace test;

int main()
{
    const ages_space spaces[3] = {space_unity(), space_ue(), space_godot()};
    for (const ages_space& space : spaces) {
        Phys p(space);
        const ages_phys_world w = p.world();
        // A 35 cm stair: top at 0.35 m, riser facing back at forward 0.
        p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, 0.175f, 0.5f), p.box(0.5f, 0.175f, 0.5f));

        ages_phys_char_query_config config = {};
        config.size = sizeof(config);
        config.version = AGES_PHYS_CHAR_QUERY_CONFIG_VERSION;
        config.world = w;
        ages_phys_char_provider provider = {};
        CHECK_OK(p.api->char_query_provider(p.ctx, w, &config, &provider));

        // The axis is short of the edge by 0.9 radius, so the contact is mostly sideways.
        constexpr float kRadius = 0.34f;
        ages_phys_char_query q = {};
        q.kind = AGES_PHYS_CHAR_QUERY_SWEEP_CAPSULE;
        q.start = p.ruf(0, 2, -0.9f * kRadius);
        q.end = p.ruf(0, 0, -0.9f * kRadius);
        q.rotation = identity();
        q.radius = p.m(kRadius);
        q.half_height = p.m(0.9f);
        ages_phys_char_query_result r = {};
        CHECK_OK(provider.query(provider.user, &q, 1, &r));

        CHECK(r.hit_count == 1);
        const ages_phys_char_hit& hit = r.hits[0];
        CHECK(hit.flags & AGES_PHYS_CHAR_HIT_BLOCKING);
        CHECK(!(hit.flags & AGES_PHYS_CHAR_HIT_START_PENETRATING));
        CHECK_NEAR(dot(hit.normal, space.forward), -0.9, 0.01);
        CHECK_NEAR(dot(hit.normal, space.up), 0.4359, 0.01);
        CHECK_NEAR(dot(hit.impact_normal, space.up), 1, 1e-4);
        CHECK_NEAR(p.up_of(hit.impact_point), 0.35, 1e-3);
    }
    printf("AGES-PASS ages_phys_char_query_edge\n");
    return 0;
}
