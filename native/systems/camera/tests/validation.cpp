// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad input is refused at cook time and at the table's entry points.
#include "camera_test.hpp"

int main()
{
    test::section("the cooker refuses broken sets", [] {
        test::Fixture fx;
        const auto cook = [&](const test::Set& set) {
            std::vector<unsigned char> out;
            const ages_writer w = test::writer(out);
            const ages_camera_set_desc d = set.desc();
            return fx.api->set_cook(fx.ctx, &d, &w);
        };
        test::Set a(fx.host, false);
        a.rules[0].rig = ages_name_id("missing");
        CHECK(cook(a) == AGES_ERR_INVALID_ARG);
        test::Set b(fx.host, false);
        b.rigs[1].node_count = 99;
        CHECK(cook(b) == AGES_ERR_INVALID_ARG);
        test::Set c(fx.host, false);
        c.nodes[0].type = AGES_CAMERA_NODE_TYPE_COUNT;
        CHECK(cook(c) == AGES_ERR_INVALID_ARG);
        test::Set d(fx.host, false);
        d.nodes[0].p[0] = NAN;
        CHECK(cook(d) == AGES_ERR_INVALID_ARG);
    });
    test::section("stale handles and bad arguments", [] {
        test::Fixture fx;
        const ages_camera_view stale = {fx.view.id + (1ull << 32)};
        CHECK(fx.api->view_destroy(fx.ctx, stale) == AGES_ERR_INVALID_HANDLE);
        const ages_camera_frame_view fv = {fx.view, 0.0f, 0};
        CHECK(fx.api->frame_begin(fx.ctx, 0.016f, &fv, 1) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->frame_begin(fx.ctx, -1.0f, nullptr, 0) == AGES_ERR_INVALID_ARG);
        int64_t value = 0;
        CHECK(fx.desc->query(fx.ctx, "max_views", &value) == AGES_OK && value == AGES_CAMERA_MAX_VIEWS);
    });
    return test::done();
}
