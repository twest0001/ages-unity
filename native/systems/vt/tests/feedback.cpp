// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Feedback words: the root page first, duplicates merged, nonsense counted.
#include "vt_test.hpp"

using namespace test;

static void run()
{
    Fixture f;
    f.generous();
    const ages_vt_texture t = f.texture(f.pool(8), 16, 16, volume(160, 160));
    const uint32_t id = f.info(t).table_id;
    CHECK(f.info(t).max_level == 4);
    Output out;

    OK(f.update(out, 1));
    CHECK(out.o.page_count == 1 && out.pages[0].level == 4);
    CHECK((out.pages[0].flags & AGES_VT_PAGE_LOCKED) != 0);
    CHECK(out.o.range_count == 5 && out.constants[id].bias[3] == 1.0f);
    CHECK(f.info(t).flags & AGES_VT_TEXTURE_ROOT_MAPPED);

    const uint32_t w = word(id, 3, 5, 0);
    f.submit({ w, w, w, AGES_VT_FEEDBACK_EMPTY, w, w,
               word(15, 0, 0, 0),      // no such texture
               word(id, 0, 0, 5),      // above the coarsest level
               word(id, 16, 0, 0),     // outside
               word(id, 8, 0, 1),      // outside at level 1
               AGES_VT_FEEDBACK_EMPTY },
             1);
    OK(f.update(out, 2));
    CHECK(out.o.invalid_words == 4);
    CHECK(out.o.requested_pages == 1 && out.o.resident_pages == 0 && out.o.produced_pages == 1);
    CHECK(find_page(out, 0, 3, 5, 16, 16) != nullptr);

    f.submit({ w }, 2);
    OK(f.update(out, 3));
    CHECK(out.o.requested_pages == 1 && out.o.resident_pages == 1 && out.o.page_count == 0);
    CHECK(out.o.invalid_words == 0 && out.o.write_count == 0);

    // A texture created now ignores feedback rendered before it existed.
    const ages_vt_texture late = f.texture(f.pool(8), 16, 16, volume(160, 160));
    f.submit({ word(f.info(late).table_id, 0, 0, 0) }, 3);
    OK(f.update(out, 4));
    CHECK(out.o.invalid_words == 1 && out.o.page_count == 1 && out.pages[0].level == 4);
}

int main()
{
    run();
    return done("feedback");
}
