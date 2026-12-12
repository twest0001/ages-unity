// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged state blobs load cleanly or are refused, and the context stays usable.
#include "cine_test.hpp"

int main()
{
    test::section("mutated state", [] {
        test::Bytes good;
        {
            test::Fixture fx;
            test::load_sample(fx, 1, 2);
            for (int i = 0; i < 3; ++i) fx.play(fx.create(2), 1.0f + float(i), i);
            fx.advance(test::kStep, 2.0);
            good = test::save_state(fx.desc, fx.ctx);
        }
        test::Random rnd(0x57A7E);
        for (int round = 0; round < 3000; ++round) {
            test::Bytes bad = good;
            if (round % 3 == 0) {
                bad.resize(rnd.below(uint32_t(bad.size())) + 1);
            } else {
                const uint32_t edits = 1u + rnd.below(6);
                for (uint32_t e = 0; e < edits; ++e) bad[rnd.below(uint32_t(bad.size()))] = uint8_t(rnd.u64());
            }
            test::Fixture fx;
            test::load_sample(fx, 1, 2);
            fx.desc->state_load(fx.ctx, bad.data(), bad.size());
            std::vector<ages_cine_record> records(4096);
            uint32_t n = 0;
            const ages_result r =
                fx.api->advance(fx.ctx, test::kStep, records.data(), uint32_t(records.size()), &n);
            CHECK(r == AGES_OK || r == AGES_ERR_BUFFER_TOO_SMALL);
        }
    });

    CHECK(test::g_live == 0);
    return test::done();
}
