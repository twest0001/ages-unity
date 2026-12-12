// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Grass and foliage give instances, give the same ones twice, and survive a
// save and load.
#include "terrain_test.hpp"

namespace {

std::vector<ages_transform> grass(test::Fixture& f, ages_terrain_view view)
{
    ages_terrain_grass_view p = {};
    p.size = sizeof(p);
    p.version = AGES_TERRAIN_GRASS_VIEW_VERSION;
    p.position = f.point(15, 15, 5);
    p.density_scale = 1.0f;
    p.cull_distance_scale = 1.0f;
    std::vector<ages_terrain_grass_cell> build(4096), drop(4096);
    const ages_view bv = test::view_of(build.data(), build.size(), sizeof(build[0]));
    const ages_view dv = test::view_of(drop.data(), drop.size(), sizeof(drop[0]));
    uint32_t builds = 0, drops = 0;
    CHECK(f.api->grass_update(f.ctx, f.terrain, view, &p, &bv, &builds, &dv, &drops) == AGES_OK);
    CHECK(builds > 0 && drops == 0);
    ages_terrain_grass_info info = {};
    CHECK(f.api->grass_info(f.ctx, f.terrain, 0, &info) == AGES_OK);
    std::vector<ages_transform> out(size_t(builds) * info.max_per_cell), all;
    std::vector<uint32_t> counts(builds);
    CHECK(f.api->grass_build_range(f.ctx, f.terrain, build.data(), 0, builds, info.max_per_cell, out.data(), counts.data())
          == AGES_OK);
    for (uint32_t i = 0; i < builds; ++i)
        all.insert(all.end(), out.begin() + size_t(i) * info.max_per_cell,
                   out.begin() + size_t(i) * info.max_per_cell + counts[i]);
    return all;
}

ages_terrain_view make_view(test::Fixture& f)
{
    ages_terrain_view_desc vd = {};
    vd.size = sizeof(vd);
    vd.version = AGES_TERRAIN_VIEW_DESC_VERSION;
    ages_terrain_view view;
    CHECK(f.api->view_create(f.ctx, f.terrain, &vd, &view) == AGES_OK);
    return view;
}

} // namespace

int main()
{
    test::Fixture a;

    ages_terrain_grass_variety variety = {};
    CHECK(a.api->default_grass_variety(a.ctx, &variety) == AGES_OK);
    variety.layer = 0; // painted everywhere
    CHECK(a.api->grass_set_varieties(a.ctx, a.terrain, &variety, 1) == AGES_OK);
    const std::vector<ages_transform> first = grass(a, make_view(a));
    const std::vector<ages_transform> second = grass(a, make_view(a));
    CHECK(!first.empty() && first.size() == second.size());
    CHECK(memcmp(first.data(), second.data(), first.size() * sizeof(first[0])) == 0);

    ages_terrain_foliage_type_desc type = {};
    CHECK(a.api->default_foliage_type(a.ctx, &type) == AGES_OK);
    ages_terrain_foliage_sim_desc sim = {};
    sim.size = sizeof(sim);
    sim.version = AGES_TERRAIN_FOLIAGE_SIM_VERSION;
    CHECK(a.api->default_foliage_sim(a.ctx, &sim) == AGES_OK);
    sim.tile_size = 20.0f;
    sim.unique_tiles = 4;
    uint32_t count = 0;
    ages_view none = test::view_of(nullptr, 0, 0);
    CHECK(a.api->foliage_simulate(a.ctx, &type, 1, &sim, &none, &count) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(count > 0);
    std::vector<ages_terrain_foliage_seed> seeds(count), again(count);
    ages_view sv = test::view_of(seeds.data(), seeds.size(), sizeof(seeds[0]));
    CHECK(a.api->foliage_simulate(a.ctx, &type, 1, &sim, &sv, &count) == AGES_OK);
    sv.data = again.data();
    CHECK(a.api->foliage_simulate(a.ctx, &type, 1, &sim, &sv, &count) == AGES_OK);
    CHECK(memcmp(seeds.data(), again.data(), seeds.size() * sizeof(seeds[0])) == 0);

    ages_terrain_foliage_region region = {};
    region.size = sizeof(region);
    region.version = AGES_TERRAIN_FOLIAGE_REGION_VERSION;
    region.max_right = region.max_forward = 30.0f;
    const ages_cview in = test::cview_of(seeds.data(), seeds.size(), sizeof(seeds[0]));
    std::vector<ages_terrain_foliage_instance> placed(65536);
    ages_view pv = test::view_of(placed.data(), placed.size(), sizeof(placed[0]));
    uint32_t placed_count = 0;
    CHECK(a.api->foliage_place(a.ctx, a.terrain, &type, 1, &in, &sim, &region, &pv, &placed_count) == AGES_OK);
    CHECK(placed_count > 0);

    ages_terrain_foliage_set set;
    CHECK(a.api->foliage_set_create(a.ctx, a.terrain, &type, 1, 8.0f, &set) == AGES_OK);
    const ages_cview add = test::cview_of(placed.data(), placed_count, sizeof(placed[0]));
    CHECK(a.api->foliage_add(a.ctx, set, &add, nullptr) == AGES_OK);
    ages_terrain_foliage_info info = {};
    CHECK(a.api->foliage_set_info(a.ctx, set, &info) == AGES_OK);
    CHECK(info.instance_count == placed_count && info.cell_count > 0);

    ages_terrain_view_params params = a.params(15, 15, 5);
    std::vector<uint32_t> indices(size_t(info.cell_count) * info.max_per_cell), counts(info.cell_count);
    CHECK(a.api->foliage_cull_range(a.ctx, set, &params, 0, info.cell_count, info.max_per_cell, indices.data(),
                                    counts.data()) == AGES_OK);
    uint32_t visible = 0;
    for (uint32_t n : counts) visible += n;
    CHECK(visible == placed_count); // no planes, no cull distance

    const std::vector<uint8_t> blob = a.save();
    test::Fixture loaded(true, false);
    CHECK(loaded.desc->state_load(loaded.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(loaded.save() == blob);
    ages_terrain_foliage_info restored = {};
    CHECK(loaded.api->foliage_set_info(loaded.ctx, set, &restored) == AGES_OK);
    CHECK(restored.instance_count == info.instance_count);
    uint32_t removed = 0;
    const ages_vec3 centre = loaded.point(15, 15, 0);
    CHECK(loaded.api->foliage_remove_radius(loaded.ctx, set, &centre, 100.0f, 1, &removed) == AGES_OK);
    CHECK(removed == placed_count);
    return 0;
}
