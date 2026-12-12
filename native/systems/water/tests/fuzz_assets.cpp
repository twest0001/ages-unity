// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Terrain grids and hulls are untrusted: any content is accepted or refused,
// never crashed on.
#include "water_test.hpp"

namespace {

float odd_float(test::Random& rng)
{
    switch (rng.below(8)) {
    case 0: return NAN;
    case 1: return INFINITY;
    case 2: return 1e30f;
    default: return rng.range(-10, 10);
    }
}

void terrains()
{
    test::Fixture fx;
    test::Random rng(1);
    fx.add_lake(20);
    std::vector<float> heights;
    for (int i = 0; i < 2000; ++i) {
        const uint32_t columns = rng.below(6), rows = rng.below(6);
        heights.assign(columns * rows + 1, 0.0f);
        for (float& h : heights) h = odd_float(rng);
        ages_water_terrain_desc t = {};
        t.size = sizeof(t);
        t.version = AGES_WATER_TERRAIN_DESC_VERSION;
        t.columns = rng.below(20) ? columns : 0xFFFFFFFFu;
        t.rows = rows;
        t.origin = {odd_float(rng), 0, odd_float(rng)};
        t.spacing = odd_float(rng);
        t.heights = rng.below(10) ? heights.data() : nullptr;
        const ages_result r = fx.api->terrain_register(fx.ctx, 1 + rng.below(4), &t);
        CHECK(r == AGES_OK || r == AGES_ERR_INVALID_ARG);
    }
}

void hulls()
{
    test::Fixture fx;
    test::Random rng(2);
    for (int i = 0; i < 5000; ++i) {
        std::vector<ages_vec3> vertices(rng.below(12) + 1);
        for (ages_vec3& v : vertices) v = {odd_float(rng), odd_float(rng), odd_float(rng)};
        std::vector<uint32_t> counts(rng.below(8) + 1), indices;
        for (uint32_t& c : counts) {
            c = rng.below(13);
            for (uint32_t k = 0; k < c; ++k) indices.push_back(rng.below(uint32_t(vertices.size()) + 2));
        }
        indices.push_back(0);
        ages_water_hull_desc h = {};
        h.size = sizeof(h);
        h.version = AGES_WATER_HULL_DESC_VERSION;
        h.vertex_count = uint32_t(vertices.size());
        h.face_count = uint32_t(counts.size());
        h.vertices = vertices.data();
        h.face_vertex_counts = counts.data();
        h.face_indices = indices.data();
        const ages_result r = fx.api->hull_register(fx.ctx, 1 + rng.below(4), &h);
        CHECK(r == AGES_OK || r == AGES_ERR_INVALID_ARG);
    }
}

} // namespace

int main()
{
    test::section("terrain grids", terrains);
    test::section("hulls", hulls);
    CHECK(test::g_live == 0);
    return test::done();
}
