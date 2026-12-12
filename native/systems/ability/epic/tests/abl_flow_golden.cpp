// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/Tests/AbilitySystemComponentTests.cpp (Test_ActivateAbilityFlow, Test_FailedAbilityFlow),
//           Private/Tests/GameplayEffectTests.cpp (Test_GameplayCues_DirectAPI)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "../../tests/abl_rig.hpp"

using namespace abl;

namespace {

constexpr uint64_t kPlainAbility = 100;

// The original grants the base ability class: per actor, locally predicted,
// no cost, no cooldown, no tags, and it neither commits nor ends by itself.
void setup(Rig& rig)
{
    rig.reg(schema(kSchema, {attr(name_id("Health"), 100)}));
    rig.reg(Ability(kPlainAbility).build());
    rig.link();
}

uint32_t grants_of(Rig& rig, ages_ab_actor a, ages_ab_grant* out, uint32_t capacity)
{
    uint32_t n = 0;
    CHECK(rig.api->grants_list(rig.ctx, rig.world, a, out, capacity, &n) == AGES_OK);
    return n;
}

// UE: System.AbilitySystem.AbilitySystemComponent ActivateAbilityFlow
void test_activate_ability_flow()
{
    Rig rig({"Cue.Test"});
    setup(rig);
    const ages_ab_actor source = rig.actor();
    const ages_ab_grant given = rig.grant(source, kPlainAbility);
    ages_ab_grant list[4] = {};
    CHECK(grants_of(rig, source, list, 4) == 1);
    CHECK(list[0].id == given.id && given.id != 0);

    rig.clear_events();
    const ages_ab_activate_result r = rig.activate(given);
    CHECK(r.result == AGES_AB_ACT_OK);
    CHECK(rig.info(given).active_count == 1);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ACTIVATED) == 1);
    CHECK(rig.count(AGES_AB_EV_ABILITY_COMMITTED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_FAILED) == 0);

    ages_ab_cancel_req cancel;
    memset(&cancel, 0, sizeof cancel);
    cancel.actor = source;
    CHECK(rig.api->abilities_cancel(rig.ctx, rig.world, &cancel, 1) == AGES_OK);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED) == 1);
    CHECK(rig.info(given).active_count == 0);
}

// UE: System.AbilitySystem.AbilitySystemComponent FailedAbilityFlow
void test_failed_ability_flow()
{
    Rig rig({"Cue.Test"});
    setup(rig);
    const ages_ab_actor source = rig.actor();
    const ages_ab_grant given = rig.grant(source, kPlainAbility);

    rig.clear_events();
    CHECK(rig.api->activation_inhibit(rig.ctx, rig.world, source, 1) == AGES_OK);
    const ages_ab_activate_result r = rig.activate(given);
    CHECK(r.result == AGES_AB_ACT_FAILED_INHIBITED);
    CHECK(rig.info(given).active_count == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ACTIVATED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_COMMITTED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_ENDED) == 0);
    CHECK(rig.count(AGES_AB_EV_ABILITY_FAILED) == 1);
}

void send_cue(Rig& rig, ages_ab_actor a, uint32_t cue, int32_t op)
{
    ages_ab_cue_send c;
    memset(&c, 0, sizeof c);
    c.actor = a;
    c.instigator = a;
    c.tag = cue;
    c.op = op;
    c.level = 1.0f;
    CHECK(rig.api->cues_send(rig.ctx, rig.world, &c, 1) == AGES_OK);
}

int cue_events(Rig& rig, int32_t cue_event) { return rig.count(AGES_AB_EV_CUE, cue_event); }

// UE: System.AbilitySystem.GameplayEffects Test_GameplayCues_DirectAPI
void test_gameplay_cues_direct_api()
{
    Rig rig({"Cue.Test"}, {"Cue.Test"});
    setup(rig);
    const ages_ab_actor dest = rig.actor();
    const uint32_t cue = tag("Cue.Test");

    // Add: OnActive and WhileActive, and the owner carries the tag.
    rig.clear_events();
    send_cue(rig, dest, cue, AGES_AB_CUE_OP_ADD);
    CHECK(cue_events(rig, AGES_AB_CUE_ON_ACTIVE) == 1);
    CHECK(cue_events(rig, AGES_AB_CUE_WHILE_ACTIVE) == 1);
    CHECK(cue_events(rig, AGES_AB_CUE_EXECUTED) == 0);
    CHECK(rig.tags(dest, cue) == 1);

    // Remove.
    rig.clear_events();
    send_cue(rig, dest, cue, AGES_AB_CUE_OP_REMOVE);
    CHECK(cue_events(rig, AGES_AB_CUE_REMOVED) == 1);
    CHECK(rig.tags(dest, cue) == 0);

    // Execute: one Executed, nothing stays.
    rig.clear_events();
    send_cue(rig, dest, cue, AGES_AB_CUE_OP_EXECUTE);
    CHECK(cue_events(rig, AGES_AB_CUE_ON_ACTIVE) == 0);
    CHECK(cue_events(rig, AGES_AB_CUE_WHILE_ACTIVE) == 0);
    CHECK(cue_events(rig, AGES_AB_CUE_EXECUTED) == 1);
    CHECK(cue_events(rig, AGES_AB_CUE_REMOVED) == 0);
    CHECK(rig.tags(dest, cue) == 0);
}

}  // namespace

int main()
{
    section("ABL-B-1 ActivateAbilityFlow", test_activate_ability_flow);
    section("ABL-B-1 FailedAbilityFlow", test_failed_ability_flow);
    section("ABL-B-1 GameplayCues direct API", test_gameplay_cues_direct_api);
    return g_failures ? 1 : 0;
}
