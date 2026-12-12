// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cloud shaders choose local lights and empty space skipping from the
// constants: the quality flags and the local light shadow sample count must
// arrive there, and both features are off by default.
#include "sky_test.hpp"

int main()
{
    test::section("cloud local light and empty space skipping settings reach the constants", [] {
        test::Fixture fx;
        test::Frame frame;
        const ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        const uint32_t optional = AGES_SKY_CLOUD_LOCAL_LIGHTS | AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING;

        ages_sky_quality q = fx.quality();
        CHECK((q.cloud_flags & optional) == 0u);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK((frame.constants.clouds.features.x & optional) == 0u);

        q.cloud_flags |= optional;
        q.cloud_local_lights_shadow_sample_count = 9.0f;
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK((frame.constants.clouds.features.x & optional) == optional);
        CHECK(frame.constants.clouds.features.z == 9u);

        // The shader loops over this count: it stays bounded.
        q.cloud_local_lights_shadow_sample_count = 1.0e6f;
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.constants.clouds.features.z == 128u);
    });
    return test::done();
}
