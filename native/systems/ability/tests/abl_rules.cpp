// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Activation rules: every CanActivate failure and its fail tag, the order of
// the checks, instancing, activation by tags, commit and grant lifetimes.
#include "abl_rig.hpp"

using namespace abl;

namespace {

constexpr uint64_t kCost = 10, kCooldown = 11, kDrain = 12;
constexpr uint64_t kGiveCancel = 13, kGiveOnEnd = 14, kGiveKeep = 15;
constexpr uint64_t kPlain = 100, kPriced = 101, kBlocker = 102, kTagged = 103, kEvent = 104;
constexpr uint64_t kRetrigger = 105, kPerExecution = 106, kPassive = 107, kManual = 108;
constexpr uint64_t kFireBolt = 109, kFireWall = 110, kIce = 111;

const std::vector<const char*> kNames = {
    "Ability.A",   "Ability.Blocked", "Ability.Fire.Bolt", "Ability.Fire.Wall", "Ability.Ice",
    "Block.A",     "Debuff.Stun",     "Need.A",            "Need.B",            "Owned.Active",
    "Cooldown.A",  "Src.Bad",         "Src.Need",          "Tgt.Bad",           "Tgt.Need",
    "Event.Go",
};

uint32_t mana() { return name_id("Mana"); }

void setup(Rig& rig)
{
    rig.reg(schema(kSchema, {attr(mana(), 100)}));
    rig.reg(Effect(kCost).add(mana(), -30).build());
    rig.reg(Effect(kDrain).add(mana(), -80).build());
    rig.reg(Effect(kCooldown).lasts(5).grant_tag(tag("Cooldown.A")).build());
    rig.reg(Effect(kGiveCancel).infinite().grant_ability(kPlain, AGES_AB_GRANTED_ABILITY_CANCEL_IMMEDIATELY).build());
    rig.reg(Effect(kGiveOnEnd).infinite().grant_ability(kPlain, AGES_AB_GRANTED_ABILITY_REMOVE_ON_END).build());
    rig.reg(Effect(kGiveKeep).infinite().grant_ability(kPlain, AGES_AB_GRANTED_ABILITY_DO_NOTHING).build());

    rig.reg(Ability(kPlain).build());
    rig.reg(Ability(kPriced).cost(kCost).cooldown(kCooldown).build());
    {
        Ability a(kBlocker);
        a.block_with = {tag("Ability.Blocked")};
        a.owned = {tag("Owned.Active")};
        rig.reg(a.build());
    }
    {
        Ability a(kTagged);
        a.cost(kCost).cooldown(kCooldown);
        a.asset = {tag("Ability.Blocked")};
        a.required = {tag("Need.A"), tag("Need.B")};
        a.blocked = {tag("Block.A"), tag("Debuff")};
        rig.reg(a.build());
    }
    {
        Ability a(kEvent);
        a.trigger(tag("Event.Go"), AGES_AB_TRIGGER_GAMEPLAY_EVENT);
        a.blocked = {tag("Block.A")};
        a.required = {tag("Need.A")};
        a.source_blocked = {tag("Src.Bad")};
        a.source_required = {tag("Src.Need")};
        a.target_blocked = {tag("Tgt.Bad")};
        a.target_required = {tag("Tgt.Need")};
        rig.reg(a.build());
    }
    rig.reg(Ability(kRetrigger).flags(AGES_AB_ABL_RETRIGGER).build());
    rig.reg(Ability(kPerExecution).per_execution().build());
    rig.reg(Ability(kPassive).flags(AGES_AB_ABL_ACTIVATE_ON_GRANTED).build());
    rig.reg(Ability(kManual).cost(kCost).cooldown(kCooldown).build());
    {
        Ability a(kFireBolt);
        a.asset = {tag("Ability.Fire.Bolt")};
        rig.reg(a.build());
    }
    {
        Ability a(kFireWall);
        a.asset = {tag("Ability.Fire.Wall")};
        a.blocked = {tag("Block.A")};
        rig.reg(a.build());
    }
    {
        Ability a(kIce);
        a.asset = {tag("Ability.Ice")};
        rig.reg(a.build());
    }
    rig.link();
}

void loose(Rig& rig, ages_ab_actor a, const char* name, int32_t delta = 1)
{
    const ages_ab_tag_delta d = {a, tag(name), delta};
    CHECK(rig.api->tags_add_loose(rig.ctx, rig.world, &d, 1) == AGES_OK);
}

void inhibit(Rig& rig, ages_ab_actor a, int32_t on)
{
    CHECK(rig.api->activation_inhibit(rig.ctx, rig.world, a, on) == AGES_OK);
}

// can_activate and try_activate must give the same answer, and a refusal is
// reported by one ABILITY_FAILED event.
void expect(Rig& rig, ages_ab_grant g, int32_t code, uint32_t fail_tag, const char* what)
{
    const int before = g_failures;
    const ages_ab_can_activate can = rig.can(g);
    CHECK(can.result == code);
    CHECK(can.fail_tag == fail_tag);
    rig.clear_events();
    const ages_ab_activate_result r = rig.activate(g);
    CHECK(r.result == code);
    CHECK(r.fail_tag == fail_tag);
    CHECK(r.activated_count == 0 && r.activation.id == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ACTIVATED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_FAILED, code) == 1);
    for (const ages_ab_event& e : rig.events)
        if (e.kind == AGES_AB_EV_ABILITY_FAILED) CHECK(e.tag == fail_tag && e.handle2 == g.id);
    if (g_failures != before) printf("  in case: %s\n", what);
}

void test_table()
{
    Rig rig(kNames);
    setup(rig);

    // 1 role, then 2 inhibition.
    const ages_ab_actor proxy = rig.actor({}, AGES_AB_ROLE_SIMULATED);
    const ages_ab_grant pg = rig.grant(proxy, kPlain);
    inhibit(rig, proxy, 1);
    CHECK(rig.can(pg).result == AGES_AB_ACT_FAILED_NET_POLICY);
    CHECK(rig.activate(pg).result == AGES_AB_ACT_FAILED_NET_POLICY);

    const ages_ab_actor a = rig.actor();
    const ages_ab_grant g = rig.grant(a, kTagged);

    // 5 tags alone: first missing required tag, in definition order.
    expect(rig, g, AGES_AB_ACT_FAILED_TAGS, tag("Need.A"), "required A");
    loose(rig, a, "Need.A");
    expect(rig, g, AGES_AB_ACT_FAILED_TAGS, tag("Need.B"), "required B");

    // Blocked before required.
    loose(rig, a, "Block.A");
    expect(rig, g, AGES_AB_ACT_FAILED_TAGS, tag("Block.A"), "blocked before required");
    loose(rig, a, "Block.A", -1);
    // A parent in the blocked list matches a child; the child is reported.
    loose(rig, a, "Debuff.Stun");
    expect(rig, g, AGES_AB_ACT_FAILED_TAGS, tag("Debuff.Stun"), "blocked by parent");

    // The ability's own tags blocked by another ability, before ActivationBlocked.
    const ages_ab_grant blocker = rig.grant(a, kBlocker);
    CHECK(rig.activate(blocker).result == AGES_AB_ACT_OK);
    CHECK(rig.tags(a, tag("Owned.Active")) == 1);
    expect(rig, g, AGES_AB_ACT_FAILED_TAGS, tag("Ability.Blocked"), "own tags blocked first");

    // 4 cost before 5 tags.
    CHECK(rig.apply(a, kDrain).result == AGES_AB_APPLY_EXECUTED);
    expect(rig, g, AGES_AB_ACT_FAILED_COST, AGES_TAG_NONE, "cost before tags");

    // 3 cooldown before 4 cost.
    CHECK(rig.apply(a, kCooldown).result == AGES_AB_APPLY_NEW);
    expect(rig, g, AGES_AB_ACT_FAILED_COOLDOWN, tag("Cooldown.A"), "cooldown before cost");
    ages_ab_can_activate can = rig.can(g);
    CHECK(can.cooldown_remaining == 5.0f && can.cooldown_duration == 5.0f);
    rig.step(1.0f);
    can = rig.can(g);
    CHECK(can.cooldown_remaining == 4.0f && can.cooldown_duration == 5.0f);

    // 2 inhibition before 3 cooldown.
    inhibit(rig, a, 1);
    expect(rig, g, AGES_AB_ACT_FAILED_INHIBITED, AGES_TAG_NONE, "inhibited before cooldown");
    inhibit(rig, a, 0);

    // Everything cleared: it activates.
    rig.step(4.5f);
    CHECK(rig.can(g).cooldown_remaining == 0.0f);
    const ages_ab_cancel_req all = {a, {0}, tag_set({}), tag_set({})};
    CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &all, 1) == AGES_OK);
    CHECK(rig.tags(a, tag("Owned.Active")) == 0);
    loose(rig, a, "Debuff.Stun", -1);
    loose(rig, a, "Need.B");
    const ages_ab_attr_write refill = {a, mana(), 100};
    CHECK(rig.api->attributes_set_base(rig.ctx, rig.world, &refill, 1) == AGES_OK);
    CHECK(rig.can(g).result == AGES_AB_ACT_OK);
    CHECK(rig.activate(g).result == AGES_AB_ACT_OK);

    // Tags are checked before "already active".
    CHECK(rig.can(g).result == AGES_AB_ACT_FAILED_COOLDOWN || rig.can(g).result == AGES_AB_ACT_FAILED_ACTIVE);
    loose(rig, a, "Block.A");
    CHECK(rig.can(g).result == AGES_AB_ACT_FAILED_TAGS && rig.can(g).fail_tag == tag("Block.A"));
}

// Source and target tags come with a triggering event; same order inside tags.
void test_event_tags()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    rig.grant(a, kEvent);

    auto send = [&](std::initializer_list<uint32_t> source, std::initializer_list<uint32_t> target) {
        ages_ab_gameplay_event e;
        memset(&e, 0, sizeof e);
        e.target = a;
        e.instigator = a;
        e.tag = tag("Event.Go");
        e.instigator_tags = tag_set(source);
        e.target_tags = tag_set(target);
        rig.clear_events();
        uint32_t triggered = 0;
        CHECK(rig.api->gameplay_events_send(rig.ctx, rig.world, &e, 1, &triggered) == AGES_OK);
        rig.drain();
        for (const ages_ab_event& ev : rig.events)
            if (ev.kind == AGES_AB_EV_ABILITY_FAILED) {
                CHECK(ev.i0 == AGES_AB_ACT_FAILED_TAGS && triggered == 0);
                return ev.tag;
            }
        CHECK(triggered == 1);
        return uint32_t(AGES_TAG_NONE);
    };

    loose(rig, a, "Block.A");
    CHECK(send({tag("Src.Bad")}, {tag("Tgt.Bad")}) == tag("Block.A"));
    loose(rig, a, "Block.A", -1);
    CHECK(send({tag("Src.Bad")}, {tag("Tgt.Bad")}) == tag("Src.Bad"));
    CHECK(send({}, {tag("Tgt.Bad")}) == tag("Tgt.Bad"));
    CHECK(send({}, {}) == tag("Need.A"));
    loose(rig, a, "Need.A");
    CHECK(send({}, {}) == tag("Src.Need"));
    CHECK(send({tag("Src.Need")}, {}) == tag("Tgt.Need"));
    CHECK(send({tag("Src.Need")}, {tag("Tgt.Need")}) == AGES_TAG_NONE);
}

void test_instancing()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant plain = rig.grant(a, kPlain);
    const ages_ab_grant again = rig.grant(a, kRetrigger);
    const ages_ab_grant many = rig.grant(a, kPerExecution);

    // Per actor: a second activation is refused without a failure event.
    CHECK(rig.activate(plain).result == AGES_AB_ACT_OK);
    rig.clear_events();
    CHECK(rig.activate(plain).result == AGES_AB_ACT_FAILED_ACTIVE);
    CHECK(rig.can(plain).result == AGES_AB_ACT_FAILED_ACTIVE);
    CHECK(rig.count(AGES_AB_EV_ABILITY_FAILED) == 0);
    CHECK(rig.info(plain).active_count == 1);

    // Retrigger: the running one ends normally and a new one starts.
    const ages_ab_activate_result first = rig.activate(again);
    rig.clear_events();
    const ages_ab_activate_result second = rig.activate(again);
    CHECK(second.result == AGES_AB_ACT_OK && second.activation.id != first.activation.id);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED, 0) == 1);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ACTIVATED) == 1);
    CHECK(rig.info(again).active_count == 1);

    // Per execution: any number side by side.
    ages_ab_activation acts[3];
    for (ages_ab_activation& act : acts) act = rig.activate(many).activation;
    CHECK(acts[0].id != acts[1].id && acts[1].id != acts[2].id);
    CHECK(rig.info(many).active_count == 3);
    CHECK(rig.api->abilities_end(rig.ctx, rig.world, &acts[1], 1, 0) == AGES_OK);
    CHECK(rig.info(many).active_count == 2);
    ages_ab_activation_info info = {};
    info.size = sizeof info;
    CHECK(rig.api->activation_info(rig.ctx, rig.world, acts[1], &info) < 0);
    CHECK(rig.api->activation_info(rig.ctx, rig.world, acts[2], &info) == AGES_OK);
    CHECK(info.grant.id == many.id && info.def == kPerExecution);
}

void test_by_tags()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant bolt = rig.grant(a, kFireBolt);
    const ages_ab_grant ice = rig.grant(a, kIce);
    const ages_ab_grant wall = rig.grant(a, kFireWall);
    const ages_ab_grant dynamic = rig.grant(a, kPlain, -1, 0, {tag("Ability.Fire.Bolt")});

    ages_ab_activate_req q;
    memset(&q, 0, sizeof q);
    q.mode = AGES_AB_ACTIVATE_BY_TAGS;
    q.actor = a;
    q.tags = tag_set({tag("Ability.Fire")});
    ages_ab_activate_result r = {};
    CHECK(rig.api->abilities_try_activate(rig.ctx, rig.world, &q, 1, &r) == AGES_OK);
    CHECK(r.result == AGES_AB_ACT_OK && r.activated_count == 3);
    CHECK(rig.info(bolt).active_count == 1 && rig.info(wall).active_count == 1);
    CHECK(rig.info(dynamic).active_count == 1 && rig.info(ice).active_count == 0);

    // A grant whose tag requirements fail is left out.
    const ages_ab_cancel_req all = {a, {0}, tag_set({}), tag_set({})};
    CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &all, 1) == AGES_OK);
    loose(rig, a, "Block.A");
    CHECK(rig.api->abilities_try_activate(rig.ctx, rig.world, &q, 1, &r) == AGES_OK);
    CHECK(r.activated_count == 2 && rig.info(wall).active_count == 0);

    // All left out: the first blocking tag is reported.
    q.tags = tag_set({tag("Ability.Fire.Wall")});
    CHECK(rig.api->abilities_try_activate(rig.ctx, rig.world, &q, 1, &r) == AGES_OK);
    CHECK(r.result == AGES_AB_ACT_FAILED_TAGS && r.fail_tag == tag("Block.A") && r.activated_count == 0);
}

void test_commit()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant g = rig.grant(a, kManual);
    const ages_ab_activation act = rig.activate(g).activation;
    int32_t result = -99;

    rig.clear_events();
    CHECK(rig.api->abilities_commit(rig.ctx, rig.world, &act, 1, AGES_AB_COMMIT_CHECK_ONLY, &result) == AGES_OK);
    CHECK(result == AGES_AB_ACT_OK && rig.value(a, mana()) == 100 && rig.tags(a, tag("Cooldown.A")) == 0);

    CHECK(rig.api->abilities_commit(rig.ctx, rig.world, &act, 1, AGES_AB_COMMIT_ALL, &result) == AGES_OK);
    CHECK(result == AGES_AB_ACT_OK && rig.value(a, mana()) == 70 && rig.tags(a, tag("Cooldown.A")) == 1);
    CHECK(rig.count(AGES_AB_EV_ABILITY_COMMITTED, AGES_AB_COMMIT_ALL) == 1);

    // Cooldown is checked before cost.
    CHECK(rig.apply(a, kDrain).result == AGES_AB_APPLY_EXECUTED);
    CHECK(rig.api->abilities_commit(rig.ctx, rig.world, &act, 1, AGES_AB_COMMIT_ALL, &result) == AGES_OK);
    CHECK(result == AGES_AB_ACT_FAILED_COOLDOWN);
    CHECK(rig.api->abilities_commit(rig.ctx, rig.world, &act, 1, AGES_AB_COMMIT_COST, &result) == AGES_OK);
    CHECK(result == AGES_AB_ACT_FAILED_COST);
}

uint32_t grant_count(Rig& rig, ages_ab_actor a)
{
    uint32_t n = 0;
    // Count only: too small unless there is nothing to list.
    const ages_result r = rig.api->grants_list(rig.ctx, rig.world, a, nullptr, 0, &n);
    CHECK(r == (n ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK));
    return n;
}

void test_grants()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();

    // Activate once: gone when it ends.
    rig.clear_events();
    const ages_ab_grant once = rig.grant(a, kPlain, -1, AGES_AB_GRANT_ACTIVATE_ONCE);
    CHECK(rig.info(once).active_count == 1);
    CHECK(rig.info(once).flags & AGES_AB_GRANT_PENDING_REMOVE);
    const ages_ab_cancel_req all = {a, {0}, tag_set({}), tag_set({})};
    CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &all, 1) == AGES_OK);
    CHECK(!rig.has(once));
    CHECK(rig.count(AGES_AB_EV_ABILITY_GRANTED) == 1 && rig.count(AGES_AB_EV_ABILITY_REMOVED) == 1);

    // Passive: running as soon as it is granted; removal cancels it.
    const ages_ab_grant passive = rig.grant(a, kPassive);
    CHECK(rig.info(passive).active_count == 1);
    rig.clear_events();
    CHECK(rig.api->abilities_remove(rig.ctx, rig.world, &passive, 1, 0) == AGES_OK);
    CHECK(!rig.has(passive) && rig.count(AGES_AB_EV_ABILITY_ENDED, 1) == 1);

    // Remove on end: refuses new activations, goes when the live one ends.
    const ages_ab_grant g = rig.grant(a, kPerExecution);
    const ages_ab_activation act = rig.activate(g).activation;
    CHECK(rig.api->abilities_remove(rig.ctx, rig.world, &g, 1, AGES_AB_REMOVE_ON_END) == AGES_OK);
    CHECK(rig.has(g) && rig.activate(g).result == AGES_AB_ACT_FAILED_INVALID);
    CHECK(rig.api->abilities_end(rig.ctx, rig.world, &act, 1, 0) == AGES_OK);
    CHECK(!rig.has(g) && grant_count(rig, a) == 0);

    CHECK(rig.api->ability_set_level(rig.ctx, rig.world, rig.grant(a, kPlain), 3.0f) == AGES_OK);
    ages_ab_grant list[4];
    uint32_t n = 0;
    CHECK(rig.api->grants_list(rig.ctx, rig.world, a, list, 4, &n) == AGES_OK);
    CHECK(n == 1 && rig.info(list[0]).level == 3.0f);

    // Granted by effects, one removal policy each.
    const uint64_t effects[3] = {kGiveCancel, kGiveOnEnd, kGiveKeep};
    for (int policy = 0; policy < 3; ++policy) {
        const ages_ab_actor b = rig.actor();
        const ages_ab_apply_result applied = rig.apply(b, effects[policy]);
        CHECK(grant_count(rig, b) == 1);
        CHECK(rig.api->grants_list(rig.ctx, rig.world, b, list, 1, &n) == AGES_OK);
        const ages_ab_grant given = list[0];
        CHECK(rig.activate(given).result == AGES_AB_ACT_OK);
        const ages_ab_effect_remove rm = {applied.effect, -1, 0};
        CHECK(rig.api->effects_remove(rig.ctx, rig.world, &rm, 1) == AGES_OK);
        if (policy == AGES_AB_GRANTED_ABILITY_CANCEL_IMMEDIATELY) {
            CHECK(!rig.has(given));
        } else if (policy == AGES_AB_GRANTED_ABILITY_REMOVE_ON_END) {
            CHECK(rig.has(given) && rig.info(given).active_count == 1);
            const ages_ab_cancel_req rest = {b, {0}, tag_set({}), tag_set({})};
            CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &rest, 1) == AGES_OK);
            CHECK(!rig.has(given));
        } else {
            CHECK(rig.has(given) && rig.info(given).active_count == 1);
        }
    }
}

}  // namespace

int main()
{
    section("ABL-B-2 CanActivate table and order", test_table);
    section("ABL-B-2 event source and target tags", test_event_tags);
    section("ABL-B-2 instancing and retrigger", test_instancing);
    section("ABL-B-2 activation by tags", test_by_tags);
    section("ABL-B-2 commit", test_commit);
    section("ABL-B-2 grant lifetimes", test_grants);
    return g_failures ? 1 : 0;
}
