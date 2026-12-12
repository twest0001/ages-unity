// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Tests/GameplayEffectTests.cpp (Test_InstantDamage, Test_InstantDamageRemap,
//           Test_ManaBuff, Test_AttributeAggregators, Test_PeriodicDamage, Test_StackLimit,
//           Test_StackOverflowNotTriggeredOnFirstApplication, Test_SetByCallerStackingDuration,
//           Test_GameplayCues_GameplayEffectsAPI)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "effect_builder.hpp"

using namespace abt;

namespace {

constexpr uint64_t kSchema = 1, kTags = 2, kRoutes = 3;
constexpr uint64_t kEffect = 100, kOther = 101;

// The original's pair of test pawns with their test attribute set.
struct Fixture : Plugin {
    ages_ab_actor source, dest;

    explicit Fixture(const std::vector<Bytes>& effects)
    {
        const Bytes dictionary = tag_dictionary({"Cue.Test", "Data.Duration"});
        add(wrapped(kTags, AGES_AB_ASSET_TAGS, dictionary));
        add(cue_routes(kRoutes, dictionary, "Cue", {tag_id("Cue.Test")}));
        add(schema(kSchema,
                   {attr("Health", 100.0f), attr("Mana", 50.0f), attr("Damage", 0.0f, AGES_AB_ATTR_META),
                    attr("StackingAttribute1", 0.0f)},
                   {meta_rule("Damage", "Health", -1.0f)}));
        for (const Bytes& e : effects) add(e);
        CHECK(link() == AGES_OK);
        create_world();
        source = actor(kSchema);
        dest = actor(kSchema);
    }
};

void instant_damage()
{
    Fixture f({Effect().mod("Health", AGES_AB_MOD_ADD_BASE, -5.0f).build(kEffect)});
    const float start = f.value(f.dest, "Health");
    CHECK(f.apply(kEffect, f.source, f.dest).result == AGES_AB_APPLY_EXECUTED);
    CHECK(near(f.value(f.dest, "Health"), start - 5.0f));
}

void instant_damage_remap()
{
    Fixture f({Effect().mod("Damage", AGES_AB_MOD_ADD_BASE, 5.0f).build(kEffect)});
    const float start = f.value(f.dest, "Health");
    f.apply(kEffect, f.source, f.dest);
    CHECK(near(f.value(f.dest, "Health"), start - 5.0f));
    CHECK(near(f.value(f.dest, "Damage"), 0.0f));
}

void mana_buff()
{
    Fixture f({Effect().infinite().mod("Mana", AGES_AB_MOD_ADD_BASE, 30.0f).build(kEffect)});
    const float start = f.value(f.dest, "Mana");
    const ages_ab_apply_result r = f.apply(kEffect, f.source, f.dest);
    CHECK(near(f.value(f.dest, "Mana"), start + 30.0f));
    f.remove(r.effect);
    CHECK(near(f.value(f.dest, "Mana"), start));
}

float exec_on_base(float base, int32_t op, float x)  // FAggregator::StaticExecModOnBaseValue
{
    switch (op) {
    case AGES_AB_MOD_OVERRIDE: return x;
    case AGES_AB_MOD_ADD_BASE:
    case AGES_AB_MOD_ADD_FINAL: return base + x;
    case AGES_AB_MOD_DIV_ADDITIVE: return base / x;
    default: return base * x;
    }
}

void attribute_aggregators()
{
    const float x = 2.0f;
    const int32_t ops[] = {AGES_AB_MOD_ADD_BASE,     AGES_AB_MOD_MUL_ADDITIVE, AGES_AB_MOD_DIV_ADDITIVE,
                           AGES_AB_MOD_MUL_COMPOUND, AGES_AB_MOD_ADD_FINAL,    AGES_AB_MOD_OVERRIDE};
    std::vector<Bytes> effects;
    for (uint32_t i = 0; i < 6; ++i) effects.push_back(Effect().infinite().mod("Mana", ops[i], x).build(kEffect + i));
    Fixture f(effects);
    float base = 0.0f;
    f.value(f.dest, "Mana", &base);
    const float base_value = base;
    ages_ab_effect handles[5];
    for (uint32_t i = 0; i < 6; ++i) {
        const float previous = f.value(f.dest, "Mana");
        const ages_ab_apply_result r = f.apply(kEffect + i, f.source, f.dest);
        CHECK(near(f.value(f.dest, "Mana"), exec_on_base(previous, ops[i], x)));
        if (ops[i] == AGES_AB_MOD_OVERRIDE) f.remove(r.effect);
        else handles[i] = r.effect;
    }
    f.value(f.dest, "Mana", &base);
    CHECK(near(base, base_value));

    ages_ab_effect second[4];
    const uint32_t again[] = {0, 1, 3, 4};  // add, multiply, compound, add final
    for (uint32_t i = 0; i < 4; ++i) second[i] = f.apply(kEffect + again[i], f.source, f.dest).effect;
    const float expected =
        ((base_value + x + x) * (1.0f + (x - 1.0f) + (x - 1.0f)) / (1.0f + (x - 1.0f)) * (x * x)) + x + x;
    CHECK(near(f.value(f.dest, "Mana"), expected));
    for (int i = 3; i >= 0; --i) f.remove(second[i]);
    for (int i = 4; i >= 0; --i) f.remove(handles[i]);
    CHECK(near(f.value(f.dest, "Mana"), base_value));
}

void periodic_damage()
{
    Fixture f({Effect().lasts(10.0f).period(1.0f, true).mod("Health", AGES_AB_MOD_ADD_BASE, -5.0f).build(kEffect)});
    const float start = f.value(f.dest, "Health");
    f.apply(kEffect, f.source, f.dest);
    int executions = 0;
    f.tick(1e-8f);
    ++executions;
    CHECK(near(f.value(f.dest, "Health"), start - 5.0f * executions));
    f.tick(0.1f);
    for (int i = 0; i < 10; ++i) {
        f.tick(1.0f);
        ++executions;
        CHECK(near(f.value(f.dest, "Health"), start - 5.0f * executions));
    }
    f.tick(1.0f);
    CHECK(near(f.value(f.dest, "Health"), start - 5.0f * executions));
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kEffect, 1) == 11);
    CHECK(f.count(AGES_AB_EV_EFFECT_REMOVED, kEffect) == 1);
}

// Not in the original: a 10 s frame runs at most 8 periods and keeps the phase.
void period_catch_up()
{
    Fixture f({Effect().infinite().period(1.0f, false).mod("Health", AGES_AB_MOD_ADD_BASE, -1.0f).build(kEffect)});
    f.apply(kEffect, f.source, f.dest);
    f.step(10.0f);
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kEffect, 1) == 8);
    f.step(0.9f);
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kEffect, 1) == 8);
    f.step(0.1f);
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kEffect, 1) == 9);
}

void stack_limit()
{
    Fixture f({Effect()
                   .lasts(10.0f)
                   .stacks(AGES_AB_STACK_BY_TARGET, 2)
                   .mod("StackingAttribute1", AGES_AB_MOD_ADD_BASE, 5.0f)
                   .build(kEffect)});
    for (int i = 0; i <= 2; ++i) f.apply(kEffect, f.source, f.dest);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 10.0f));
}

void stack_overflow()
{
    Effect stacking;
    stacking.lasts(10.0f).stacks(AGES_AB_STACK_BY_TARGET, 3).mod("StackingAttribute1", AGES_AB_MOD_ADD_BASE, 5.0f);
    stacking.overflow = {kOther};
    stacking.def.flags |= AGES_AB_EFF_DENY_OVERFLOW_APPLICATION | AGES_AB_EFF_CLEAR_STACK_ON_OVERFLOW;
    Fixture f({stacking.build(kEffect), Effect().build(kOther)});

    f.apply(kEffect, f.source, f.dest);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 5.0f));
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kOther) == 0);
    f.apply(kEffect, f.source, f.dest);
    f.apply(kEffect, f.source, f.dest);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 15.0f));
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kOther) == 0);
    CHECK(f.apply(kEffect, f.source, f.dest).result == AGES_AB_APPLY_BLOCKED_OVERFLOW);
    CHECK(f.count(AGES_AB_EV_EFFECT_EXECUTED, kOther) == 1);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 0.0f));
}

void set_by_caller_stacking_duration()
{
    Fixture f({Effect()
                   .lasts_set_by_caller("Data.Duration")
                   .stacks(AGES_AB_STACK_BY_TARGET, 2, AGES_AB_STACK_DURATION_NEVER_REFRESH,
                           AGES_AB_STACK_EXPIRE_REMOVE_ONE_AND_REFRESH)
                   .mod("StackingAttribute1", AGES_AB_MOD_ADD_BASE, 5.0f)
                   .build(kEffect)});
    ages_ab_effect_spec spec = f.spec(kEffect, f.source, f.dest);
    spec.sbc_count = 1;
    spec.sbc_tags[0] = tag_id("Data.Duration");
    spec.sbc_values[0] = 10.0f;
    f.apply(spec);
    f.tick(5.0f);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 5.0f));
    f.apply(spec);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 10.0f));
    f.tick(5.1f);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 5.0f));
    f.tick(9.8f);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 5.0f));
    f.tick(0.2f);
    CHECK(near(f.value(f.dest, "StackingAttribute1"), 0.0f));
}

struct CueCalls {
    int on_active, while_active, executed, removed;
};
CueCalls cue_calls(const Plugin& p)
{
    return {p.count(AGES_AB_EV_CUE, 0, AGES_AB_CUE_ON_ACTIVE), p.count(AGES_AB_EV_CUE, 0, AGES_AB_CUE_WHILE_ACTIVE),
            p.count(AGES_AB_EV_CUE, 0, AGES_AB_CUE_EXECUTED), p.count(AGES_AB_EV_CUE, 0, AGES_AB_CUE_REMOVED)};
}

void gameplay_cues_effects_api()
{
    for (const int32_t policy : {AGES_AB_DURATION_INFINITE, AGES_AB_DURATION_HAS, AGES_AB_DURATION_INSTANT}) {
        Effect cued;
        cued.cue("Cue.Test").stacks(AGES_AB_STACK_BY_TARGET, 5);
        cued.def.stack_period_policy = AGES_AB_STACK_PERIOD_NEVER_RESET;
        if (policy == AGES_AB_DURATION_INFINITE) cued.infinite();
        else if (policy == AGES_AB_DURATION_HAS) cued.lasts(5.0f);
        const bool instant = policy == AGES_AB_DURATION_INSTANT;
        const Bytes blob = cued.build(kEffect);
        {  // one application
            Fixture f({blob});
            const ages_ab_apply_result r = f.apply(kEffect, f.source, f.dest);
            CueCalls c = cue_calls(f);
            CHECK(c.on_active == (instant ? 0 : 1) && c.while_active == c.on_active);
            CHECK(c.executed == (instant ? 1 : 0) && c.removed == 0);
            CHECK(f.tag_count(f.dest, "Cue.Test") == (instant ? 0 : 1));
            if (!instant) f.remove(r.effect);
            CHECK(cue_calls(f).removed == (instant ? 0 : 1));
            CHECK(f.tag_count(f.dest, "Cue.Test") == 0);
            for (const ages_ab_event& e : f.seen)
                if (e.kind == AGES_AB_EV_CUE) CHECK(e.i1 == 0 && e.tag == tag_id("Cue.Test"));
        }
        {  // a full stack, removed one at a time
            Fixture f({blob});
            const ages_ab_apply_result r = f.apply(kEffect, f.source, f.dest);
            for (int i = 1; i < 5; ++i) f.apply(kEffect, f.source, f.dest);
            CueCalls c = cue_calls(f);
            CHECK(c.on_active == (instant ? 0 : 5) && c.while_active == c.on_active);
            CHECK(c.executed == (instant ? 5 : 0) && c.removed == 0);
            CHECK(f.tag_count(f.dest, "Cue.Test") == (instant ? 0 : 1));
            if (!instant)
                for (int i = 0; i < 5; ++i) {
                    CHECK(f.tag_count(f.dest, "Cue.Test") == 1);
                    f.remove(r.effect, 1);
                }
            CHECK(cue_calls(f).removed == (instant ? 0 : 1));
            CHECK(f.tag_count(f.dest, "Cue.Test") == 0);
        }
    }
}

}  // namespace

int main()
{
    test::section("ABL-A-1 Test_InstantDamage", instant_damage);
    test::section("ABL-A-1 Test_InstantDamageRemap", instant_damage_remap);
    test::section("ABL-A-1 Test_ManaBuff", mana_buff);
    test::section("ABL-A-1 Test_AttributeAggregators", attribute_aggregators);
    test::section("ABL-A-1 Test_StackLimit", stack_limit);
    test::section("ABL-A-1 Test_StackOverflowNotTriggeredOnFirstApplication", stack_overflow);
    test::section("ABL-A-1 Test_SetByCallerStackingDuration", set_by_caller_stacking_duration);
    test::section("ABL-A-1 Test_GameplayCues (effects API)", gameplay_cues_effects_api);
    test::section("ABL-A-2 Test_PeriodicDamage, 11 executions", periodic_damage);
    test::section("ABL-A-2 period catch-up cap keeps phase", period_catch_up);
    test::section("ABL-A-1 no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
