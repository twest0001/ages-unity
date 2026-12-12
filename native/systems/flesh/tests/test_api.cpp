// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The function table: stepping, bone-driven vertices, colliders, commands and
// refused input.
#include "flesh_fixture.hpp"

int main()
{
    test::section("gravity sags the free part and the kinematic base stays", [] {
        test::Host host;
        {
            test::World w(host);
            CHECK(w.load_asset() && w.create());
            for (int i = 0; i < 120; ++i) CHECK(w.step() == AGES_OK);
            const std::vector<ages_vec3> p = w.positions();
            CHECK(fabsf(test::lowest(p)) < 1e-3f);
            CHECK(test::highest(p) < 0.4f && test::highest(p) > 0.2f);
            CHECK(w.result.result == AGES_OK);
        }
        CHECK(test::g_live == 0);
    });
    test::section("moving the bone moves the body", [] {
        test::Host host;
        test::World w(host);
        CHECK(w.load_asset() && w.create());
        CHECK(w.step() == AGES_OK);
        for (int i = 0; i < 60; ++i) {
            w.bone.pos.x += 0.01f;
            CHECK(w.step() == AGES_OK);
        }
        float x = 0;
        const std::vector<ages_vec3> p = w.positions();
        for (const ages_vec3& v : p) x += v.x;
        CHECK(x / float(p.size()) > 0.5f);
    });
    test::section("a plane collider holds the body above it", [] {
        test::Host host;
        test::World w(host);
        CHECK(w.load_asset() && w.create());
        ages_flesh_collider plane = {};
        plane.type = AGES_FLESH_COLLIDER_PLANE;
        plane.p0 = {0, 0.3f, 0};
        plane.p1 = {0, 1, 0};
        plane.rotation.w = 1;
        for (int i = 0; i < 60; ++i) CHECK(w.step(&plane, 1) == AGES_OK);
        CHECK(test::highest(w.positions()) >= 0.299f);
    });
    test::section("a centimetre host simulates the same body", [] {
        auto run = [](float units_per_metre) {
            test::Host host;
            host.space.meters_per_unit = 1.0f / units_per_metre;
            test::World w(host);
            test::Box box;
            const float u = units_per_metre;
            CHECK(box.build(host.core(), 0.2f * u, 0.4f * u, 0.2f * u, 0.1f * u));
            const ages_writer out = test::writer(w.blob);
            CHECK(w.api->asset_cook(w.ctx, &box.desc, &out) == AGES_OK);
            CHECK(w.register_asset() && w.create());
            w.gravity = -9.81f * u;
            for (int i = 0; i < 60; ++i) CHECK(w.step() == AGES_OK);
            std::vector<ages_vec3> p = w.positions();
            for (ages_vec3& v : p) v = {v.x / u, v.y / u, v.z / u};
            return p;
        };
        const std::vector<ages_vec3> metres = run(1.0f), centimetres = run(100.0f);
        CHECK(metres.size() == centimetres.size());
        for (size_t i = 0; i < metres.size() && i < centimetres.size(); ++i) {
            CHECK(fabsf(metres[i].x - centimetres[i].x) < 2e-3f);
            CHECK(fabsf(metres[i].y - centimetres[i].y) < 2e-3f);
            CHECK(fabsf(metres[i].z - centimetres[i].z) < 2e-3f);
        }
    });
    test::section("stale handles and bad frames are refused", [] {
        test::Host host;
        test::World w(host);
        CHECK(w.load_asset() && w.create());
        CHECK(w.api->asset_unregister(w.ctx, test::kAsset) == AGES_ERR_STATE);
        w.bone.pos.x = NAN;
        w.step();
        CHECK(w.result.result < 0);
        CHECK(w.api->instance_destroy(w.ctx, w.instance) == AGES_OK);
        CHECK(w.api->instance_destroy(w.ctx, w.instance) == AGES_ERR_INVALID_HANDLE);
        CHECK(w.api->asset_unregister(w.ctx, test::kAsset) == AGES_OK);
        CHECK(w.api->step(w.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    });
    return test::done();
}
