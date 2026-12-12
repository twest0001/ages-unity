// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save/load and asset replacement for the dialog library.

#include "asset_builder.hpp"

using namespace test;

namespace {

constexpr uint32_t kTalk = 1;
constexpr uint32_t kSub = 2;

AssetBuilder conversation()
{
    AssetBuilder a;
    a.var(50, 3);
    a.node(1).links = { 2 };
    Node& jump = a.node(2, AGES_DIALOG_NODE_LINK);
    jump.link_entry_id = kSub;
    jump.links = { 4 };
    a.option(3);
    a.option(4);
    a.entry(kTalk, { 1 });
    a.entry(kSub, { 3 });
    return a;
}

bool same(const Cmds& a, const Cmds& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
}

void round_trip()
{
    const Bytes blob = conversation().build();
    Ctx a;
    CHECK(a.add_asset(1, blob) == AGES_OK);
    const ages_dialog_instance h = a.create(1);
    a.start(h, kTalk);
    a.choose(h, 0); // inside the sub-conversation, with checkpoints
    const Bytes state = save_state(a.desc, a.ctx);

    Ctx b;
    CHECK(b.add_asset(1, blob) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
    CHECK(save_state(b.desc, b.ctx) == state);
    CHECK(same(a.choose(h, 0), b.choose(h, 0)));
    CHECK(same(a.choose(h, 0), b.choose(h, 0)));
}

void waiting_for_the_host()
{
    AssetBuilder base;
    base.node(1, AGES_DIALOG_NODE_ACTION).links = { 2 };
    base.node(2);
    base.entry(kTalk, { 1 });
    const Bytes blob = base.build();
    Ctx a;
    CHECK(a.add_asset(1, blob) == AGES_OK);
    const ages_dialog_instance h = a.create(1);
    a.start(h, kTalk);
    const Bytes state = save_state(a.desc, a.ctx);

    Ctx b;
    CHECK(b.add_asset(1, blob) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
    CHECK(b.info(h).status == AGES_DIALOG_STATUS_WAITING_HOST);
    CHECK(same(a.complete(h), b.complete(h)));
}

void replaced_asset()
{
    AssetBuilder base = conversation();
    Ctx c;
    CHECK(c.add_asset(1, base.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);
    c.start(h, kTalk);
    c.write(h, 0, 9);

    // An edit that keeps the current node keeps the position and the variables.
    base.option(5);
    base.nodes[1].links = { 2, 5 };
    CHECK(c.add_asset(1, base.build()) == AGES_OK);
    CHECK(c.info(h).node_id == 1);
    uint32_t value = 0;
    CHECK(c.api->vars_read(c.ctx, h, 0, 1, &value) == AGES_OK);
    CHECK(value == 9);
    c.refresh(h);
    CHECK(c.choices(h).size() == 2);

    // Removing it ends the conversation at the next call.
    AssetBuilder other;
    other.node(7);
    other.entry(kTalk, { 7 });
    CHECK(c.add_asset(1, other.build()) == AGES_OK);
    CHECK(ended(c.choose(h, 0)) == AGES_DIALOG_END_ASSET);
}

void damaged()
{
    const Bytes blob = conversation().build();
    Ctx a;
    CHECK(a.add_asset(1, blob) == AGES_OK);
    const ages_dialog_instance h = a.create(1);
    a.start(h, kTalk);
    const Bytes state = save_state(a.desc, a.ctx);

    Random rng(1234);
    g_quiet = true;
    for (int i = 0; i < 4000; ++i) {
        Bytes bad = mutate(state, rng);
        reseal(bad);
        Ctx b;
        CHECK(b.add_asset(1, blob) == AGES_OK);
        if (b.desc->state_load(b.ctx, bad.data(), bad.size()) != AGES_OK) continue;
        ages_dialog_instance list[4];
        uint32_t total = 0;
        CHECK(b.api->instance_list(b.ctx, 0, 4, list, &total) == AGES_OK);
        for (uint32_t k = 0; k < total && k < 4; ++k) {
            for (int step = 0; step < 4; ++step) {
                b.choose(list[k], 0);
                b.complete(list[k]);
                b.refresh(list[k]);
            }
        }
    }
    g_quiet = false;
}

} // namespace

int main()
{
    section("dialog state round trip", round_trip);
    section("dialog state while waiting for the host", waiting_for_the_host);
    section("dialog replaced asset", replaced_asset);
    section("dialog damaged state", damaged);
    CHECK(g_live == 0);
    return g_failures ? 1 : 0;
}
