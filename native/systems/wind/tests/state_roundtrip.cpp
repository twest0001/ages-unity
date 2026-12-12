// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Saved mid-gust with a force, an event and instances on their own tracks, a
// fresh context continues bit for bit.
#include "wind_test.hpp"

int main()
{
    test::section("save, load and continue", [] {
        test::Fixture a;
        for (int i = 0; i < 6; ++i) a.add({0, 3.0 * i, 0});
        a.set_wind(9);
        ages_wind_force_desc d = a.force(AGES_WIND_FORCE_RADIAL);
        d.origin = a.host.point({1, 0, 2});
        ages_wind_force force = {};
        REQUIRE_OK(a.api->force_create(a.ctx, a.world, &d, &force));
        ages_wind_capsule_desc c = {};
        c.size = sizeof(c);
        c.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(a.api->default_capsule(a.ctx, &c));
        c.a = a.host.point({0, 6, 0});
        c.b = a.host.point({0, 6, 3});
        ages_wind_capsule capsule = {};
        REQUIRE_OK(a.api->capsule_create(a.ctx, a.world, &c, &capsule));
        a.run(40);
        ages_wind_event_desc e = {};
        e.size = sizeof(e);
        e.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(a.api->default_event(a.ctx, AGES_WIND_EVENT_FRIEDLANDER, &e));
        REQUIRE_OK(a.api->force_emit_event(a.ctx, a.world, force, &e));
        CHECK(a.run(5).promoted_count > 0);

        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, test::vector_write};
        REQUIRE_OK(a.desc->state_save(a.ctx, &writer));

        test::Fixture b(test::kYUpLeft, 8, false);
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
        b.world = a.world;  // ids survive
        b.species = a.species;
        std::vector<uint8_t> again;
        const ages_writer second = {&again, test::vector_write};
        REQUIRE_OK(b.desc->state_save(b.ctx, &second));
        CHECK(again == blob);
        for (int frame = 0; frame < 240; ++frame) {
            const ages_wind_update_info x = a.step(), y = b.step();
            CHECK(x.track_count == y.track_count && x.bone_count == y.bone_count);
            CHECK(a.bones.size() == b.bones.size() &&
                  memcmp(a.bones.data(), b.bones.data(), a.bones.size() * sizeof(ages_wind_bone_xform)) == 0);
        }
    });
    test::section("a load without the asset fails and leaves the context empty", [] {
        test::Fixture a;
        a.add({0, 0, 0});
        a.run(3);
        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, test::vector_write};
        REQUIRE_OK(a.desc->state_save(a.ctx, &writer));
        test::Fixture b(test::kYUpLeft, 8, false);
        REQUIRE_OK(b.api->asset_unregister(b.ctx, test::kTreeAsset));
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_ERR_NOT_FOUND);
        REQUIRE_OK(b.api->asset_register(b.ctx, test::kTreeAsset, b.tree.blob.data(), b.tree.blob.size()));
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
    });
    return test::done();
}
