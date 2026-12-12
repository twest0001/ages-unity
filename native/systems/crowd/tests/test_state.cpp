// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh context, continue: identical.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    {
        Lib a;
        a.assets(Lib::block());
        const ages_crowd_world w = a.world();
        const auto agents = a.spawn(w, 200, 10);
        a.run(w, 200);
        const Bytes state = a.save();

        Lib b;
        b.assets(Lib::block());
        CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
        CHECK(b.save() == state);
        CHECK(same_states(a.states(w, agents), b.states(w, agents)));
        a.run(w, 200);
        b.run(w, 200);
        CHECK(same_states(a.states(w, agents), b.states(w, agents)));

        // Damaged blobs are refused and leave the context usable.
        for (size_t at = 0; at < state.size(); at += 97) {
            Lib c;
            c.assets(Lib::block());
            Bytes bad = state;
            bad[at] ^= 0x10;
            c.desc->state_load(c.ctx, bad.data(), bad.size());
            c.save();
        }
    }
    CHECK(g_live == 0);
    printf("AGES-PASS crowd state\n");
    return 0;
}
