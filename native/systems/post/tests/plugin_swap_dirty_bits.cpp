// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DESIGN §6: after a state load the first frame rebuilds the bokeh LUT and the
// bloom kernel once, and nothing else is reallocated or reset.
#include "plugin_test.hpp"

int main()
{
    const uint32_t rebuild = AGES_POST_DIRTY_BOKEH_LUT | AGES_POST_DIRTY_BLOOM_KERNEL;
    std::vector<uint8_t> blob;
    ages_post_view v = {};
    ages_post_settings s = {};
    {
        Plugin p;
        v = p.view();
        s = p.settings();
        s.features |= AGES_POST_FEATURE_DEPTH_OF_FIELD | AGES_POST_FEATURE_CONVOLUTION_BLOOM;
        s.depth_of_field.focal_distance_m = 2.0f;
        ages_post_frame_output out;
        CHECK(p.build(v, s, &out) == AGES_OK);
        CHECK((out.passes & AGES_POST_PASS_DEPTH_OF_FIELD) != 0u);
        CHECK((out.passes & AGES_POST_PASS_BLOOM) != 0u);
        CHECK((out.dirty & rebuild) == rebuild);
        CHECK(p.build(v, s, &out) == AGES_OK);
        CHECK(out.dirty == 0u);
        blob = p.save();
    }
    Plugin p;
    CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_OK);
    ages_post_frame_output out;
    CHECK(p.build(v, s, &out) == AGES_OK);
    CHECK(out.dirty == rebuild);
    CHECK(p.build(v, s, &out) == AGES_OK);
    CHECK(out.dirty == 0u);
    return 0;
}
