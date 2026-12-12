// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The hero_arena assets (DESIGN section 9). The scenario is a host and may not
// include derived headers, so they are cooked here and written to a byte header
// next to it. abl_hero_arena.cpp fails if that header is out of date.
#pragma once

#include <stdio.h>

#include <string>

#include "abl_rig.hpp"
#include "ages/ages_ability_calc.h"

namespace abl {
namespace hero {

enum : uint64_t {
    kHeroSchema = 3, kDummySchema = 4, kCurves = 5, kShieldRule = 6,
    kFireballCost = 10, kFireballCooldown, kFireballHit, kBurning, kHealCost, kHealCooldown, kHeal, kHasteCost,
    kHasteCooldown, kHaste, kStunCost, kStunCooldown, kStun, kShieldHeld, kShieldCharge, kShieldDrop, kRegen, kDummyHit,
    kFireball = 100, kHealAbility, kHasteAbility, kStunAbility, kShieldAbility, kRegenAbility, kPanicAbility,
};

inline const std::vector<const char*> kTagNames = {
    "Ability.Action.Fireball", "Ability.Action.Heal", "Ability.Action.Haste", "Ability.Action.Stun",
    "Ability.Shield",          "Ability.Regen",       "Ability.Panic",        "Cooldown.Fireball",
    "Cooldown.Heal",           "Cooldown.Haste",      "Cooldown.Stun",        "Status.Stun",
    "Status.Burning",          "Status.Shielded",     "Status.Panic",         "Cue.Fireball.Impact",
    "Cue.Burning",             "Cue.Heal",            "Cue.Haste",            "Cue.Stun",
    "Cue.Shield",
};

inline Bytes curves()
{
    Blob blob(sizeof(ages_ab_curve_table));
    ages_ab_curve_table t;
    memset(&t, 0, sizeof t);
    const ages_ab_curve_row row = {name_id("Heal"), 0, 2, 0};
    const ages_ab_curve_key keys[2] = {{1, 20, 10, 10}, {5, 60, 10, 10}};
    t.rows = blob.add(&row, 1);
    t.keys = blob.add(keys, 2);
    return blob.finish(t, AGES_AB_ASSET_CURVES, AGES_AB_CURVES_VERSION, kCurves);
}

// Damage is soaked by the shield first; the rest comes off health.
inline Bytes shield_rule()
{
    const uint32_t shield = name_id("Shield"), health = name_id("Health");
    const ages_ab_calc_capture capture = {shield, 1, 0, 0};
    const ages_ab_calc_instr code[] = {
        {AGES_AB_OP_CAPTURE, 0, 0, 0},
        {AGES_AB_OP_INPUT, AGES_AB_IN_META, 0, 0},
        {AGES_AB_OP_MIN, 0, 0, 0},  // absorbed
        {AGES_AB_OP_DUP, 0, 0, 0},
        {AGES_AB_OP_NEG, 0, 0, 0},
        {AGES_AB_OP_OUT_MOD, AGES_AB_MOD_ADD_BASE, 0, shield},
        {AGES_AB_OP_INPUT, AGES_AB_IN_META, 0, 0},
        {AGES_AB_OP_SWAP, 0, 0, 0},
        {AGES_AB_OP_SUB, 0, 0, 0},  // meta - absorbed
        {AGES_AB_OP_NEG, 0, 0, 0},
        {AGES_AB_OP_OUT_MOD, AGES_AB_MOD_ADD_BASE, 0, health},
    };
    Blob blob(sizeof(ages_ab_calc_program));
    ages_ab_calc_program p;
    memset(&p, 0, sizeof p);
    p.purpose = AGES_AB_CALC_META_RULE;
    p.captures = blob.add(&capture, 1);
    p.code = blob.add(code, sizeof code / sizeof code[0]);
    p.max_stack = 2;
    return blob.finish(p, AGES_AB_ASSET_CALC, AGES_AB_CALC_VERSION, kShieldRule);
}

inline std::vector<ages_ab_meta_rule> damage_rules()
{
    ages_ab_meta_rule r;
    memset(&r, 0, sizeof r);
    r.meta_attribute = name_id("Damage");
    r.calc = kShieldRule;
    return {r};
}

inline std::vector<Bytes> assets(Host& host)
{
    const uint32_t health = name_id("Health"), max_health = name_id("MaxHealth"), mana = name_id("Mana"),
                   max_mana = name_id("MaxMana"), speed = name_id("MoveSpeed"), shield = name_id("Shield"),
                   damage = name_id("Damage");
    std::vector<Bytes> out = tag_assets(host, kTagNames,
                                        {"Cue.Fireball.Impact", "Cue.Burning", "Cue.Heal", "Cue.Haste", "Cue.Stun",
                                         "Cue.Shield"});
    out.push_back(curves());
    out.push_back(shield_rule());
    out.push_back(schema(kHeroSchema,
                         {attr(max_health, 500), attr_capped(health, 500, max_health), attr(max_mana, 200),
                          attr_capped(mana, 200, max_mana), attr(speed, 600), attr(shield, 0),
                          attr(damage, 0, AGES_AB_ATTR_META)},
                         damage_rules()));
    out.push_back(schema(kDummySchema,
                         {attr(max_health, 200), attr_capped(health, 200, max_health), attr(shield, 0),
                          attr(damage, 0, AGES_AB_ATTR_META)},
                         damage_rules()));

    out.push_back(Effect(kFireballCost).add(mana, -20).build());
    out.push_back(Effect(kFireballCooldown).lasts(2).grant_tag(tag("Cooldown.Fireball")).build());
    out.push_back(Effect(kFireballHit).add(damage, 30).cue(tag("Cue.Fireball.Impact"), damage).build());
    out.push_back(Effect(kBurning)
                      .lasts(3)
                      .period(1)
                      .add(damage, 3)
                      .stack(AGES_AB_STACK_BY_SOURCE, 3)
                      .grant_tag(tag("Status.Burning"))
                      .cue(tag("Cue.Burning"))
                      .build());
    out.push_back(Effect(kHealCost).add(mana, -10).build());
    out.push_back(Effect(kHealCooldown).lasts(3).grant_tag(tag("Cooldown.Heal")).build());
    {
        Effect heal(kHeal);
        heal.add(health, 1).cue(tag("Cue.Heal"));
        heal.magnitudes[0].scalable.curve_row = name_id("Heal");
        out.push_back(heal.build());
    }
    out.push_back(Effect(kHasteCost).add(mana, -10).build());
    out.push_back(Effect(kHasteCooldown).lasts(6).grant_tag(tag("Cooldown.Haste")).build());
    out.push_back(Effect(kHaste)
                      .lasts(5)
                      .mod(speed, AGES_AB_MOD_MUL_ADDITIVE, 1.5f)
                      .stack(AGES_AB_STACK_BY_TARGET, 1)
                      .cue(tag("Cue.Haste"))
                      .build());
    out.push_back(Effect(kStunCost).add(mana, -15).build());
    out.push_back(Effect(kStunCooldown).lasts(7).grant_tag(tag("Cooldown.Stun")).build());
    {
        Effect stun(kStun);
        stun.lasts(1.5f).grant_tag(tag("Status.Stun")).cue(tag("Cue.Stun"));
        stun.blocked_abilities = {tag("Ability.Action")};
        stun.cancel_with = {tag("Ability.Action")};
        out.push_back(stun.build());
    }
    out.push_back(Effect(kShieldHeld).infinite().grant_tag(tag("Status.Shielded")).cue(tag("Cue.Shield")).build());
    out.push_back(Effect(kShieldCharge).add(shield, 40).build());
    out.push_back(Effect(kShieldDrop).mod(shield, AGES_AB_MOD_OVERRIDE, 0).build());
    {
        Effect regen(kRegen);
        regen.infinite().period(1).add(health, 2).add(mana, 5);
        regen.ongoing_ignore = {tag("Status.Burning")};
        out.push_back(regen.build());
    }
    out.push_back(Effect(kDummyHit).add(damage, 8).build());

    auto action = [&](uint64_t id, const char* name, uint64_t cost, uint64_t cooldown, float auto_end) {
        Ability a(id);
        a.cost(cost).cooldown(cooldown).flags(AGES_AB_ABL_AUTO_COMMIT).auto_end(auto_end);
        a.asset = {tag(name)};
        return a;
    };
    out.push_back(action(kFireball, "Ability.Action.Fireball", kFireballCost, kFireballCooldown, 0.25f).build());
    out.push_back(action(kHealAbility, "Ability.Action.Heal", kHealCost, kHealCooldown, 0).effect(kHeal).build());
    out.push_back(action(kHasteAbility, "Ability.Action.Haste", kHasteCost, kHasteCooldown, 0).effect(kHaste).build());
    out.push_back(action(kStunAbility, "Ability.Action.Stun", kStunCost, kStunCooldown, 0.1f).build());
    {
        Ability a(kShieldAbility);  // held until the input is released
        a.effect(kShieldCharge).effect(kShieldHeld);
        a.asset = {tag("Ability.Shield")};
        out.push_back(a.build());
    }
    {
        Ability a(kRegenAbility);
        a.flags(AGES_AB_ABL_ACTIVATE_ON_GRANTED).effect(kRegen);
        a.asset = {tag("Ability.Regen")};
        out.push_back(a.build());
    }
    {
        Ability a(kPanicAbility);  // dummies, while they burn
        a.trigger(tag("Status.Burning"), AGES_AB_TRIGGER_OWNED_TAG_PRESENT);
        a.asset = {tag("Ability.Panic")};
        a.owned = {tag("Status.Panic")};
        out.push_back(a.build());
    }
    return out;
}

// The C header the scenario includes.
inline std::string as_header(const std::vector<Bytes>& blobs)
{
    std::string text =
        "/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */\n"
        "/* Generated: the hero_arena assets of systems/ability/tests/abl_hero_cook.hpp.\n"
        " * Do not edit; run the abl_hero_arena test with AGES_ABL_WRITE_ASSETS=<this file>. */\n";
    char line[96];
    std::string table = "static const hero_asset hero_assets[] = {\n";
    text += "typedef struct hero_asset { const uint64_t* words; uint64_t size; } hero_asset;\n\n";
    for (size_t i = 0; i < blobs.size(); ++i) {
        const Bytes& b = blobs[i];
        snprintf(line, sizeof line, "static const uint64_t hero_asset_%zu[] = {", i);
        text += line;
        for (size_t at = 0, n = 0; at < b.size(); at += 8, ++n) {
            uint64_t word = 0;
            memcpy(&word, b.data() + at, b.size() - at < 8 ? b.size() - at : 8);
            snprintf(line, sizeof line, "%s0x%llxu,", n % 6 ? " " : "\n    ", static_cast<unsigned long long>(word));
            text += line;
        }
        text += "\n};\n";
        snprintf(line, sizeof line, "    {hero_asset_%zu, %zuu},\n", i, b.size());
        table += line;
    }
    return text + "\n" + table + "};\n";
}

inline bool write_header(const char* path)
{
    Host host;
    const std::string text = as_header(assets(host));
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}

}  // namespace hero
}  // namespace abl
