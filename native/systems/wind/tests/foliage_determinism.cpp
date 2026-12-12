// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "wind_foliage_test.hpp"

int main()
{
    test::section("same input, same bytes", [] {
        test::Fixture fx;
        const std::vector<ages_wind_foliage_type> types = {test::foliage_type(fx)};
        const ages_wind_tile_desc d = test::tile(fx);
        const auto a = test::grow(fx, types, d), b = test::grow(fx, types, d);
        CHECK(a.size() > 10);
        CHECK(a.size() == b.size() && memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
        ages_wind_tile_desc other = d;
        other.seed = 8;
        const auto c = test::grow(fx, types, other);
        CHECK(c.size() != a.size() || memcmp(a.data(), c.data(), a.size() * sizeof(a[0])) != 0);
    });
    test::section("a Z-up centimetre space grows the same layout", [] {
        test::Fixture m(test::kYUpLeft), cm(test::kZUpCm);
        const auto a = test::grow(m, {test::foliage_type(m)}, test::tile(m));
        const auto b = test::grow(cm, {test::foliage_type(cm)}, test::tile(cm));
        CHECK(a.size() == b.size());
        for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
            const test::Vec p = m.host.scene(a[i].position), q = cm.host.scene(b[i].position);
            CHECK_NEAR(p.x, q.x * 0.01, 1e-2);
            CHECK_NEAR(p.y, q.y * 0.01, 1e-2);
        }
    });
    test::section("too small an output reports the count", [] {
        test::Fixture fx;
        const ages_wind_foliage_type type = test::foliage_type(fx);
        const ages_wind_tile_desc d = test::tile(fx);
        uint32_t count = 0;
        CHECK(fx.api->foliage_simulate(fx.ctx, &type, 1, &d, nullptr, 0, nullptr, 0, &count) ==
              AGES_ERR_BUFFER_TOO_SMALL);
        CHECK(count > 10);
        ages_wind_tile_desc few = d;
        few.max_instances = 5;
        CHECK(fx.api->foliage_simulate(fx.ctx, &type, 1, &few, nullptr, 0, nullptr, 0, &count) == AGES_WIND_ERR_LIMIT);
    });
    return test::done();
}
