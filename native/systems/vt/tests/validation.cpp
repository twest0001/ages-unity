// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad arguments are refused and change nothing.
#include "vt_test.hpp"

using namespace test;

static void run()
{
    Fixture f;
    f.generous();
    ages_vt_pool_desc pd = pool_desc(8);
    ages_vt_pool pool = {};

    pd.size = sizeof(pd) - 4;
    CHECK(f.api->pool_create(f.ctx, f.vt, &pd, &pool) == AGES_ERR_INVALID_ARG);
    pd = pool_desc(8);
    pd.version = 99;
    CHECK(f.api->pool_create(f.ctx, f.vt, &pd, &pool) == AGES_ERR_VERSION);
    pd = pool_desc(1);
    CHECK(f.api->pool_create(f.ctx, f.vt, &pd, &pool) == AGES_ERR_INVALID_ARG);
    pd = pool_desc(8);
    pd.tile_size = 100;
    CHECK(f.api->pool_create(f.ctx, f.vt, &pd, &pool) == AGES_ERR_INVALID_ARG);

    pool = f.pool(2);   // 3 slots
    ages_vt_texture t = {};
    ages_vt_texture_desc td = texture_desc(pool, 8, 1, volume(80, 10));   // 8 root pages
    CHECK(f.api->texture_create(f.ctx, f.vt, &td, &t) == AGES_ERR_INVALID_ARG);
    td = texture_desc(pool, 16, 16, volume(160, 160));
    td.volume.size_u = NAN;
    CHECK(f.api->texture_create(f.ctx, f.vt, &td, &t) == AGES_ERR_INVALID_ARG);
    td = texture_desc(pool, 16, 16, volume(160, 160));
    td.volume.axis_v = td.volume.axis_u;
    CHECK(f.api->texture_create(f.ctx, f.vt, &td, &t) == AGES_ERR_INVALID_ARG);
    td = texture_desc(pool, 15, 16, volume(160, 160));
    CHECK(f.api->texture_create(f.ctx, f.vt, &td, &t) == AGES_ERR_INVALID_ARG);

    const ages_vt_pool big = f.pool(8);
    ages_vt_texture all[AGES_VT_MAX_TEXTURES];
    for (uint32_t i = 0; i < AGES_VT_MAX_TEXTURES; ++i) all[i] = f.texture(big, 4, 4, volume(40, 40));
    td = texture_desc(big, 4, 4, volume(40, 40));
    CHECK(f.api->texture_create(f.ctx, f.vt, &td, &t) == AGES_ERR_STATE);
    CHECK(f.api->pool_destroy(f.ctx, f.vt, big) == AGES_ERR_STATE);
    OK(f.api->texture_destroy(f.ctx, f.vt, all[0]));
    CHECK(f.api->texture_destroy(f.ctx, f.vt, all[0]) == AGES_ERR_INVALID_HANDLE);

    const double lo[3] = { 1, 1, 1 }, hi[3] = { 0, 2, 2 };
    CHECK(f.api->invalidate(f.ctx, f.vt, all[1], lo, hi, AGES_VT_INVALIDATE_NORMAL) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->request_region(f.ctx, f.vt, all[1], nullptr, hi, 0) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->submit_feedback(f.ctx, f.vt, nullptr, 3, 0) == AGES_ERR_INVALID_ARG);
    const ages_vt bad = {};
    CHECK(f.api->flush(f.ctx, bad) == AGES_ERR_INVALID_HANDLE);

    // Zero capacities: nothing is produced or written, nothing is lost.
    Output out;
    ages_vt_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_VT_FRAME_INPUT_VERSION;
    in.frame = 5;
    out.prepare();
    out.o.page_capacity = 0;
    out.o.write_capacity = 0;
    OK(f.api->update(f.ctx, f.vt, &in, &out.o));
    CHECK(out.o.page_count == 0 && out.o.write_count == 0);
    CHECK(out.o.flags & AGES_VT_OUT_MORE_PENDING);
    out.prepare();
    out.o.constant_capacity = 1;
    CHECK(f.api->update(f.ctx, f.vt, &in, &out.o) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(f.update(out, 4) == AGES_ERR_INVALID_ARG);   // the frame number went back
    in.render_origin[1] = INFINITY;
    out.prepare();
    CHECK(f.api->update(f.ctx, f.vt, &in, &out.o) == AGES_ERR_INVALID_ARG);

    // An id that names an older update.
    OK(f.update(out, 6));
    CHECK(out.o.page_count > 0);
    const uint64_t stale = out.o.page_count ? out.pages[0].id : 0;
    OK(f.update(out, 7));
    CHECK(f.api->pages_discard(f.ctx, f.vt, &stale, 1) == AGES_ERR_INVALID_HANDLE);

    uint32_t count = 0;
    CHECK(f.api->debug_pool_pages(f.ctx, f.vt, big, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(count > 0);
}

int main()
{
    run();
    return done("validation");
}
