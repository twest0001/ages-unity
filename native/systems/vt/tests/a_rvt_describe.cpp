// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Descriptions, page views and dirty boxes of a runtime virtual texture.
#include "a_common.hpp"

#define NEAR(a, b) CHECK(fabs(double(a) - double(b)) < 1e-4)

int main()
{
    ages_vt_rvt_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_VT_RVT_SETTINGS_VERSION;
    s.material_type = AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS;
    s.size_in_pages = 256;
    s.tile_size = 256;
    s.tile_border = 4;
    s.compress = 1;
    s.pool_width_in_pages = 32;

    ages_vt_volume v = {};
    v.origin[0] = 10; v.origin[1] = 20; v.origin[2] = 30;
    v.axis_u = { 1, 0, 0 };
    v.axis_v = { 0, 0, 1 };
    v.axis_up = { 0, 1, 0 };
    v.size_u = 1000; v.size_v = 250; v.size_up = 100;

    ages_vt_pool_desc pool;
    ages_vt_texture_desc tex;
    CHECK(ages_vt_epic_describe_rvt(&s, &v, &pool, &tex) == AGES_OK);
    CHECK(tex.width_in_pages == 256 && tex.height_in_pages == 64);
    CHECK(pool.tile_size == 256 && pool.tile_border == 4 && pool.width_in_pages == 32);
    CHECK(pool.layer_count == 2);
    CHECK(pool.layer_format[0] == AGES_VT_FORMAT_BC1 && pool.layer_format[1] == AGES_VT_FORMAT_BC3);
    CHECK(pool.layer_flags[0] == 0 && pool.layer_flags[1] == 0);
    CHECK(tex.priority == AGES_VT_PRIORITY_HIGH && (tex.flags & AGES_VT_TEXTURE_CLEAR));
    CHECK(ages_vt_epic_max_level(256, 64, 0) == 6);   // capped by the short side
    CHECK(ages_vt_epic_max_level(256, 256, 0) == 8);
    CHECK(ages_vt_epic_max_level(256, 64, 5) == 3);
    CHECK(ages_vt_epic_max_level(1, 1, 0) == 0);

    s.material_type = 4;   // reserved
    ages_vt_pool_desc pool2;
    ages_vt_texture_desc tex2;
    CHECK(ages_vt_epic_describe_rvt(&s, &v, &pool2, &tex2) == AGES_ERR_UNSUPPORTED);

    ages_vt_page page = {};
    ages_vt_epic_page_view(&tex, &pool, 0, 0, &page);
    NEAR(page.uv_min[0], -(1.0 / 256) * (4.0 / 256));
    NEAR(page.uv_size[0], (1.0 / 256) * (1 + 8.0 / 256));
    NEAR(page.half_u, 0.5 * page.uv_size[0] * 1000);
    NEAR(page.half_v, 0.5 * page.uv_size[1] * 250);
    NEAR(page.depth, 100);
    NEAR(page.center[0], 10 + 0.5 / 256 * 1000);
    NEAR(page.center[1], 120);
    NEAR(page.center[2], 30 + 0.5 / 64 * 250);

    // Page (2, 1) of level 1: the address is in level-0 units.
    ages_vt_epic_page_view(&tex, &pool, ages_vt_epic_morton(4, 2), 1, &page);
    NEAR(page.uv_min[0] + 0.5 * page.uv_size[0], 2.5 / 128);
    NEAR(page.uv_min[1] + 0.5 * page.uv_size[1], 1.5 / 32);

    const double lo[3] = { 110, 0, 80 }, hi[3] = { 111, 0, 81 };
    uint32_t texels[4];
    CHECK(ages_vt_epic_box_to_texels(&tex, 256, lo, hi, texels) == 1);
    CHECK(texels[0] == 6553 && texels[1] == 3276 && texels[2] == 6620 && texels[3] == 3343);
    const double far_lo[3] = { 5000, 0, 80 }, far_hi[3] = { 5001, 0, 81 };
    CHECK(ages_vt_epic_box_to_texels(&tex, 256, far_lo, far_hi, texels) == 0);

    const double origin[3] = { 0, 0, 0 };
    ages_vt_gpu_texture g;
    ages_vt_epic_constants(&tex, &pool, 3, 8, 0.5f, 8, 1, origin, &g);
    CHECK(g.table[0] == 256 && g.table[1] == 64 && g.table[2] == 8 && g.table[3] == (3u << 28));
    NEAR(g.atlas[0], 1.0 / 32);
    NEAR(g.atlas[3], 3);
    NEAR(g.height_unpack[1], 20);
    NEAR(g.bias[0], 0.5);
    NEAR(g.bias[1], 8);
    NEAR(g.bias[3], 1);
    return a_test::done("a_rvt_describe");
}
