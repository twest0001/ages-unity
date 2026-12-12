// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A saved state continues bit for bit in a fresh context, as a hot swap does.
#include "flesh_fixture.hpp"

int main()
{
    test::section("state round trip continues identically", [] {
        test::Host host;
        {
            test::World a(host);
            CHECK(a.load_asset() && a.create());
            for (int i = 0; i < 30; ++i) {
                a.bone.pos.x += 0.005f;
                CHECK(a.step() == AGES_OK);
            }
            std::vector<uint8_t> state;
            const ages_writer out = test::writer(state);
            CHECK(a.desc->state_save(a.ctx, &out) == AGES_OK);

            test::World b(host);
            b.blob = a.blob;
            CHECK(b.register_asset());
            CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
            b.instance = a.instance;
            b.bone = a.bone;
            for (int i = 0; i < 30; ++i) {
                CHECK(a.step() == AGES_OK);
                CHECK(b.step() == AGES_OK);
            }
            const std::vector<ages_vec3> pa = a.positions(), pb = b.positions();
            CHECK(pa.size() == pb.size() && memcmp(pa.data(), pb.data(), pa.size() * sizeof(ages_vec3)) == 0);
        }
        CHECK(test::g_live == 0);
    });
    return test::done();
}
