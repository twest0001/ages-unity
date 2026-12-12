// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The residency bias: up while a pool is over-subscribed, down afterwards,
// clamped, and off when locked pages are most of the pool.
#include "vt_test.hpp"

using namespace test;

static void quicker(Fixture& f)
{
    f.generous();
    ages_vt_quality q = {};
    q.size = sizeof(q);
    q.version = AGES_VT_QUALITY_VERSION;
    OK(f.api->get_quality(f.ctx, f.vt, &q));
    q.residency_adjustment_rate = 16.0f;
    OK(f.api->set_quality(f.ctx, f.vt, &q));
}

static std::vector<uint32_t> every_page(uint32_t id)
{
    std::vector<uint32_t> words;
    for (uint32_t y = 0; y < 16; ++y)
        for (uint32_t x = 0; x < 16; ++x) words.push_back(word(id, x, y, 0));
    return words;
}

static void bias_moves()
{
    Fixture f;
    quicker(f);
    const ages_vt_pool pool = f.pool(4);
    const ages_vt_texture t = f.texture(pool, 16, 16, volume(160, 160));
    const uint32_t id = f.info(t).table_id;
    Output out;
    OK(f.update(out, 1));
    CHECK(f.info(pool).mip_bias == 0.0f);

    uint64_t frame = 2;
    for (; frame < 30; ++frame) {
        f.submit(every_page(id), frame - 1);
        OK(f.update(out, frame));
        CHECK(f.info(pool).mip_bias <= 4.0f);
    }
    CHECK(f.info(pool).mip_bias == 4.0f);
    CHECK(out.constants[id].bias[0] == 4.0f);
    CHECK(out.o.failed_pages > 0);

    for (; frame < 80; ++frame) OK(f.update(out, frame));
    CHECK(f.info(pool).mip_bias == 0.0f);
}

static void locked_pool_has_no_bias()
{
    Fixture f;
    quicker(f);
    const ages_vt_pool pool = f.pool(4);   // 15 slots
    f.texture(pool, 8, 1, volume(80, 10));   // 8 root pages
    f.texture(pool, 4, 1, volume(40, 10));   // 4 root pages
    const ages_vt_texture t = f.texture(pool, 16, 16, volume(160, 160));
    const uint32_t id = f.info(t).table_id;
    Output out;
    for (uint64_t frame = 1; frame < 20; ++frame) {
        f.submit(every_page(id), frame - 1);
        OK(f.update(out, frame));
        CHECK(f.info(pool).mip_bias == 0.0f);
    }
    CHECK(f.info(pool).pages_locked == 13);
}

int main()
{
    bias_moves();
    locked_pool_has_no_bias();
    return done("residency");
}
