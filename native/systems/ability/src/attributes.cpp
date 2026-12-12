// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Base and current values, bounds, meta-attribute rules and change propagation.
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kFlushPasses = 8;  // stops divergent attribute feedback

}  // namespace

int32_t attr_index(const Actor& a, uint32_t attribute) { return schema_column(schema_of(a), attribute); }

float attr_current(const Actor& a, uint32_t attribute)
{
    const int32_t c = attr_index(a, attribute);
    return c < 0 ? 0.0f : a.current[uint32_t(c)];
}

void attr_mark_dirty(Actor& a, uint32_t column)
{
    if (column < a.dirty.size() && !a.dirty[column]) {
        a.dirty[column] = 1;
        ++a.dirty_count;
    }
}

void attr_mark_all_dirty(Actor& a)
{
    for (uint32_t i = 0; i < a.dirty.size(); ++i) a.dirty[i] = 1;
    a.dirty_count = a.dirty.size();
}

void attr_flush(World& w, Actor& a, uint64_t cause)
{
    if (a.flushing || a.flush_hold || !a.dirty_count) return;
    a.flushing = 1;
    const SchemaLink& s = schema_of(a);
    uint32_t changed[256];
    for (uint32_t pass = 0; pass < kFlushPasses && a.dirty_count; ++pass) {
        uint32_t n = 0;
        for (const uint32_t c : s.order) {  // bounds come before their users
            // A changed bound re-clamps the attributes that read it.
            bool dirty = a.dirty[c] != 0;
            if (!dirty && s.bounded && n) {
                const ages_ab_attr_def& d = s.attributes[c];
                for (uint32_t k = 0; k < n && !dirty; ++k) {
                    const uint32_t id = s.attributes[changed[k]].id;
                    dirty = (d.min_kind == AGES_AB_BOUND_ATTRIBUTE && d.min_attribute == id)
                        || (d.max_kind == AGES_AB_BOUND_ATTRIBUTE && d.max_attribute == id);
                }
                if (dirty) a.base[c] = schema_clamp(s, c, a.base[c], a.current.data());
            }
            if (!dirty) continue;
            if (a.dirty[c]) {
                a.dirty[c] = 0;
                --a.dirty_count;
            }
            float value = aggregator_evaluate(w, a, c, a.base[c]);
            value = schema_clamp(s, c, value, a.current.data());
            if (value == a.current[c]) continue;
            const float old = a.current[c];
            a.current[c] = value;
            changed[n++] = c;
            net_mark_dirty(w, a);
            if ((w.desc.flags & AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES)
                || watched(w, a, AGES_AB_WATCH_ATTRIBUTE, s.attributes[c].id)) {
                ages_ab_event e = make_event(a, AGES_AB_EV_ATTRIBUTE_CHANGED);
                e.tag = s.attributes[c].id;
                e.f0 = value;
                e.f1 = old;
                e.f2 = a.base[c];
                e.handle = cause;
                emit(w, a, e);
            }
        }
        if (n) effects_attributes_changed(w, a, changed, n);
    }
    a.flushing = 0;
}

void attr_set_base(World& w, Actor& a, uint32_t column, float value, uint64_t)
{
    const SchemaLink& s = schema_of(a);
    value = schema_clamp(s, column, value, a.current.data());
    if (value == a.base[column]) return;
    a.base[column] = value;
    attr_mark_dirty(a, column);
    net_mark_dirty(w, a);
}

namespace {

// Rules of a meta attribute run in order, then it returns to zero.
void run_meta_rules(World& w, Actor& a, uint32_t meta_column, uint64_t cause, const ActiveEffect* effect)
{
    const SchemaLink& s = schema_of(a);
    const uint32_t meta_id = s.attributes[meta_column].id;
    const float meta = a.base[meta_column];
    for (uint32_t r = 0; r < s.rule_count; ++r) {
        const ages_ab_meta_rule& rule = s.rules[r];
        if (rule.meta_attribute != meta_id) continue;
        if (!rule.calc) {
            const int32_t c = attr_index(a, rule.target_attribute);
            if (c >= 0) {
                attr_set_base(w, a, uint32_t(c), a.base[uint32_t(c)] + rule.scale * meta, cause);
                attr_flush(w, a, cause);
            }
            continue;
        }
        const Asset* calc = w.ctx->find(rule.calc);
        if (!calc || !calc->blob) continue;
        const ages_ab_calc_program& p = calc_program(*calc);
        const ages_ab_calc_capture* caps = calc_captures(*calc);
        const Actor* source = nullptr;
        if (effect) {  // another actor's values are off limits inside RANGE
            source = effect->spec.source.id == a.handle ? &a
                : (w.in_range ? nullptr : actor_from(w, effect->spec.source.id));
        }
        float values[AGES_AB_CALC_MAX_CAPTURES] = {};
        for (uint32_t i = 0; i < p.captures.count && i < AGES_AB_CALC_MAX_CAPTURES; ++i) {
            const Actor* from = caps[i].source == 0 ? source : &a;
            const int32_t c = from ? attr_index(*from, caps[i].attribute) : -1;
            if (c < 0) continue;
            const float current = from->current[uint32_t(c)], base = from->base[uint32_t(c)];
            values[i] = caps[i].attr_calc == 1 ? base : (caps[i].attr_calc == 2 ? current - base : current);
        }
        CalcInput in = {};
        in.world = &w;
        in.captures = values;
        in.capture_count = p.captures.count;
        in.meta = meta;
        in.target.id = a.handle;
        in.level = a.level;
        in.stacks = 1.0f;
        in.target_tags = a.tags.expanded_tags();
        if (effect) {
            in.spec = &effect->spec;
            in.effect.id = effect->handle;
            in.source = effect->spec.source;
            in.level = effect->spec.level;
            in.stacks = float(effect->spec.stack_count);
            in.ability_level = effect->spec.ability_level;
            in.duration = effect->duration;
            in.period = effect->period;
            in.source_tags = effect->source_expanded();
        }
        ages_ab_calc_result out;
        if (!calc_run(*calc, in, &out)) continue;
        for (uint32_t i = 0; i < out.mod_count; ++i) {
            const int32_t c = attr_index(a, out.mods[i].attribute);
            if (c < 0) continue;
            attr_set_base(w, a, uint32_t(c), exec_mod_on_base(a.base[uint32_t(c)], out.mods[i].op, out.mods[i].magnitude),
                          cause);
            attr_flush(w, a, cause);
        }
    }
    a.base[meta_column] = 0.0f;
    attr_mark_dirty(a, meta_column);
}

}  // namespace

bool attr_execute(World& w, Actor& a, uint32_t attribute, int32_t op, float magnitude, uint64_t cause,
                  const ActiveEffect* effect)
{
    const int32_t column = attr_index(a, attribute);
    if (column < 0) return false;
    const uint32_t c = uint32_t(column);
    attr_set_base(w, a, c, exec_mod_on_base(a.base[c], op, magnitude), cause);
    if (schema_of(a).attributes[c].flags & AGES_AB_ATTR_META) run_meta_rules(w, a, c, cause, effect);
    attr_flush(w, a, cause);
    return true;
}

}  // namespace ab
}  // namespace ages
