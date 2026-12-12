// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged cooked sets, with the CRC repaired so that validation is reached.
#include "camera_test.hpp"
#include "ages/core/rng.hpp"

int main()
{
    test::section("damaged sets are refused or safe to run", [] {
        test::Fixture fx(true, true);
        ages::Rng rng(2);
        const size_t header = 56;
        for (int i = 0; i < 3000; ++i) {
            std::vector<unsigned char> bad = fx.blob;
            for (int k = 0; k < 1 + i % 4; ++k) {
                const uint32_t at = rng.next_below(uint32_t(bad.size()));
                bad[at] = uint8_t(rng.next());
            }
            const uint32_t crc = ages::crc32(bad.data() + header, bad.size() - header);
            memcpy(bad.data() + 8, &crc, sizeof(crc));
            if (fx.register_blob(bad) != AGES_OK) continue;
            fx.move(fx.host.point(0, 0, 0), i % 2 ? "far" : nullptr);
            fx.frame(0.016f);
        }
    });
    return test::done();
}
