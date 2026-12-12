// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "plugin_test.hpp"

int main()
{
    std::vector<uint8_t> blob;
    ages_post_view v = {};
    {
        Plugin p;
        v = p.view();
        ages_post_frame_output out;
        CHECK(p.build(v, p.settings(), &out) == AGES_OK);
        blob = p.save();
    }
    {
        Plugin p;
        CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(p.save() == blob);
        ages_post_frame_output out;
        CHECK(p.build(v, p.settings(), &out) == AGES_OK); // the handle survives
        CHECK((out.dirty & AGES_POST_DIRTY_HISTORY) == 0u);
    }
    // Truncated and damaged blobs are refused and leave an empty, usable context.
    for (size_t cut = 0; cut < blob.size(); cut += 7) {
        Plugin p;
        CHECK(p.desc->state_load(p.ctx, blob.data(), cut) != AGES_OK);
        p.view();
    }
    for (size_t i = 0; i < blob.size(); ++i) {
        std::vector<uint8_t> bad = blob;
        bad[i] ^= 0x5A;
        Plugin p;
        p.desc->state_load(p.ctx, bad.data(), bad.size()); // any result, no crash
    }
    return 0;
}
