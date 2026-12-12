// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A muscle along an upright bar: contracting it shortens the bar, releasing it
// lets the bar stand up again.
#include "flesh_fixture.hpp"

int main()
{
    test::section("contraction shortens a bar and release restores it", [] {
        test::Host host;
        {
            test::World w(host);
            w.gravity = 0.0f; // isolate the muscle: a soft bar would otherwise droop
            test::Box box;
            CHECK(box.build(host.core(), 0.1f, 0.4f, 0.1f, 0.05f));
            std::vector<uint32_t> origin, insertion;
            for (uint32_t i = 0; i < box.positions.size(); ++i) {
                if (box.positions[i].y < 0.01f) origin.push_back(i);
                if (box.positions[i].y > 0.39f) insertion.push_back(i);
            }
            const std::vector<uint32_t> tet_muscles(box.tets.size() / 4, 0u);
            ages_flesh_muscle_desc muscle = {};
            CHECK(w.api->muscle_default(w.ctx, &muscle) == AGES_OK);
            muscle.origin_vertices = test::view(origin);
            muscle.insertion_vertices = test::view(insertion);
            box.desc.muscles = &muscle;
            box.desc.muscle_count = 1;
            box.desc.tet_muscles = test::view(tet_muscles);
            const ages_writer out = test::writer(w.blob);
            CHECK(w.api->asset_cook(w.ctx, &box.desc, &out) == AGES_OK);
            CHECK(w.register_asset() && w.create());

            const float relaxed = 0.0f, full = 1.0f;
            for (int i = 0; i < 60; ++i) CHECK(w.step(nullptr, 0, &relaxed) == AGES_OK);
            const float standing = test::highest(w.positions());
            for (int i = 0; i < 120; ++i) CHECK(w.step(nullptr, 0, &full) == AGES_OK);
            const float contracted = test::highest(w.positions());
            CHECK(contracted < standing - 0.08f);
            float activation = 0.0f;
            uint32_t count = 0;
            CHECK(w.api->instance_read_activations(w.ctx, w.instance, &activation, 1, &count) == AGES_OK);
            CHECK(count == 1u && activation == 1.0f);
            for (int i = 0; i < 180; ++i) CHECK(w.step(nullptr, 0, &relaxed) == AGES_OK);
            CHECK(test::highest(w.positions()) > standing - 0.03f);
        }
        CHECK(test::g_live == 0);
    });
    return test::done();
}
