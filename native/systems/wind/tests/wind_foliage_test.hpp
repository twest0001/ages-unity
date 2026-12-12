// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the foliage tests.
#pragma once

#include "wind_test.hpp"

namespace test {

inline ages_wind_foliage_type foliage_type(Fixture& fx)
{
    ages_wind_foliage_type t = {};
    t.size = sizeof(t);
    t.version = AGES_WIND_STRUCT_VERSION;
    REQUIRE_OK(fx.api->default_foliage_type(fx.ctx, &t));
    return t;
}

inline ages_wind_tile_desc tile(Fixture& fx, double metres = 40.0)
{
    ages_wind_tile_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WIND_STRUCT_VERSION;
    d.origin = fx.host.point({0, 0, 0});
    d.tile_size = float(metres / double(fx.host.space.meters_per_unit));
    d.cell_size = d.tile_size / 16.0f;
    d.seed = 7;
    d.max_steps = -1;
    return d;
}

inline std::vector<ages_wind_foliage_instance> grow(Fixture& fx, const std::vector<ages_wind_foliage_type>& types,
                                                    const ages_wind_tile_desc& d,
                                                    const std::vector<ages_wind_foliage_instance>& blockers = {})
{
    std::vector<ages_wind_foliage_instance> out(100000);
    uint32_t count = 0;
    REQUIRE_OK(fx.api->foliage_simulate(fx.ctx, types.data(), uint32_t(types.size()), &d, blockers.data(),
                                        uint32_t(blockers.size()), out.data(), uint32_t(out.size()), &count));
    out.resize(count);
    return out;
}

}  // namespace test
