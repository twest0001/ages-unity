// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Locked pages first, then the most requested; budgets delay and lose nothing.
#include "vt_test.hpp"

using namespace test;

static void run()
{
    Fixture f;
    f.generous(0);
    const ages_vt_texture t = f.texture(f.pool(8), 16, 16, volume(160, 160));
    const uint32_t id = f.info(t).table_id;
    ages_vt_quality q = {};
    q.size = sizeof(q);
    q.version = AGES_VT_QUALITY_VERSION;
    OK(f.api->get_quality(f.ctx, f.vt, &q));
    q.max_uploads_per_frame = 4;
    OK(f.api->set_quality(f.ctx, f.vt, &q));

    std::vector<uint32_t> words;
    for (uint32_t i = 0; i < 10; ++i)
        for (uint32_t n = 0; n <= i; ++n) words.push_back(word(id, i, 0, 0));

    Output out;
    f.submit(words, 0);
    OK(f.update(out, 1));
    CHECK(out.o.page_count >= 1 && out.pages[0].level == 4);   // the locked root leads
    CHECK(out.o.throttled_pages == 0);   // nothing finer is asked for before the root exists

    f.submit(words, 1);
    OK(f.update(out, 2));
    CHECK(out.o.page_count == 4 && out.o.throttled_pages == 6);
    for (uint32_t i = 6; i < 10; ++i) CHECK(find_page(out, 0, i, 0, 16, 16) != nullptr);

    uint32_t produced = out.o.page_count;
    for (uint64_t frame = 3; frame < 6; ++frame) {
        f.submit(words, frame - 1);
        OK(f.update(out, frame));
        produced += out.o.page_count;
    }
    CHECK(produced == 10);
    CHECK(f.info(t).resident_pages == 11);

    // Arrays too small: the table writes arrive over several updates.
    OK(f.api->flush(f.ctx, f.vt));
    uint32_t pending = 0;
    for (uint64_t frame = 6; frame < 40; ++frame) {
        ages_vt_frame_input in = {};
        in.size = sizeof(in);
        in.version = AGES_VT_FRAME_INPUT_VERSION;
        in.frame = frame;
        out.prepare();
        out.o.write_capacity = 6;
        OK(f.api->update(f.ctx, f.vt, &in, &out.o));
        CHECK(out.o.write_count <= 6);
        pending = out.o.flags & AGES_VT_OUT_MORE_PENDING;
        if (!pending) break;
    }
    CHECK(pending == 0);

    // The engine cannot render: nothing is allocated.
    OK(f.api->flush(f.ctx, f.vt));
    OK(f.update(out, 41, AGES_VT_FRAME_PRODUCER_NOT_READY));
    CHECK(out.o.page_count == 0 && (out.o.flags & AGES_VT_OUT_FULL_REFRESH));
}

int main()
{
    run();
    return done("priority_budget");
}
