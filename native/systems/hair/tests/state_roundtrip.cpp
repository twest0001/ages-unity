// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, register the assets again: the same bytes and
// the same frames from then on. Damaged blobs are refused.
#include "hair_test.hpp"

namespace {

test::Bytes save(const test::Fixture& fx)
{
    test::Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    CHECK(fx.desc->state_save(fx.ctx, &w) == AGES_OK);
    return out;
}

void drive(test::Fixture& fx, int frame)
{
    fx.transform.pos.y = 2.0f * sinf((float)frame * 0.2f);
    fx.step(1.0f / 50.0f);
}

} // namespace

int main()
{
    {
        test::Fixture a, b(false);
        for (int i = 0; i < 45; ++i) drive(a, i);
        const test::Bytes state = save(a);
        CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
        b.inst = a.inst;
        b.transform = a.transform;
        b.resize();
        CHECK(save(b) == state);
        for (int i = 45; i < 90; ++i) {
            drive(a, i);
            drive(b, i);
            CHECK(memcmp(a.deltas.data(), b.deltas.data(), a.deltas.size() * sizeof(ages_hair_gpu_guide_delta)) == 0);
        }

        test::Fixture c(false);
        for (size_t cut = 0; cut < state.size(); cut += 97)
            CHECK(c.desc->state_load(c.ctx, state.data(), cut) != AGES_OK);
        for (size_t at = 0; at < state.size(); at += 53) {
            test::Bytes bad = state;
            bad[at] ^= 0x40u; // the CRC catches every single-bit change
            CHECK(c.desc->state_load(c.ctx, bad.data(), bad.size()) != AGES_OK);
        }
        CHECK(c.desc->state_load(c.ctx, state.data(), state.size()) == AGES_OK);
    }
    return test::done("state_roundtrip");
}
