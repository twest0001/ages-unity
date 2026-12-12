// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cue counting, handler routing and the counting shared with effect cues.
#include "abl_rig.hpp"

using namespace abl;

namespace {

constexpr uint64_t kBurning = 10;

const std::vector<const char*> kNames = {
    "Cue.Fire", "Cue.Fire.Big", "Cue.Fire.Big.Huge", "Cue.Fire.Small", "Cue.Ice", "Other.Thing",
};

void setup(Rig& rig)
{
    rig.reg(schema(kSchema, {attr(name_id("Health"), 100)}));
    rig.reg(Effect(kBurning).infinite().cue(tag("Cue.Fire")).build());
    rig.link();
}

ages_ab_cue_send make(ages_ab_actor a, const char* name, int32_t op)
{
    ages_ab_cue_send c;
    memset(&c, 0, sizeof c);
    c.actor = a;
    c.instigator = a;
    c.causer = 9;
    c.tag = tag(name);
    c.op = op;
    c.raw_magnitude = 3;
    c.normalized_magnitude = 0.5f;
    c.level = 2;
    return c;
}

void send(Rig& rig, ages_ab_actor a, const char* name, int32_t op)
{
    const ages_ab_cue_send c = make(a, name, op);
    rig.clear_events();
    CHECK(rig.api->cues_send(rig.ctx, rig.world, &c, 1) == AGES_OK);
    rig.drain();
}

void test_counting()
{
    Rig rig(kNames, {"Cue.Fire", "Cue.Fire.Big"});
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const uint32_t fire = tag("Cue.Fire");

    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_ADD);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_ON_ACTIVE) == 1);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_WHILE_ACTIVE) == 1);
    for (const ages_ab_event& e : rig.events)
        if (e.kind == AGES_AB_EV_CUE)
            CHECK(e.tag == fire && e.user == 9 && e.f0 == 3 && e.f1 == 0.5f && e.f2 == 2 && e.other.id == a.id);

    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_ADD);
    CHECK(rig.count(AGES_AB_EV_CUE) == 0 && rig.tags(a, fire) == 2);
    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_REMOVE);
    CHECK(rig.count(AGES_AB_EV_CUE) == 0 && rig.tags(a, fire) == 1);
    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_REMOVE);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_REMOVED) == 1 && rig.tags(a, fire) == 0);
    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_REMOVE);
    CHECK(rig.count(AGES_AB_EV_CUE) == 0 && rig.tags(a, fire) == 0);
}

void test_shared_with_effects()
{
    Rig rig(kNames, {"Cue.Fire"});
    setup(rig);
    const ages_ab_actor a = rig.actor();
    const uint32_t fire = tag("Cue.Fire");

    rig.clear_events();
    const ages_ab_apply_result applied = rig.apply(a, kBurning);
    CHECK(applied.result == AGES_AB_APPLY_NEW);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_ON_ACTIVE) == 1 && rig.tags(a, fire) == 1);

    // A direct add on top of the effect's cue is only counted.
    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_ADD);
    CHECK(rig.count(AGES_AB_EV_CUE) == 0 && rig.tags(a, fire) == 2);

    rig.clear_events();
    const ages_ab_effect_remove rm = {applied.effect, -1, 0};
    CHECK(rig.api->effects_remove(rig.ctx, rig.world, &rm, 1) == AGES_OK);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_REMOVED) == 0 && rig.tags(a, fire) == 1);
    send(rig, a, "Cue.Fire", AGES_AB_CUE_OP_REMOVE);
    CHECK(rig.count(AGES_AB_EV_CUE, AGES_AB_CUE_REMOVED) == 1 && rig.tags(a, fire) == 0);
}

void test_routes()
{
    Rig rig(kNames, {"Cue.Fire", "Cue.Fire.Big"});
    setup(rig);
    const ages_ab_actor a = rig.actor();

    auto handler = [&](const char* name) {
        send(rig, a, name, AGES_AB_CUE_OP_EXECUTE);
        int found = -100;
        for (const ages_ab_event& e : rig.events)
            if (e.kind == AGES_AB_EV_CUE) {
                CHECK(e.i0 == AGES_AB_CUE_EXECUTED && e.tag == tag(name));
                found = e.i1;
            }
        return found;
    };
    CHECK(handler("Cue.Fire") == 0);
    CHECK(handler("Cue.Fire.Small") == 0);      // nearest parent
    CHECK(handler("Cue.Fire.Big") == 1);
    CHECK(handler("Cue.Fire.Big.Huge") == 1);
    CHECK(handler("Cue.Ice") == -1);            // no handler up to the root
    CHECK(handler("Other.Thing") == -1);        // outside the cue root
    CHECK(rig.tags(a, tag("Cue.Fire")) == 0);
}

}  // namespace

int main()
{
    section("ABL-B-1 cue counting", test_counting);
    section("ABL-B-1 cue counting shared with effects", test_shared_with_effects);
    section("ABL-B-1 cue handler routes", test_routes);
    return g_failures ? 1 : 0;
}
