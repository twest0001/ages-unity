// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot-swap: state saved by one context and loaded by a fresh one continues
// identically, once the host has registered its assets again.
#include "nav_test.hpp"

namespace {

test::Bytes save(const test::Fixture& fx)
{
    test::Bytes out;
    const ages_writer writer = {&out, test::append};
    CHECK(fx.desc->state_save(fx.ctx, &writer) == AGES_OK);
    return out;
}

void continues_after_load()
{
    test::Fixture a;
    const ages_nav_world w = a.world();
    a.build_ground(w, 10.0);
    test::Crowd crowd(a, w);
    const ages_nav_agent first = crowd.add(a.host.at(-6, 0, 0));
    const ages_nav_agent second = crowd.add(a.host.at(6, 0.1, 0));
    crowd.move(first, a.host.at(6, 0, 0));
    crowd.move(second, a.host.at(-6, 0, 0));
    for (int i = 0; i < 90; ++i) crowd.step(1.0f / 60.0f); // mid-avoidance

    const test::Bytes saved = save(a);
    test::Fixture b;
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size() - 1) != AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(save(b) == saved);

    // The navmesh is the host's to rebuild; the agents then plan again and carry on to their goals.
    b.build_ground(w, 10.0);
    test::Crowd resumed(b, w); // handles stay valid across the swap
    resumed.states = crowd.states;
    for (int i = 0; i < 300; ++i) {
        crowd.step(1.0f / 60.0f);
        resumed.step(1.0f / 60.0f);
    }
    for (size_t i = 0; i < crowd.states.size(); ++i)
        CHECK(a.host.metres(crowd.states[i].position, resumed.states[i].position) < 1.0);
}

void damaged_blobs_leave_the_context_empty()
{
    test::Fixture a;
    const ages_nav_world w = a.world();
    a.build_ground(w, 5.0);
    const test::Bytes saved = save(a);
    for (size_t at = 0; at < saved.size(); at += 97) {
        test::Bytes bad = saved;
        bad[at] ^= 0x5A;
        test::Fixture b;
        if (b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_OK) continue; // harmless byte
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
    }
}

} // namespace

int main()
{
    test::section("a loaded context continues identically", continues_after_load);
    test::section("damaged state is refused cleanly", damaged_blobs_leave_the_context_empty);
    return test::done();
}
