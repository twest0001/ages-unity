/* AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
 * Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h
 *           (UGameplayEffect and modifier defaults; the data this file fills in)
 * Modified Code / Licensed Technology under the Unreal Engine EULA only
 * (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
 * Copyright Epic Games, Inc. All Rights Reserved. */
#include <stdlib.h>
#include <string.h>

#include "ages/ages_ability_calc.h"
#include "ages/epic/ages_ability_defs.h"
#include "systems/ability/cli/arena.h"

const char* const* ages_ab_arena_tags(uint32_t* count)
{
    static const char* const names[] = {"Status.Burning", "Status.Hasted", "Effect.Haste",
                                        "Effect.Burn",    "Cue.Burn",      "Team.Red",
                                        "Team.Blue"};
    *count = (uint32_t)(sizeof names / sizeof names[0]);
    return names;
}

/* ---- one asset under construction ------------------------------------------ */

typedef struct blob {
    union {
        uint64_t align;
        unsigned char bytes[2048];
    } u;
    uint64_t size;
} blob;

static void* begin(blob* b, uint64_t fixed)
{
    memset(b, 0, sizeof *b);
    b->size = fixed;
    return b->u.bytes;
}

static ages_ab_span append(blob* b, const void* data, uint64_t elem, uint32_t count)
{
    ages_ab_span s = {0, 0};
    if (!count) return s;
    b->size = (b->size + 7u) & ~7ull;
    s.offset = (uint32_t)b->size;
    s.count = count;
    memcpy(b->u.bytes + b->size, data, elem * count);
    b->size += elem * count;
    return s;
}

typedef struct sink {
    ages_ab_arena_emit emit;
    void* user;
    ages_result result;
} sink;

static void finish(sink* out, blob* b, int32_t kind, uint32_t version, uint64_t id)
{
    ages_ab_asset_header h;
    memset(&h, 0, sizeof h);
    h.magic = AGES_AB_ASSET_MAGIC;
    h.kind = kind;
    h.version = version;
    h.id = id;
    h.total_size = b->size;
    memcpy(b->u.bytes, &h, sizeof h);
    if (out->result >= 0) out->result = out->emit(out->user, b->u.bytes, b->size);
}

/* ---- effects ---------------------------------------------------------------- */

typedef struct effect {
    ages_ab_effect_def def;
    ages_ab_magnitude magnitudes[8];
    ages_ab_modifier modifiers[4];
    uint32_t magnitude_count, modifier_count;
    uint32_t asset_tag, granted_tag, cue_tag, burning_ignore;
    ages_ab_execution execution;
    uint64_t can_apply;
} effect;

static void effect_init(effect* e, int32_t duration_policy)
{
    memset(e, 0, sizeof *e);
    e->def.duration_policy = duration_policy;
    e->def.flags = AGES_AB_EFF_FACTOR_IN_STACK_COUNT;
    e->def.max_duration_magnitude = AGES_AB_INDEX_NONE;
    e->def.chance_to_apply.value = 1.0f;
}

static uint32_t magnitude(effect* e, float value, uint32_t curve_row)
{
    ages_ab_magnitude* m = &e->magnitudes[e->magnitude_count];
    m->kind = AGES_AB_MAG_SCALABLE;
    m->scalable.value = value;
    m->scalable.curve_row = curve_row;
    return e->magnitude_count++;
}

static void modify(effect* e, const char* attribute, int32_t op, uint32_t magnitude_index)
{
    ages_ab_modifier* m = &e->modifiers[e->modifier_count++];
    m->attribute = ages_name_id(attribute);
    m->op = op;
    m->magnitude = magnitude_index;
}

static void lasts(effect* e, float seconds) { e->def.duration_magnitude = magnitude(e, seconds, 0); }

static void effect_finish(sink* out, effect* e, uint64_t id)
{
    blob b;
    begin(&b, sizeof(ages_ab_effect_def));
    e->def.magnitudes = append(&b, e->magnitudes, sizeof(ages_ab_magnitude), e->magnitude_count);
    e->def.modifiers = append(&b, e->modifiers, sizeof(ages_ab_modifier), e->modifier_count);
    if (e->execution.calc) e->def.executions = append(&b, &e->execution, sizeof e->execution, 1);
    if (e->cue_tag) {
        ages_ab_effect_cue cue;
        memset(&cue, 0, sizeof cue);
        cue.tags = append(&b, &e->cue_tag, 4, 1);
        e->def.cues = append(&b, &cue, sizeof cue, 1);
    }
    e->def.asset_tags = append(&b, &e->asset_tag, 4, e->asset_tag ? 1 : 0);
    e->def.granted_tags = append(&b, &e->granted_tag, 4, e->granted_tag ? 1 : 0);
    e->def.ongoing_reqs.ignore = append(&b, &e->burning_ignore, 4, e->burning_ignore ? 1 : 0);
    if (e->can_apply) e->def.custom_can_apply = append(&b, &e->can_apply, 8, 1);
    memcpy(b.u.bytes, &e->def, sizeof e->def);
    finish(out, &b, AGES_AB_ASSET_EFFECT, AGES_AB_EFFECT_VERSION, id);
}

static void effects(sink* out)
{
    effect e;

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 3.0f);
    e.def.period.value = 0.5f;
    e.def.flags |= AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION;
    e.def.stacking_type = AGES_AB_STACK_BY_SOURCE;
    e.def.stack_limit = 3;
    e.def.stack_duration_policy = AGES_AB_STACK_DURATION_REFRESH;
    e.def.stack_expiration_policy = AGES_AB_STACK_EXPIRE_REMOVE_ONE_AND_REFRESH;
    modify(&e, "Damage", AGES_AB_MOD_ADD_BASE, magnitude(&e, 3.0f, 0));
    e.asset_tag = ages_tag_id("Effect.Burn");
    e.granted_tag = ages_tag_id("Status.Burning");
    e.cue_tag = ages_tag_id("Cue.Burn");
    effect_finish(out, &e, ARENA_FX_BURN);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 2.0f);
    e.def.stacking_type = AGES_AB_STACK_BY_TARGET;
    e.def.stack_limit = 1;
    e.def.stack_duration_policy = AGES_AB_STACK_DURATION_REFRESH;
    modify(&e, "MoveSpeed", AGES_AB_MOD_MUL_ADDITIVE, magnitude(&e, 1.4f, 0));
    e.asset_tag = ages_tag_id("Effect.Haste");
    e.granted_tag = ages_tag_id("Status.Hasted");
    effect_finish(out, &e, ARENA_FX_HASTE);

    effect_init(&e, AGES_AB_DURATION_INFINITE);
    e.def.period.value = 1.0f;
    e.def.period_inhibition_policy = AGES_AB_PERIOD_INHIBIT_RESET_PERIOD;
    modify(&e, "Health", AGES_AB_MOD_ADD_BASE, magnitude(&e, 2.0f, 0));
    e.burning_ignore = ages_tag_id("Status.Burning");
    effect_finish(out, &e, ARENA_FX_REGEN);

    effect_init(&e, AGES_AB_DURATION_INSTANT);
    modify(&e, "Damage", AGES_AB_MOD_ADD_BASE, magnitude(&e, 12.0f, ages_name_id("StrikeByLevel")));
    e.can_apply = ARENA_CALC_HEALTHY;
    effect_finish(out, &e, ARENA_FX_STRIKE);

    effect_init(&e, AGES_AB_DURATION_INSTANT);
    e.execution.calc = ARENA_CALC_NOVA;
    effect_finish(out, &e, ARENA_FX_NOVA);

    effect_init(&e, AGES_AB_DURATION_INSTANT);
    modify(&e, "Shield", AGES_AB_MOD_ADD_BASE, magnitude(&e, 15.0f, 0));
    effect_finish(out, &e, ARENA_FX_WARD);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 4.0f);
    {
        const uint32_t index = e.magnitude_count++;
        ages_ab_magnitude* m = &e.magnitudes[index];
        m->kind = AGES_AB_MAG_CUSTOM;
        m->coefficient.value = 1.0f;
        m->calc = ARENA_CALC_PLATING;
        modify(&e, "Armor", AGES_AB_MOD_ADD_BASE, index);
    }
    modify(&e, "MaxHealth", AGES_AB_MOD_ADD_BASE, magnitude(&e, 20.0f, 0));
    effect_finish(out, &e, ARENA_FX_FORTIFY);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 2.0f);
    e.def.period.value = 0.7f;
    e.execution.calc = ARENA_CALC_NOVA;
    effect_finish(out, &e, ARENA_FX_STORM);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 100000.0f);
    modify(&e, "Armor", AGES_AB_MOD_ADD_BASE, magnitude(&e, 5.0f, 0));
    modify(&e, "MaxHealth", AGES_AB_MOD_ADD_BASE, magnitude(&e, 10.0f, 0));
    effect_finish(out, &e, ARENA_FX_PERF_A);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 100000.0f);
    modify(&e, "MoveSpeed", AGES_AB_MOD_MUL_ADDITIVE, magnitude(&e, 1.1f, 0));
    modify(&e, "Mana", AGES_AB_MOD_ADD_BASE, magnitude(&e, 5.0f, 0));
    effect_finish(out, &e, ARENA_FX_PERF_B);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 100000.0f);
    modify(&e, "Armor", AGES_AB_MOD_MUL_ADDITIVE, magnitude(&e, 1.2f, 0));
    modify(&e, "Shield", AGES_AB_MOD_ADD_BASE, magnitude(&e, 3.0f, 0));
    effect_finish(out, &e, ARENA_FX_PERF_C);

    effect_init(&e, AGES_AB_DURATION_HAS);
    lasts(&e, 100000.0f);
    e.def.period.value = 1.0f;
    modify(&e, "Health", AGES_AB_MOD_ADD_BASE, magnitude(&e, -0.001f, 0));
    effect_finish(out, &e, ARENA_FX_PERF_DOT);
}

/* ---- schema, curves, calcs -------------------------------------------------- */

static ages_ab_attr_def attribute(const char* name, float value, float min, float max)
{
    ages_ab_attr_def a;
    memset(&a, 0, sizeof a);
    a.id = ages_name_id(name);
    a.default_value.value = value;
    a.min_kind = AGES_AB_BOUND_CONST;
    a.min_value = min;
    a.max_kind = AGES_AB_BOUND_CONST;
    a.max_value = max;
    return a;
}

static void schema(sink* out)
{
    ages_ab_attr_def attrs[8];
    attrs[0] = attribute("Health", 100.0f, 0.0f, 0.0f);
    attrs[0].max_kind = AGES_AB_BOUND_ATTRIBUTE;
    attrs[0].max_attribute = ages_name_id("MaxHealth");
    attrs[1] = attribute("MaxHealth", 100.0f, 1.0f, 1000.0f);
    attrs[2] = attribute("Mana", 50.0f, 0.0f, 100.0f);
    attrs[3] = attribute("Armor", 10.0f, 0.0f, 100.0f);
    attrs[4] = attribute("MoveSpeed", 5.0f, 0.0f, 50.0f);
    attrs[5] = attribute("Damage", 0.0f, 0.0f, 10000.0f);
    attrs[5].flags = AGES_AB_ATTR_META;
    attrs[6] = attribute("Shield", 0.0f, 0.0f, 50.0f);
    attrs[7] = attribute("Stamina", 100.0f, 0.0f, 100.0f);

    ages_ab_meta_rule rule;
    memset(&rule, 0, sizeof rule);
    rule.meta_attribute = ages_name_id("Damage");
    rule.calc = ARENA_CALC_SHIELD;

    blob b;
    ages_ab_schema* s = (ages_ab_schema*)begin(&b, sizeof(ages_ab_schema));
    s->attributes = append(&b, attrs, sizeof attrs[0], 8);
    s->meta_rules = append(&b, &rule, sizeof rule, 1);
    finish(out, &b, AGES_AB_ASSET_SCHEMA, AGES_AB_SCHEMA_VERSION, ARENA_ASSET_SCHEMA);
}

static void curves(sink* out)
{
    const ages_ab_curve_row row = {ages_name_id("StrikeByLevel"), 0, 3, 0};
    const ages_ab_curve_key keys[3] = {{1.0f, 1.0f, 0.0f, 0.2f}, {3.0f, 1.5f, 0.3f, 0.3f}, {5.0f, 2.0f, 0.2f, 0.0f}};
    blob b;
    ages_ab_curve_table* t = (ages_ab_curve_table*)begin(&b, sizeof(ages_ab_curve_table));
    t->rows = append(&b, &row, sizeof row, 1);
    t->keys = append(&b, keys, sizeof keys[0], 3);
    finish(out, &b, AGES_AB_ASSET_CURVES, AGES_AB_CURVES_VERSION, ARENA_ASSET_CURVES);
}

static ages_ab_calc_instr instr(uint8_t op, uint32_t imm)
{
    ages_ab_calc_instr i = {0, 0, 0, 0};
    i.op = op;
    i.imm = imm;
    return i;
}
static ages_ab_calc_instr input(uint8_t op, uint8_t a)
{
    ages_ab_calc_instr i = instr(op, 0);
    i.a = a;
    return i;
}
static ages_ab_calc_instr constant(float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    return instr(AGES_AB_OP_PUSH, bits);
}

static void calc(sink* out, uint64_t id, int32_t purpose, const ages_ab_calc_capture* captures, uint32_t capture_count,
                 const ages_ab_calc_instr* code, uint32_t code_count)
{
    blob b;
    ages_ab_calc_program* p = (ages_ab_calc_program*)begin(&b, sizeof(ages_ab_calc_program));
    p->purpose = purpose;
    p->captures = append(&b, captures, sizeof captures[0], capture_count);
    p->code = append(&b, code, sizeof code[0], code_count);
    finish(out, &b, AGES_AB_ASSET_CALC, AGES_AB_CALC_VERSION, id);
}

static void calcs(sink* out)
{
    const uint32_t health = ages_name_id("Health"), shield = ages_name_id("Shield"), armor = ages_name_id("Armor"),
                   damage = ages_name_id("Damage");
    {
        /* soaked = min(Shield, meta); Shield -= soaked; Health -= meta - soaked */
        const ages_ab_calc_capture captures[1] = {{shield, 1, 0, 0}};
        const ages_ab_calc_instr code[] = {
            input(AGES_AB_OP_CAPTURE, 0), input(AGES_AB_OP_INPUT, AGES_AB_IN_META), instr(AGES_AB_OP_MIN, 0),
            instr(AGES_AB_OP_DUP, 0),     instr(AGES_AB_OP_NEG, 0),                 instr(AGES_AB_OP_OUT_MOD, shield),
            input(AGES_AB_OP_INPUT, AGES_AB_IN_META), instr(AGES_AB_OP_SWAP, 0),    instr(AGES_AB_OP_SUB, 0),
            instr(AGES_AB_OP_NEG, 0),     instr(AGES_AB_OP_OUT_MOD, health),        constant(0.0f),
            instr(AGES_AB_OP_RETURN, 0)};
        calc(out, ARENA_CALC_SHIELD, AGES_AB_CALC_META_RULE, captures, 1, code, sizeof code / sizeof code[0]);
    }
    {
        /* Damage += max(0, 4 + 8 * random - Armor / 10) */
        const ages_ab_calc_capture captures[1] = {{armor, 1, 0, 0}};
        const ages_ab_calc_instr code[] = {
            constant(4.0f),  input(AGES_AB_OP_INPUT, AGES_AB_IN_RANDOM), constant(8.0f), instr(AGES_AB_OP_MUL, 0),
            instr(AGES_AB_OP_ADD, 0), input(AGES_AB_OP_CAPTURE, 0),      constant(10.0f), instr(AGES_AB_OP_DIV, 0),
            instr(AGES_AB_OP_SUB, 0), constant(0.0f),                    instr(AGES_AB_OP_MAX, 0),
            instr(AGES_AB_OP_OUT_MOD, damage), constant(0.0f),           instr(AGES_AB_OP_RETURN, 0)};
        calc(out, ARENA_CALC_NOVA, AGES_AB_CALC_EXECUTION, captures, 1, code, sizeof code / sizeof code[0]);
    }
    {
        /* 3 + the effect level */
        const ages_ab_calc_instr code[] = {constant(3.0f), input(AGES_AB_OP_INPUT, AGES_AB_IN_LEVEL),
                                           instr(AGES_AB_OP_ADD, 0), instr(AGES_AB_OP_RETURN, 0)};
        calc(out, ARENA_CALC_PLATING, AGES_AB_CALC_MAGNITUDE, NULL, 0, code, sizeof code / sizeof code[0]);
    }
    {
        const ages_ab_calc_capture captures[1] = {{health, 1, 0, 0}};
        const ages_ab_calc_instr code[] = {input(AGES_AB_OP_CAPTURE, 0), constant(0.0f), instr(AGES_AB_OP_GT, 0),
                                           instr(AGES_AB_OP_RETURN, 0)};
        calc(out, ARENA_CALC_HEALTHY, AGES_AB_CALC_CAN_APPLY, captures, 1, code, sizeof code / sizeof code[0]);
    }
}

static void ability(sink* out)
{
    const uint32_t tag = ages_tag_id("Effect.Haste"), blocked = ages_tag_id("Status.Burning");
    blob b;
    ages_ab_ability_def* a = (ages_ab_ability_def*)begin(&b, sizeof(ages_ab_ability_def));
    a->instancing = AGES_AB_INSTANCE_PER_ACTOR;
    a->cost_effect = ARENA_FX_WARD;
    a->cooldown_effect = ARENA_FX_HASTE;
    a->asset_tags = append(&b, &tag, 4, 1);
    a->activation_blocked_tags = append(&b, &blocked, 4, 1);
    finish(out, &b, AGES_AB_ASSET_ABILITY, AGES_AB_ABILITY_VERSION, ARENA_ABILITY);
}

ages_result ages_ab_arena_assets(const void* dictionary, uint64_t dictionary_size, ages_ab_arena_emit emit,
                                 void* user)
{
    sink out = {emit, user, AGES_OK};
    ages_ab_asset_header h;
    unsigned char* tags;
    if (!dictionary || dictionary_size > (1u << 20)) return AGES_ERR_INVALID_ARG;

    tags = (unsigned char*)malloc(sizeof h + dictionary_size);
    if (!tags) return AGES_ERR_OUT_OF_MEMORY;
    memset(&h, 0, sizeof h);
    h.magic = AGES_AB_ASSET_MAGIC;
    h.kind = AGES_AB_ASSET_TAGS;
    h.version = 1;
    h.id = ARENA_ASSET_TAGS;
    h.total_size = sizeof h + dictionary_size;
    memcpy(tags, &h, sizeof h);
    memcpy(tags + sizeof h, dictionary, dictionary_size);
    out.result = emit(user, tags, h.total_size);
    free(tags);

    curves(&out);
    schema(&out);
    calcs(&out);
    effects(&out);
    ability(&out);
    return out.result;
}

typedef struct registration {
    const ages_ability_api* api;
    ages_plugin_ctx* ctx;
} registration;

static ages_result register_one(void* user, const void* data, uint64_t size)
{
    const registration* r = (const registration*)user;
    return r->api->asset_register(r->ctx, data, size);
}

ages_result ages_ab_arena_register(const ages_ability_api* api, ages_plugin_ctx* ctx, const void* dictionary,
                                   uint64_t dictionary_size)
{
    registration reg = {api, ctx};
    const ages_result r = ages_ab_arena_assets(dictionary, dictionary_size, register_one, &reg);
    return r < 0 ? r : api->assets_link(ctx, 0);
}
