// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Traversal tests for the dialog library, through its function table only.
// The §2.1 numbers refer to docs/systems/dialog/DESIGN.md.

#include "asset_builder.hpp"

using namespace test;

namespace {

constexpr uint32_t kTalk = 1;
constexpr uint32_t kSub = 2;
constexpr uint32_t kGold = 50;

void linear()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    a.node(2);
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    CHECK(line_of(c.start(h, kTalk)) == 1);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_WAITING_CHOICE);
    CHECK(c.choices(h).size() == 1 && c.choices(h)[0].flags == AGES_DIALOG_CHOICE_CONTINUE);
    CHECK(line_of(c.choose(h, 0)) == 2);
    // §2.1 #5: the last line still offers "continue".
    CHECK(c.choices(h).size() == 1);
    CHECK(ended(c.choose(h, 0)) == AGES_DIALOG_END_COMPLETE);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_ENDED);
}

void requirements()
{
    AssetBuilder a;
    const uint32_t gold = a.var(kGold, 0);
    a.node(1).links = { 2, 3, 4 };
    a.option(2);
    a.option(3).reqs = { { gold, AGES_DIALOG_OP_GE, 10, AGES_DIALOG_REQ_FAILED_VISIBLE } };
    a.option(4).reqs = { { gold, AGES_DIALOG_OP_GE, 10, AGES_DIALOG_REQ_FAILED_HIDDEN } };
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    auto offered = c.choices(h);
    CHECK(offered.size() == 2);
    CHECK(offered.size() == 2 && offered[0].available == 1 && offered[1].available == 0);
    // §2.1 #6: picking an unavailable choice changes nothing.
    c.choose(h, 1);
    CHECK(c.last == AGES_ERR_STATE);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_WAITING_CHOICE);

    c.write(h, gold, 10);
    const Cmds changed = c.refresh(h);
    CHECK(changed.size() == 1 && changed[0].kind == AGES_DIALOG_CMD_CHOICES);
    CHECK(c.refresh(h).empty());
    CHECK(c.choices(h).size() == 3);
    CHECK(line_of(c.choose(h, 2)) == 4);

    // §2.1 #14: nothing available still leaves a way out.
    c.write(h, gold, 0);
    c.choose(h, 0);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_ENDED);
    AssetBuilder locked;
    const uint32_t key = locked.var(kGold, 0);
    locked.node(1).links = { 2 };
    locked.option(2).reqs = { { key, AGES_DIALOG_OP_NE, 0, AGES_DIALOG_REQ_FAILED_VISIBLE } };
    locked.entry(kTalk, { 1 });
    CHECK(c.add_asset(2, locked.build()) == AGES_OK);
    const ages_dialog_instance g = c.create(2);
    c.start(g, kTalk);
    offered = c.choices(g);
    CHECK(offered.size() == 2 && offered[1].flags == AGES_DIALOG_CHOICE_CONTINUE);
    CHECK(ended(c.choose(g, 1)) == AGES_DIALOG_END_COMPLETE);
}

void guards()
{
    AssetBuilder a;
    a.node(1, AGES_DIALOG_NODE_PASS).links = { 1 };
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);
    // §2.1 #4
    CHECK(ended(c.start(h, kTalk)) == AGES_DIALOG_END_LOOP);
    CHECK(ended(c.start(h, 99)) == AGES_DIALOG_END_NO_ENTRY);
}

void link_and_return()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    Node& jump = a.node(2, AGES_DIALOG_NODE_LINK);
    jump.link_entry_id = kSub;
    jump.links = { 4 };
    a.option(3);
    a.option(4);
    a.entry(kTalk, { 1 });
    a.entry(kSub, { 3 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    CHECK(c.choices(h).size() == 1 && c.choices(h)[0].node_id == 3);
    CHECK(line_of(c.choose(h, 0)) == 3);
    CHECK(c.info(h).scope_depth == 1);
    CHECK(line_of(c.choose(h, 0)) == 4); // back through the link, then on
    CHECK(c.info(h).scope_depth == 0);
}

void link_cycle()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    a.node(2, AGES_DIALOG_NODE_LINK).link_entry_id = kSub;
    a.entry(kTalk, { 1 });
    a.entry(kSub, { 2 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);
    // §2.1 #8: collection stops at the depth limit instead of recursing forever.
    CHECK(line_of(c.start(h, kTalk)) == 1);
}

void effects()
{
    AssetBuilder a;
    const uint32_t gold = a.var(kGold, 1);
    a.node(1, AGES_DIALOG_NODE_PASS).effects = { { AGES_DIALOG_EFFECT_SET, gold, 5, 0 },
                                                 { AGES_DIALOG_EFFECT_ADD, gold, 2, 0 } };
    a.nodes[1].links = { 2 };
    Node& act = a.node(2, AGES_DIALOG_NODE_ACTION);
    act.task_kind = 42;
    act.effects = { { AGES_DIALOG_EFFECT_HOST, 9, 11, 0 }, { AGES_DIALOG_EFFECT_ADD, gold, 100, 0 } };
    act.links = { 3 };
    a.node(3);
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    const Cmds cmds = c.start(h, kTalk);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_WAITING_HOST);
    CHECK(cmds.size() == 4); // enter 1, enter 2, exec, effect
    CHECK(cmds.size() == 4 && cmds[2].kind == AGES_DIALOG_CMD_EXEC && cmds[2].task_kind == 42);
    CHECK(cmds.size() == 4 && cmds[3].kind == AGES_DIALOG_CMD_EFFECT && cmds[3].task_kind == 9 && cmds[3].data == 11);
    uint32_t value = 0;
    CHECK(c.api->vars_read(c.ctx, h, gold, 1, &value) == AGES_OK);
    CHECK(value == 7); // the waiting node's own effects are not applied yet
    CHECK(line_of(c.complete(h)) == 3);
    CHECK(c.api->vars_read(c.ctx, h, gold, 1, &value) == AGES_OK);
    CHECK(value == 107);

    c.start(h, kTalk);
    CHECK(c.last == AGES_ERR_STATE); // still waiting for a choice
    c.choose(h, 0);
    c.start(h, kTalk);
    CHECK(ended(c.complete(h, AGES_DIALOG_RESULT_ABORT)) == AGES_DIALOG_END_ABORTED);
    CHECK(c.api->vars_read(c.ctx, h, gold, 1, &value) == AGES_OK);
    CHECK(value == 7); // abort skips effects
}

void returns()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    a.node(2).links = { 3 };
    a.node(3, AGES_DIALOG_NODE_RETURN_LAST);
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    c.choose(h, 0);
    CHECK(c.info(h).checkpoint_count == 2);
    // §2.1 #1: going back repeatedly keeps working.
    for (int i = 0; i < 3; ++i) {
        CHECK(line_of(c.choose(h, 0)) == 1);
        CHECK(c.info(h).checkpoint_count == 1);
        CHECK(line_of(c.choose(h, 0)) == 2);
    }
}

void repeats()
{
    AssetBuilder a;
    const uint32_t items = a.var(kGold, 3);
    a.node(1).links = { 2 };
    a.option(2).choices[0].repeat_var = items;
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    auto offered = c.choices(h);
    CHECK(offered.size() == 3);
    CHECK(offered.size() == 3 && offered[2].param == 2);
    const Cmds cmds = c.choose(h, 2);
    CHECK(line_of(cmds) == 2);
    CHECK(!cmds.empty() && cmds[0].param == 2);

    // §2.1 #10: no items means no choice, not a silent move to the node.
    c.write(h, items, 0);
    c.choose(h, 0);
    c.start(h, kTalk);
    offered = c.choices(h);
    CHECK(offered.size() == 1 && offered[0].flags == AGES_DIALOG_CHOICE_CONTINUE);
    CHECK(ended(c.choose(h, 0)) == AGES_DIALOG_END_COMPLETE);
}

void branch_orders()
{
    for (int32_t order : { AGES_DIALOG_ORDER_FIRST, AGES_DIALOG_ORDER_LAST, AGES_DIALOG_ORDER_RANDOM }) {
        AssetBuilder a;
        a.node(1, AGES_DIALOG_NODE_PASS).order = order; // the node being left decides
        a.nodes[1].links = { 2, 3 };
        a.node(2);
        a.node(3);
        a.entry(kTalk, { 1 });
        Ctx c;
        CHECK(c.add_asset(1, a.build()) == AGES_OK);
        uint32_t seen = 0;
        for (uint64_t seed = 0; seed < 32; ++seed) {
            const uint32_t line = line_of(c.start(c.create(1, seed), kTalk));
            CHECK(line == 2 || line == 3);
            seen |= 1u << line;
            // Same seed, same path.
            CHECK(line_of(c.start(c.create(1, seed), kTalk)) == line);
        }
        CHECK(seen == (order == AGES_DIALOG_ORDER_FIRST ? 4u : order == AGES_DIALOG_ORDER_LAST ? 8u : 12u));
    }
}

void return_current_and_start()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    a.node(2).links = { 3, 4 };
    a.option(3).links = { 5 };
    a.option(4).links = { 6 };
    a.node(5, AGES_DIALOG_NODE_RETURN_CURRENT);
    a.node(6, AGES_DIALOG_NODE_RETURN_START);
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    c.choose(h, 0); // at 2
    c.choose(h, 0); // line 3
    // 3 -> 5 returns to the last choice offered, which is line 3's "continue".
    CHECK(line_of(c.choose(h, 0)) == 3);
    c.start(h, kTalk);
    CHECK(c.last == AGES_ERR_STATE);

    const ages_dialog_instance g = c.create(1);
    c.start(g, kTalk);
    c.choose(g, 0);
    c.choose(g, 1); // line 4
    CHECK(line_of(c.choose(g, 0)) == 1);
    CHECK(c.info(g).checkpoint_count == 1);
}

void links_across_assets()
{
    AssetBuilder a;
    a.node(1).links = { 2, 3 };
    a.node(2, AGES_DIALOG_NODE_LINK).link_entry_id = kSub;
    Node& hidden = a.node(3, AGES_DIALOG_NODE_LINK);
    hidden.link_entry_id = kSub;
    const uint32_t flag = a.var(kGold, 0);
    hidden.reqs = { { flag, AGES_DIALOG_OP_NE, 0, AGES_DIALOG_REQ_FAILED_HIDDEN } };
    a.entry(kTalk, { 1 });
    AssetBuilder b;
    b.option(1);
    b.entry(kSub, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    CHECK(c.add_asset(2, b.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    // §2.1 #7 and #13: another asset is reached; the hidden link adds nothing.
    c.start(h, kTalk);
    auto offered = c.choices(h);
    CHECK(offered.size() == 1);
    CHECK(offered.size() == 1 && offered[0].asset_id == 2);
    CHECK(c.api->asset_unregister(c.ctx, 1) == AGES_ERR_STATE);
    const Cmds cmds = c.choose(h, 0);
    CHECK(!cmds.empty() && cmds[0].asset_id == 2);
}

void nested_links()
{
    AssetBuilder a;
    a.node(1).links = { 2 };
    Node& outer = a.node(2, AGES_DIALOG_NODE_LINK);
    outer.link_entry_id = kSub;
    outer.links = { 4 };
    a.node(4);
    Node& inner = a.node(10, AGES_DIALOG_NODE_LINK);
    inner.link_entry_id = kSub + 1;
    inner.links = { 11 };
    a.node(11);
    a.option(20);
    a.entry(kTalk, { 1 });
    a.entry(kSub, { 10 });
    a.entry(kSub + 1, { 20 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);
    const ages_dialog_instance h = c.create(1);

    c.start(h, kTalk);
    CHECK(c.choices(h).size() == 1 && c.choices(h)[0].node_id == 20);
    CHECK(line_of(c.choose(h, 0)) == 20);
    CHECK(c.info(h).scope_depth == 2);
    CHECK(line_of(c.choose(h, 0)) == 11); // out of the inner link
    CHECK(c.info(h).scope_depth == 1);
    CHECK(line_of(c.choose(h, 0)) == 4); // then out of the outer one
    CHECK(c.info(h).scope_depth == 0);
    CHECK(ended(c.choose(h, 0)) == AGES_DIALOG_END_COMPLETE);
}

void host_results()
{
    AssetBuilder a;
    a.node(1, AGES_DIALOG_NODE_ACTION).links = { 2 };
    a.node(2);
    a.node(3);
    a.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, a.build()) == AGES_OK);

    const ages_dialog_instance h = c.create(1);
    c.start(h, kTalk);
    c.complete(h, AGES_DIALOG_RESULT_ADVANCE_TO, 99);
    CHECK(c.last == AGES_ERR_NOT_FOUND);
    CHECK(c.info(h).status == AGES_DIALOG_STATUS_WAITING_HOST);
    CHECK(line_of(c.complete(h, AGES_DIALOG_RESULT_ADVANCE_TO, 3)) == 3);
    // complete is refused once the conversation waits for the player.
    c.complete(h, AGES_DIALOG_RESULT_ADVANCE);
    CHECK(c.last == AGES_ERR_STATE); // waiting for a choice, not for the host

    const ages_dialog_instance g = c.create(1);
    c.start(g, kTalk);
    const ages_view v = c.view();
    const ages_dialog_result pause = { AGES_DIALOG_RESULT_PAUSE, 0, 0, 555 };
    CHECK(c.api->complete(c.ctx, g, c.info(g).serial, &pause, &v, &c.count) == AGES_OK);
    const Cmds cmds = c.taken();
    CHECK(line_of(cmds) == 1);
    for (const ages_dialog_cmd& cmd : cmds)
        if (cmd.kind == AGES_DIALOG_CMD_LINE) CHECK(cmd.speaker_id == 7 && cmd.text_id == 555);
    CHECK(c.info(g).status == AGES_DIALOG_STATUS_WAITING_CHOICE);
    CHECK(line_of(c.choose(g, 0)) == 2);
}

bool rejected(const AssetBuilder& a)
{
    Ctx c;
    return c.add_asset(1, a.build()) == AGES_ERR_CORRUPT_DATA;
}

void validation_rules()
{
    AssetBuilder base;
    const uint32_t v = base.var(kGold, 0);
    base.node(1).links = { 2 };
    base.node(2);
    base.entry(kTalk, { 1 });
    Ctx c;
    CHECK(c.add_asset(1, base.build()) == AGES_OK);

    g_quiet = true;
    {
        AssetBuilder a = base;
        a.vars[0].name_id = 0;
        CHECK(rejected(a));
        a = base;
        a.vars[0].type = 3;
        CHECK(rejected(a));
        a = base;
        a.var(kGold);
        CHECK(rejected(a)); // duplicate name
        a = base;
        a.nodes[1].reqs = { { v, 0, 0, AGES_DIALOG_REQ_FAILED_HIDDEN } };
        CHECK(rejected(a));
        a.nodes[1].reqs = { { v, AGES_DIALOG_OP_EQ, 0, AGES_DIALOG_REQ_PASSED } };
        CHECK(rejected(a));
        a = base;
        a.nodes[1].effects = { { 4, v, 0, 0 } };
        CHECK(rejected(a));
        a.nodes[1].effects = { { AGES_DIALOG_EFFECT_SET, v + 1, 0, 0 } };
        CHECK(rejected(a));
        a.nodes[1].effects.assign(AGES_DIALOG_MAX_NODE_EFFECTS + 1, { AGES_DIALOG_EFFECT_ADD, v, 1, 0 });
        CHECK(rejected(a));
        a = base;
        a.nodes[1].choices = { { 1, 0, v + 1, 0 } };
        CHECK(rejected(a));
        a = base;
        a.vars[0].type = AGES_DIALOG_TYPE_F32;
        a.nodes[1].choices = { { 1, 0, v, 0 } };
        CHECK(rejected(a));
        a = base;
        a.nodes[2].kind = 0;
        CHECK(rejected(a));
        a = base;
        a.nodes[2].flags = 2;
        CHECK(rejected(a));
        a = base;
        a.nodes[2].order = 3;
        CHECK(rejected(a));
        a = base;
        a.nodes[2].kind = AGES_DIALOG_NODE_END;
        a.nodes[2].effects = { { AGES_DIALOG_EFFECT_ADD, v, 1, 0 } };
        CHECK(rejected(a));
        a = base;
        a.entry(kTalk, { 2 });
        CHECK(rejected(a));
        a = base;
        a.entry(0, { 2 });
        CHECK(rejected(a));

        // What the builder cannot express: patch the bytes.
        const Bytes good = base.build();
        const size_t node_at = sizeof(ages_dialog_asset_header);
        Bytes b = good;
        const uint32_t zero = 0, far = 100;
        memcpy(&b[node_at], &zero, 4); // node id 0
        CHECK(c.add_asset(1, b) == AGES_ERR_CORRUPT_DATA);
        b = good;
        memcpy(&b[node_at + sizeof(ages_dialog_node_def)], b.data() + node_at, 4); // ids not ascending
        CHECK(c.add_asset(1, b) == AGES_ERR_CORRUPT_DATA);
        b = good;
        memcpy(&b[node_at + 2 * sizeof(ages_dialog_node_def)], &far, 4); // link past the nodes
        CHECK(c.add_asset(1, b) == AGES_ERR_CORRUPT_DATA);
        b = good;
        b[4] = 2; // version
        CHECK(c.add_asset(1, b) == AGES_ERR_VERSION);
    }
    g_quiet = false;
}

void bad_assets()
{
    AssetBuilder a;
    a.node(1);
    a.entry(kTalk, { 1 });
    Ctx c;
    const Bytes good = a.build();
    g_quiet = true;
    Bytes cut = good;
    cut.resize(cut.size() - 4);
    CHECK(c.add_asset(1, cut) == AGES_ERR_CORRUPT_DATA);
    Bytes magic = good;
    magic[0] ^= 1u;
    CHECK(c.add_asset(1, magic) == AGES_ERR_CORRUPT_DATA);
    AssetBuilder link = a;
    link.node(2, AGES_DIALOG_NODE_LINK); // no entry id
    CHECK(c.add_asset(1, link.build()) == AGES_ERR_CORRUPT_DATA);
    AssetBuilder req = a;
    req.nodes[1].reqs = { { 0, AGES_DIALOG_OP_EQ, 0, AGES_DIALOG_REQ_FAILED_HIDDEN } }; // no variables
    CHECK(c.add_asset(1, req.build()) == AGES_ERR_CORRUPT_DATA);
    g_quiet = false;
    CHECK(c.add_asset(1, good) == AGES_OK);
}

} // namespace

int main()
{
    section("dialog linear", linear);
    section("dialog requirements", requirements);
    section("dialog guards", guards);
    section("dialog link and return", link_and_return);
    section("dialog link cycle", link_cycle);
    section("dialog effects", effects);
    section("dialog returns", returns);
    section("dialog repeat choices", repeats);
    section("dialog branch orders", branch_orders);
    section("dialog return current and start", return_current_and_start);
    section("dialog links across assets", links_across_assets);
    section("dialog nested links", nested_links);
    section("dialog host results", host_results);
    section("dialog bad assets", bad_assets);
    section("dialog validation rules", validation_rules);
    CHECK(g_live == 0);
    return g_failures ? 1 : 0;
}
