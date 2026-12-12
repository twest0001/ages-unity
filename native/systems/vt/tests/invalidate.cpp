// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Invalidation: recent pages are rendered again into their slot, old ones are
// dropped, on every level that touches the box.
#include "vt_test.hpp"

using namespace test;

static void run()
{
    Fixture f;
    f.generous();
    const ages_vt_texture t = f.texture(f.pool(8), 16, 16, volume(160, 160));
    const uint32_t id = f.info(t).table_id;
    Output out;
    OK(f.update(out, 1));
    f.submit({ word(id, 0, 0, 0), word(id, 15, 15, 0), word(id, 0, 0, 2) }, 1);
    OK(f.update(out, 2));
    const ages_vt_page* a = find_page(out, 0, 0, 0, 16, 16);
    const ages_vt_page* a2 = find_page(out, 2, 0, 0, 16, 16);
    CHECK(a && a2 && find_page(out, 0, 15, 15, 16, 16));
    if (!a || !a2) return;
    const uint32_t ax = a->dest_x, ay = a->dest_y, bx = a2->dest_x, by = a2->dest_y;

    f.submit({ word(id, 0, 0, 0), word(id, 0, 0, 2) }, 99);
    OK(f.update(out, 100));
    CHECK(out.o.page_count == 0);

    const double lo[3] = { 2, 2, 0 }, hi[3] = { 7, 7, 1 };
    OK(f.api->invalidate(f.ctx, f.vt, t, lo, hi, AGES_VT_INVALIDATE_HIGH));
    // A box over the far corner reaches the old page, which is dropped.
    const double far_lo[3] = { 152, 152, 0 }, far_hi[3] = { 158, 158, 1 };
    OK(f.api->invalidate(f.ctx, f.vt, t, far_lo, far_hi, AGES_VT_INVALIDATE_NORMAL));
    OK(f.update(out, 101));
    CHECK(out.o.page_count == 3);   // A, its level-2 ancestor and the root
    a = find_page(out, 0, 0, 0, 16, 16);
    a2 = find_page(out, 2, 0, 0, 16, 16);
    CHECK(a && a->dest_x == ax && a->dest_y == ay);
    CHECK(a2 && a2->dest_x == bx && a2->dest_y == by);
    CHECK(find_page(out, 4, 0, 0, 16, 16) != nullptr);
    CHECK(find_page(out, 0, 15, 15, 16, 16) == nullptr);
    CHECK(f.info(t).resident_pages == 3);

    f.submit({ word(id, 15, 15, 0) }, 101);
    OK(f.update(out, 102));
    CHECK(out.o.page_count == 1 && find_page(out, 0, 15, 15, 16, 16));

    // Outside the volume: nothing happens.
    const double out_lo[3] = { 500, 500, 0 }, out_hi[3] = { 501, 501, 1 };
    OK(f.api->invalidate(f.ctx, f.vt, t, out_lo, out_hi, AGES_VT_INVALIDATE_NORMAL));
    OK(f.update(out, 103));
    CHECK(out.o.page_count == 0 && out.o.write_count == 0);
}

int main()
{
    run();
    return done("invalidate");
}
