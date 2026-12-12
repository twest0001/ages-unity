// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include <math.h>

#include "plugin_test.hpp"

int main()
{
    Plugin p;
    const ages_post_view v = p.view();
    ages_post_frame_output out;

    ages_post_settings s = p.settings();
    s.exposure.bias_ev = NAN;
    CHECK(p.build(v, s, &out) == AGES_ERR_INVALID_ARG);

    s = p.settings();
    s.flares.ghost_tints[31] = INFINITY;
    CHECK(p.build(v, s, &out) == AGES_ERR_INVALID_ARG);

    s = p.settings();
    s.bloom.kernel_id = 0x7FC00000u; // an id that reads as NaN is still an id
    CHECK(p.build(v, s, &out) == AGES_OK);

    s = p.settings();
    s.version += 1u;
    CHECK(p.build(v, s, &out) == AGES_ERR_VERSION);

    ages_post_view_info info = {};
    info.size = sizeof(info);
    info.version = AGES_POST_VIEW_INFO_VERSION;
    CHECK(p.api->view_info(p.ctx, v, &info) == AGES_OK);
    CHECK(info.frames == 1u); // rejected calls change nothing
    return 0;
}
