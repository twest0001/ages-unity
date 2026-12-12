// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save mid-blend, load into a fresh context: the same bytes and the same poses.
#include "camera_test.hpp"

int main()
{
    test::section("state survives a save and load", [] {
        test::Fixture a;
        a.move(a.host.point(0, 0, 0));
        a.frame(0.0f);
        a.move(a.host.point(1, 0, 0), "far");
        a.frame(0.3f);
        const std::vector<unsigned char> saved = a.save();

        test::Fixture b(true, false, false);
        b.nested = true;
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
        b.view = a.view;
        b.context = a.context;
        CHECK(b.save() == saved);
        for (int i = 0; i < 20; ++i) {
            const ages_camera_pose pa = a.frame(0.05f), pb = b.frame(0.05f);
            CHECK(memcmp(&pa, &pb, sizeof(pa)) == 0);
        }
    });
    return test::done();
}
