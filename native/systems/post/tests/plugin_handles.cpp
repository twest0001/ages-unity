// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "plugin_test.hpp"

int main()
{
    Plugin p;
    int64_t value = 0;
    CHECK(p.desc->query(p.ctx, "max_views", &value) == AGES_OK && value == static_cast<int64_t>(AGES_POST_MAX_VIEWS));
    CHECK(p.desc->query(p.ctx, "gpu_layout", &value) == AGES_OK && value == static_cast<int64_t>(sizeof(ages_post_gpu_constants)));

    ages_post_view views[AGES_POST_MAX_VIEWS];
    for (uint32_t i = 0; i < AGES_POST_MAX_VIEWS; ++i) views[i] = p.view();
    ages_post_view_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_POST_VIEW_DESC_VERSION;
    ages_post_view extra = {};
    CHECK(p.api->view_create(p.ctx, &d, &extra) == AGES_ERR_STATE);

    CHECK(p.api->view_destroy(p.ctx, views[0]) == AGES_OK);
    CHECK(p.api->view_destroy(p.ctx, views[0]) == AGES_ERR_INVALID_HANDLE);
    ages_post_frame_output out;
    CHECK(p.build(views[0], p.settings(), &out) == AGES_ERR_INVALID_HANDLE);
    CHECK(p.build(views[1], p.settings(), &out) == AGES_OK);
    CHECK((out.passes & AGES_POST_PASS_APPLY_EXPOSURE) != 0u);
    return 0;
}
