// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, save again: the same bytes, and the same
// records and values from then on.
#include "cine_test.hpp"

using test::kStep;

int main()
{
    test::section("state round trip", [] {
        test::Fixture a;
        test::load_sample(a, 1, 2);
        const ages_cine_player first = a.create(2);
        const ages_cine_player second = a.create(2, AGES_CINE_FINISH_HOLD);
        a.play(first, 1.0f, AGES_CINE_LOOP_PINGPONG);
        a.play(second, 0.5f);
        for (int i = 0; i < 3; ++i) a.advance(kStep, 1.25);
        const test::Bytes saved = test::save_state(a.desc, a.ctx);

        test::Fixture b;
        test::load_sample(b, 1, 2);
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
        CHECK(test::save_state(b.desc, b.ctx) == saved);

        for (int i = 0; i < 40; ++i) {
            const std::vector<ages_cine_record> ra = a.advance(kStep, 1.25), rb = b.advance(kStep, 1.25);
            CHECK(ra.size() == rb.size());
            if (ra.size() == rb.size() && !ra.empty())
                CHECK(memcmp(ra.data(), rb.data(), ra.size() * sizeof(ages_cine_record)) == 0);
            for (const ages_cine_player p : {first, second}) {
                const test::Frame fa = a.evaluate(p), fb = b.evaluate(p);
                CHECK(fa.values == fb.values);
                CHECK(fa.slot_flags == fb.slot_flags);
            }
        }
    });

    CHECK(test::g_live == 0);
    return test::done();
}
