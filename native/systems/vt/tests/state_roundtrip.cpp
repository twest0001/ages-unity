// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load, save is byte-identical and the loaded context behaves like the
// saved one: same handles, same pages, same constants.
#include "vt_test.hpp"

using namespace test;

static void run()
{
    Fixture f;
    f.generous();
    const ages_vt_pool pool = f.pool(8);
    const ages_vt_texture first = f.texture(pool, 16, 16, volume(160, 160));
    const ages_vt_texture gone = f.texture(pool, 16, 16, volume(160, 160));
    const ages_vt_texture second = f.texture(f.pool(4), 8, 2, volume(80, 20));
    OK(f.api->texture_destroy(f.ctx, f.vt, gone));   // a hole in the handle pool
    const uint32_t a = f.info(first).table_id, b = f.info(second).table_id;
    Output out;
    for (uint64_t frame = 1; frame < 12; ++frame) {
        f.submit({ word(a, uint32_t(frame), 3, 0), word(a, 2, uint32_t(frame) % 8, 1),
                   word(b, uint32_t(frame) % 8, 1, 0) },
                 frame - 1);
        OK(f.update(out, frame));
    }
    const double lo[3] = { 0, 0, 0 }, hi[3] = { 60, 60, 1 };
    OK(f.api->invalidate(f.ctx, f.vt, first, lo, hi, AGES_VT_INVALIDATE_NORMAL));

    const Bytes saved = f.save();
    Fixture g(false);
    OK(g.desc->state_load(g.ctx, saved.data(), saved.size()));
    g.vt = f.vt;
    CHECK(g.save() == saved);
    CHECK(g.info(first).resident_pages == f.info(first).resident_pages);
    CHECK(g.info(second).table_id == b);

    // Both create the same new handle next.
    const ages_vt_texture n1 = f.texture(pool, 4, 4, volume(40, 40));
    const ages_vt_texture n2 = g.texture(pool, 4, 4, volume(40, 40));
    CHECK(n1.id == n2.id);

    Output other;
    for (uint64_t frame = 12; frame < 30; ++frame) {
        const std::vector<uint32_t> words = { word(a, uint32_t(frame) % 16, 5, 0),
                                              word(b, uint32_t(frame) % 8, 0, 0) };
        f.submit(words, frame - 1);
        g.submit(words, frame - 1);
        OK(f.update(out, frame));
        OK(g.update(other, frame));
        CHECK(out.o.page_count == other.o.page_count);
        CHECK(out.o.page_count != other.o.page_count ||
              memcmp(out.pages.data(), other.pages.data(), out.o.page_count * sizeof(ages_vt_page)) == 0);
        CHECK(out.o.constant_count == other.o.constant_count);
        CHECK(memcmp(out.constants, other.constants, sizeof(out.constants)) == 0);
        CHECK((other.o.flags & AGES_VT_OUT_FULL_REFRESH) == (frame == 12 ? AGES_VT_OUT_FULL_REFRESH : 0u));
    }
    CHECK(f.save() == g.save());
}

int main()
{
    run();
    return done("state_roundtrip");
}
