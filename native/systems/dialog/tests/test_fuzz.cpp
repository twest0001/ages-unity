// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Byte-mutated asset blobs: each is refused, or can be driven without crashing
// or leaking. (Mutated state blobs are in test_state.cpp.) Worth running under
// the clang sanitizer preset.

#include "asset_builder.hpp"

using namespace test;

namespace {

constexpr uint32_t kTalk = 1;
constexpr uint32_t kSub = 2;

// One of everything, so that every table has bytes to damage.
Bytes rich()
{
    AssetBuilder a;
    const uint32_t gold = a.var(50, 3);
    a.node(1).links = { 2, 3, 4 };
    Node& jump = a.node(2, AGES_DIALOG_NODE_LINK);
    jump.link_entry_id = kSub;
    jump.links = { 5 };
    a.option(3).reqs = { { gold, AGES_DIALOG_OP_GE, 2, AGES_DIALOG_REQ_FAILED_VISIBLE } };
    a.nodes[3].choices[0].repeat_var = gold;
    a.nodes[3].links = { 6 };
    a.option(4).links = { 7 };
    Node& act = a.node(5, AGES_DIALOG_NODE_ACTION);
    act.effects = { { AGES_DIALOG_EFFECT_ADD, gold, 1, 0 }, { AGES_DIALOG_EFFECT_HOST, 3, 4, 0 } };
    act.links = { 1 };
    a.node(6, AGES_DIALOG_NODE_RETURN_LAST);
    a.node(7, AGES_DIALOG_NODE_PASS).links = { 8, 9 };
    a.nodes[7].order = AGES_DIALOG_ORDER_RANDOM;
    a.node(8, AGES_DIALOG_NODE_RETURN_CURRENT);
    a.node(9, AGES_DIALOG_NODE_RETURN_START);
    a.option(10);
    a.entry(kTalk, { 1 });
    a.entry(kSub, { 10, 2 });
    return a.build();
}

void drive(Ctx& c, Random& rng)
{
    ages_dialog_instance h = { 0 };
    if (c.api->instance_create(c.ctx, 1, 0, rng.u64(), &h) != AGES_OK) return;
    for (int step = 0; step < 24; ++step) {
        switch (c.info(h).status) {
        case AGES_DIALOG_STATUS_WAITING_CHOICE:
            c.choose(h, rng.below(uint32_t(c.choices(h).size()) + 1));
            break;
        case AGES_DIALOG_STATUS_WAITING_HOST:
            c.complete(h, int32_t(rng.below(9)), rng.below(12));
            if (c.last != AGES_OK) c.complete(h);
            break;
        default:
            c.start(h, rng.below(4) ? kTalk : kSub);
            break;
        }
        if (rng.below(4) == 0) {
            const ages_dialog_var_write w = { h, rng.below(3), rng.below(40) };
            c.api->vars_write(c.ctx, &w, 1);
            if (c.info(h).status == AGES_DIALOG_STATUS_WAITING_CHOICE) c.refresh(h);
        }
    }
}

void mutated_assets()
{
    const Bytes good = rich();
    Random rng(99);
    {
        Ctx c;
        CHECK(c.add_asset(1, good) == AGES_OK);
        for (int i = 0; i < 64; ++i)
            drive(c, rng);
    }
    g_quiet = true;
    int accepted = 0;
    for (int i = 0; i < 10000; ++i) {
        const Bytes bad = mutate(good, rng);
        Ctx c;
        if (c.add_asset(1, bad) != AGES_OK) continue;
        ++accepted;
        drive(c, rng);
    }
    g_quiet = false;
    CHECK(accepted > 0); // else the mutations never get past the header
}

} // namespace

int main()
{
    section("dialog mutated assets", mutated_assets);
    CHECK(g_live == 0);
    return g_failures ? 1 : 0;
}
