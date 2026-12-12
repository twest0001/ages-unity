// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What starts and stops abilities besides a direct call: gameplay events, owned
// tags, inputs, auto end timers and cancellation by tags.
#include "abl_rig.hpp"

using namespace abl;

namespace {

constexpr uint64_t kHurtTarget = 10, kHurtSource = 11, kStagger = 12;
constexpr uint64_t kOnHit = 100, kOnAdded = 101, kWhilePresent = 102, kHeld = 103, kTimed = 104;
constexpr uint64_t kCasting = 105, kInterrupt = 106;

const std::vector<const char*> kNames = {
    "Event.Hit",    "Event.Hit.Head", "State.Burning",     "State.Staggered",
    "Ability.Cast", "Ability.Held",   "Ability.Interrupt",
};

uint32_t mana() { return name_id("Mana"); }

void setup(Rig& rig)
{
    rig.reg(schema(kSchema, {attr(mana(), 100)}));
    rig.reg(Effect(kHurtTarget).add(mana(), -10).build());
    rig.reg(Effect(kHurtSource).add(mana(), -20).build());
    rig.reg(Effect(kStagger).lasts(1).grant_tag(tag("State.Staggered")).build());
    rig.reg(Ability(kOnHit)
                .trigger(tag("Event.Hit"), AGES_AB_TRIGGER_GAMEPLAY_EVENT)
                .effect(kHurtTarget, AGES_AB_TARGET_EVENT_TARGET)
                .effect(kHurtSource, AGES_AB_TARGET_EVENT_INSTIGATOR)
                .auto_end(0)
                .build());
    rig.reg(Ability(kOnAdded).trigger(tag("State.Burning"), AGES_AB_TRIGGER_OWNED_TAG_ADDED).build());
    rig.reg(Ability(kWhilePresent).trigger(tag("State.Staggered"), AGES_AB_TRIGGER_OWNED_TAG_PRESENT).build());
    rig.reg(Ability(kHeld).build());
    rig.reg(Ability(kTimed).auto_end(0.5f).build());
    {
        Ability a(kCasting);
        a.asset = {tag("Ability.Cast")};
        rig.reg(a.build());
    }
    {
        Ability a(kInterrupt);
        a.asset = {tag("Ability.Interrupt")};
        a.cancel_with = {tag("Ability.Cast")};
        rig.reg(a.auto_end(0).build());
    }
    rig.link();
}

void loose(Rig& rig, ages_ab_actor a, const char* name, int32_t delta)
{
    const ages_ab_tag_delta d = {a, tag(name), delta};
    CHECK(rig.api->tags_add_loose(rig.ctx, rig.world, &d, 1) == AGES_OK);
}

void test_gameplay_events()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor victim = rig.actor(), attacker = rig.actor();
    rig.grant(victim, kOnHit);

    ages_ab_gameplay_event e;
    memset(&e, 0, sizeof e);
    e.target = victim;
    e.instigator = attacker;
    e.tag = tag("Event.Hit.Head");  // a trigger on the parent tag hears it
    e.magnitude = 7;
    e.user = 42;
    rig.clear_events();
    uint32_t triggered = 0;
    CHECK(rig.api->gameplay_events_send(rig.ctx, rig.world, &e, 1, &triggered) == AGES_OK);
    CHECK(triggered == 1);
    CHECK(rig.value(victim, mana()) == 90 && rig.value(attacker, mana()) == 80);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ACTIVATED) == 1 && rig.count(AGES_AB_EV_ABILITY_ENDED) == 1);
    CHECK(rig.count(AGES_AB_EV_GAMEPLAY_EVENT) == 1);
    for (const ages_ab_event& ev : rig.events) {
        if (ev.kind == AGES_AB_EV_ABILITY_ACTIVATED)
            CHECK(ev.tag == e.tag && ev.f0 == 7 && ev.other.id == attacker.id);
        if (ev.kind == AGES_AB_EV_GAMEPLAY_EVENT)
            CHECK(ev.tag == e.tag && ev.f0 == 7 && ev.user == 42 && ev.other.id == attacker.id);
    }

    // An event nobody listens to is still echoed.
    e.tag = tag("State.Burning");
    rig.clear_events();
    CHECK(rig.api->gameplay_events_send(rig.ctx, rig.world, &e, 1, &triggered) == AGES_OK);
    CHECK(triggered == 0 && rig.count(AGES_AB_EV_GAMEPLAY_EVENT) == 1);
}

void test_tag_triggers()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant added = rig.grant(a, kOnAdded);
    const ages_ab_grant present = rig.grant(a, kWhilePresent);

    loose(rig, a, "State.Burning", 1);
    CHECK(rig.info(added).active_count == 1);
    const ages_ab_cancel_req all = {a, {0}, tag_set({}), tag_set({})};
    CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &all, 1) == AGES_OK);
    // A second stack of the tag is not a new tag.
    loose(rig, a, "State.Burning", 1);
    CHECK(rig.info(added).active_count == 0);
    loose(rig, a, "State.Burning", -2);
    CHECK(rig.info(added).active_count == 0);

    loose(rig, a, "State.Staggered", 1);
    CHECK(rig.info(present).active_count == 1);
    rig.clear_events();
    loose(rig, a, "State.Staggered", -1);
    CHECK(rig.info(present).active_count == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED, 1) == 1);

    // The tag expires inside the frame: the cancel waits for frame_end.
    CHECK(rig.apply(a, kStagger).result == AGES_AB_APPLY_NEW);
    CHECK(rig.info(present).active_count == 1);
    rig.step(0.5f);
    CHECK(rig.info(present).active_count == 1);
    rig.clear_events();
    rig.step(0.6f);
    CHECK(rig.info(present).active_count == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED, 1) == 1);
}

void test_inputs()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant held = rig.grant(a, kHeld, 3);

    auto input = [&](int32_t id, int32_t pressed) {
        const ages_ab_input in = {a, id, pressed};
        rig.clear_events();
        CHECK(rig.api->inputs_send(rig.ctx, rig.world, &in, 1) == AGES_OK);
        rig.drain();
    };
    input(2, 1);
    CHECK(rig.info(held).active_count == 0);
    input(3, 0);  // releasing starts nothing
    CHECK(rig.info(held).active_count == 0);
    input(3, 1);
    CHECK(rig.info(held).active_count == 1);
    CHECK(rig.count(AGES_AB_EV_INPUT) == 0);
    input(3, 0);
    CHECK(rig.count(AGES_AB_EV_INPUT) == 1);
    for (const ages_ab_event& e : rig.events)
        if (e.kind == AGES_AB_EV_INPUT) CHECK(e.i0 == 3 && e.i1 == 0 && e.handle2 == held.id);
    input(3, 1);
    CHECK(rig.count(AGES_AB_EV_INPUT) == 1 && rig.info(held).active_count == 1);
}

void test_auto_end_and_cancel()
{
    Rig rig(kNames);
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const ages_ab_grant timed = rig.grant(a, kTimed);
    CHECK(rig.activate(timed).result == AGES_AB_ACT_OK);
    rig.step(0.25f);
    CHECK(rig.info(timed).active_count == 1);
    rig.clear_events();
    rig.step(0.3f);
    CHECK(rig.info(timed).active_count == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED, 0) == 1);

    const ages_ab_grant casting = rig.grant(a, kCasting);
    const ages_ab_grant other = rig.grant(a, kHeld);
    const ages_ab_grant interrupt = rig.grant(a, kInterrupt);
    CHECK(rig.activate(casting).result == AGES_AB_ACT_OK);
    CHECK(rig.activate(other).result == AGES_AB_ACT_OK);
    rig.clear_events();
    CHECK(rig.activate(interrupt).result == AGES_AB_ACT_OK);
    CHECK(rig.info(casting).active_count == 0 && rig.info(other).active_count == 1);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED, 1) == 1);
}

}  // namespace

int main()
{
    section("ABL-B-2 gameplay event triggers", test_gameplay_events);
    section("ABL-B-2 owned tag triggers", test_tag_triggers);
    section("ABL-B-2 inputs", test_inputs);
    section("ABL-B-2 auto end and cancel by tags", test_auto_end_and_cancel);
    return g_failures ? 1 : 0;
}
