// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// However step_range and info_bake_range are split, the bytes are the same.
#include "water_test.hpp"

namespace {

void split()
{
    test::Fixture fx;
    fx.add_lake(40, fx.generated_waves());
    std::vector<ages_water_floater_state> states;
    for (int i = 0; i < 23; ++i) {
        const ages_water_floater f = fx.add_pontoons({{-0.5, 0, 0}, {0.5, 0, 0}}, 0.5);
        states.push_back(fx.state(f, {i * 1.7 - 20, i * 0.9 - 10, (i % 5) * 0.2 - 0.4}));
    }
    const uint32_t n = uint32_t(states.size());
    std::vector<ages_water_floater_result> whole(n);
    const uint32_t pieces[3] = {n, 8, 1};
    for (int p = 0; p < 3; ++p) {
        std::vector<ages_water_floater_result> r(n);
        // Never step_end: the committed in-water masks stay the same each time.
        CHECK(fx.api->step_begin(fx.ctx, fx.world, 2.0, 1.0f / 60.0f, states.data(), n) == AGES_OK);
        for (uint32_t first = 0; first < n; first += pieces[p])
            CHECK(fx.api->step_range(fx.ctx, fx.world, first, n - first < pieces[p] ? n - first : pieces[p], r.data()) ==
                  AGES_OK);
        if (p == 0) whole = r;
        CHECK(memcmp(r.data(), whole.data(), n * sizeof(r[0])) == 0);
        ages_water_floater_state none = {};
        // Other MAIN calls wait for step_end.
        CHECK(fx.api->step_begin(fx.ctx, fx.world, 2.0, 1.0f / 60.0f, &none, 0) == AGES_ERR_STATE);
        CHECK(fx.api->step_end(fx.ctx, fx.world) == AGES_OK);
        // Reset what step_end committed.
        std::vector<ages_water_floater_state> dry = states;
        for (ages_water_floater_state& s : dry) s.position = s.center_of_mass = fx.host.pos({0, 0, 100});
        std::vector<ages_water_floater_result> ignored;
        fx.step(dry, ignored);
    }

    ages_water_info_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_INFO_DESC_VERSION;
    d.corner = fx.host.pos({-50, -50, 0});
    d.texel_size = fx.host.len(4);
    d.width = d.height = 25;
    std::vector<ages_water_info_texel> a(625), b(625);
    CHECK(fx.api->info_bake_range(fx.ctx, fx.world, &d, 0, 625, a.data()) == AGES_OK);
    for (uint32_t first = 0; first < 625; first += 37)
        CHECK(fx.api->info_bake_range(fx.ctx, fx.world, &d, first, 625 - first < 37 ? 625 - first : 37, b.data()) == AGES_OK);
    CHECK(memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
    CHECK(a[0].body_index == -1 && a[312].body_index == 0); // a corner and the middle
}

} // namespace

int main()
{
    test::section("range splits", split);
    CHECK(test::g_live == 0);
    return test::done();
}
