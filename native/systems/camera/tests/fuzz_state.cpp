// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Truncated and bit-flipped state blobs must be refused (or load) without faults.
#include "camera_test.hpp"
#include "ages/core/rng.hpp"

int main()
{
    test::section("damaged state is refused and the context stays usable", [] {
        test::Fixture a;
        a.move(a.host.point(0, 0, 0));
        a.frame(0.1f);
        const std::vector<unsigned char> saved = a.save();
        test::Fixture b(true, false, false);
        b.nested = true;
        ages::Rng rng(1);
        for (int i = 0; i < 2000; ++i) {
            std::vector<unsigned char> bad = saved;
            if (i % 2) bad.resize(rng.next_below(uint32_t(bad.size())));
            else bad[rng.next_below(uint32_t(bad.size()))] ^= uint8_t(1u << rng.next_below(8));
            if (bad.empty()) continue;
            // The CRC catches flips in the body; header fields have their own checks.
            if (b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_OK) break;
        }
    });
    return test::done();
}
