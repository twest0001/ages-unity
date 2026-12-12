// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad arguments, stale handles, limits and calls out of order.
#include "wind_test.hpp"

int main()
{
    test::section("descriptors and values", [] {
        test::Fixture fx;
        ages_wind_world other = {};
        CHECK(fx.api->world_create(fx.ctx, nullptr, &other) == AGES_ERR_INVALID_ARG);
        ages_wind_world_desc wd = {};
        CHECK(fx.api->world_create(fx.ctx, &wd, &other) == AGES_ERR_INVALID_ARG);
        wd.size = sizeof(wd);
        wd.version = 99;
        CHECK(fx.api->world_create(fx.ctx, &wd, &other) == AGES_ERR_VERSION);

        ages_wind_params p = fx.wind();
        p.speed_mps = NAN;
        CHECK(fx.api->set_wind(fx.ctx, fx.world, &p) == AGES_ERR_INVALID_ARG);
        p = fx.wind();
        p.direction = {0, 0, 0};
        CHECK(fx.api->set_wind(fx.ctx, fx.world, &p) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->set_wind(fx.ctx, fx.world, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->set_wind(nullptr, fx.world, &p) == AGES_ERR_INVALID_ARG);

        ages_transform t = fx.at({0, 0, 0});
        t.pos.x = INFINITY;
        ages_wind_instance instance = {};
        CHECK(fx.api->instances_create(fx.ctx, fx.world, fx.species, &t, 1, &instance) == AGES_ERR_INVALID_ARG);
        ages_wind_species_desc sd = test::Fixture::species_desc(4);
        sd.asset_id = 77;
        ages_wind_species s = {};
        CHECK(fx.api->species_create(fx.ctx, fx.world, &sd, &s) == AGES_ERR_NOT_FOUND);
        sd = test::Fixture::species_desc(4);
        sd.group_count = 1;  // the asset has two and no groups are given
        CHECK(fx.api->species_create(fx.ctx, fx.world, &sd, &s) == AGES_ERR_INVALID_ARG);
    });

    test::section("stale handles and limits", [] {
        test::Fixture fx;
        const ages_wind_instance instance = fx.add({0, 0, 0});
        CHECK(fx.api->instances_destroy(fx.ctx, fx.world, &instance, 1) == AGES_OK);
        CHECK(fx.api->instances_destroy(fx.ctx, fx.world, &instance, 1) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.offset(instance) == UINT32_MAX);

        ages_wind_source_desc sd = {};
        sd.size = sizeof(sd);
        sd.version = AGES_WIND_STRUCT_VERSION;
        CHECK(fx.api->default_source(fx.ctx, AGES_WIND_SOURCE_POINT, &sd) == AGES_OK);
        ages_wind_source first = {}, source = {};
        CHECK(fx.api->source_create(fx.ctx, fx.world, &sd, &first) == AGES_OK);
        for (uint32_t i = 1; i < AGES_WIND_MAX_SOURCES; ++i)
            CHECK(fx.api->source_create(fx.ctx, fx.world, &sd, &source) == AGES_OK);
        CHECK(fx.api->source_create(fx.ctx, fx.world, &sd, &source) == AGES_WIND_ERR_LIMIT);
        CHECK(fx.api->source_destroy(fx.ctx, fx.world, first) == AGES_OK);
        CHECK(fx.api->source_update(fx.ctx, fx.world, first, &sd) == AGES_ERR_INVALID_HANDLE);
        const ages_wind_world stale = {fx.world.id + (1ull << 32)};
        CHECK(fx.api->set_wind(fx.ctx, stale, nullptr) == AGES_ERR_INVALID_HANDLE);
    });

    test::section("assets", [] {
        test::Fixture fx;
        CHECK(fx.api->asset_register(fx.ctx, 5, "junk", 4) == AGES_ERR_CORRUPT_DATA);
        std::vector<uint8_t> blob = fx.tree.blob;
        blob.back() ^= 1;
        CHECK(fx.api->asset_register(fx.ctx, 5, blob.data(), blob.size()) == AGES_ERR_CORRUPT_DATA);
        CHECK(fx.api->asset_unregister(fx.ctx, test::kTreeAsset) == AGES_ERR_STATE);
        CHECK(fx.api->asset_register(fx.ctx, test::kTreeAsset, fx.tree.blob.data(), fx.tree.blob.size()) ==
              AGES_ERR_STATE);
        ages_wind_asset_info info = {};
        info.size = sizeof(info);
        info.version = AGES_WIND_STRUCT_VERSION;
        CHECK(fx.api->asset_info(fx.ctx, test::kTreeAsset, &info) == AGES_OK);
        CHECK(info.bone_count == fx.tree.count() && info.group_count == 2);
    });

    test::section("frame order and simulate arguments", [] {
        test::Fixture fx;
        fx.add({0, 0, 0});
        ages_wind_bone_xform one = {};
        const ages_view tiny = {&one, 1, uint32_t(sizeof(one)), 0};
        CHECK(fx.api->simulate(fx.ctx, fx.world, 0, 1, &tiny) == AGES_ERR_STATE);
        CHECK(fx.api->update_end(fx.ctx, fx.world) == AGES_ERR_STATE);
        ages_wind_update_info info = {};
        info.size = sizeof(info);
        info.version = AGES_WIND_STRUCT_VERSION;
        CHECK(fx.api->update_begin(fx.ctx, fx.world, NAN, &info) == AGES_OK);
        CHECK(info.cardinal_count == AGES_WIND_OCTANTS && info.track_count == AGES_WIND_OCTANTS);
        CHECK(fx.api->update_begin(fx.ctx, fx.world, 0.01f, &info) == AGES_ERR_STATE);
        CHECK(fx.api->species_destroy(fx.ctx, fx.world, fx.species) == AGES_ERR_STATE);
        CHECK(fx.api->simulate(fx.ctx, fx.world, 8, 1, &tiny) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->simulate(fx.ctx, fx.world, 0, 1, &tiny) == AGES_ERR_BUFFER_TOO_SMALL);
        uint32_t count = 0;
        CHECK(fx.api->tracks(fx.ctx, fx.world, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL);
        CHECK(count == AGES_WIND_OCTANTS);
        CHECK(fx.api->update_end(fx.ctx, fx.world) == AGES_OK);
        CHECK(fx.api->species_destroy(fx.ctx, fx.world, fx.species) == AGES_OK);
    });
    return test::done();
}
