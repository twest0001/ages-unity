// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedInputSubsystemInterface.cpp
//           (RebuildControlMappings, InjectChordBlockers)
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedPlayerInput.cpp
//           (ReorderMappings, FinalizeMappingOrder, InitializeMappingActionModifiers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/internal/ages/epic/ages_input_epic.h"
#include "epic/tags/tag_query.hpp"

namespace ages {
namespace input {
namespace {

constexpr uint32_t kMaxKeysPerMapping = 16;

// A mapping chosen for the player, before chains are copied.
struct Pending {
    const ContextAsset* context;
    const ages_input_mapping_def* def;
    const ActionAsset* action;
    uint32_t key_id;
    int32_t priority;
    uint32_t flags;
};

struct Edge {  // `source` chords on `dependant`, so `dependant` is evaluated first
    uint32_t source;
    uint32_t dependant;
};

struct Blocker {
    uint32_t target;  // index into the pending list
    uint32_t chord_action;
};

struct Candidate {
    const ages_input_mapping_def* def;
    const ActionAsset* action;
    uint8_t chorded;
};

bool contains(const Array<uint32_t>& a, uint32_t v)
{
    for (uint32_t x : a)
        if (x == v) return true;
    return false;
}

bool has_explicit(const ages_input_trigger_def* t, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (t[i].type != AGES_INPUT_TRIG_CHORD && t[i].type != AGES_INPUT_TRIG_CHORD_BLOCKER) return true;
    return false;
}

TrigInst trigger_instance(const ages_input_trigger_def& def)
{
    TrigInst t{};
    t.def = def;
    return t;
}

ModInst modifier_instance(const ages_input_modifier_def& def, const float* curves)
{
    ModInst m{};
    m.def = def;
    m.curves = curves;
    m.state.total_time = 0.0083f;
    return m;
}

bool mode_matches(const Player& p, const ContextAsset& c)
{
    if (!(c.header->flags & AGES_INPUT_CONTEXT_FILTER_BY_MODE) || c.header->query_size == 0) return true;
    // The host passes the parent closure, so "is a" is plain equality.
    const ages::tags::TagSet expanded = {p.mode_expanded.data(), p.mode_expanded.size(), nullptr, 0};
    const ages::tags::TagSet exact = {p.mode_tags.data(), p.mode_tags.size(), nullptr, 0};
    bool match = false;
    const ages_result r = ages::tags::evaluate_query(
        c.query, c.header->query_size, expanded, exact, [](uint32_t tag, uint32_t wanted) { return tag == wanted; },
        &match);
    return r == AGES_OK && match;
}

// Appends an instance of `asset`, carrying state over from `old` (may be null).
bool append_action(Array<ActionInst>& actions, Array<ModInst>& mods, Array<TrigInst>& trigs,
                   const ActionAsset& asset, const ActionInst* old, const Array<ModInst>& old_mods,
                   const Array<TrigInst>& old_trigs)
{
    ActionInst a{};
    a.action_id = asset.id;
    a.value = make_value(asset.header->value_type, 0.f, 0.f, 0.f);
    a.mod_first = mods.size();
    a.mod_count = asset.header->modifier_count;
    a.trig_first = trigs.size();
    a.trig_count = asset.header->trigger_count;
    for (uint32_t i = 0; i < a.mod_count; ++i)
        if (!mods.push(modifier_instance(asset.modifiers[i], asset.floats))) return false;
    for (uint32_t i = 0; i < a.trig_count; ++i)
        if (!trigs.push(trigger_instance(asset.triggers[i]))) return false;

    if (old && old->value.type == a.value.type) {
        a.value = old->value;
        a.last_state = old->last_state;
        a.elapsed = old->elapsed;
        a.triggered = old->triggered;
        a.injected_last_update = old->injected_last_update;
        for (uint32_t i = 0; i < a.mod_count && i < old->mod_count; ++i) {
            const ModInst& from = old_mods[old->mod_first + i];
            if (from.def.type == mods[a.mod_first + i].def.type) mods[a.mod_first + i].state = from.state;
        }
        for (uint32_t i = 0; i < a.trig_count && i < old->trig_count; ++i) {
            const TrigInst& from = old_trigs[old->trig_first + i];
            if (from.def.type == trigs[a.trig_first + i].def.type) trigs[a.trig_first + i].state = from.state;
        }
    }
    return actions.push(a);
}

uint32_t find_instance(const Array<ActionInst>& actions, uint32_t action_id)
{
    for (uint32_t i = 0; i < actions.size(); ++i)
        if (actions[i].action_id == action_id) return i;
    return kNoAction;
}

// Chorded and chording mappings of one context go first (upstream ReorderMappings,
// here as a stable partition). Also records the chord dependencies.
bool order_context(const State& s, const ContextAsset& c, uint32_t first, uint32_t count, Array<Candidate>& out,
                   Array<Edge>& edges)
{
    Array<Candidate> in(s.host, AGES_MEM_TEMP);
    Array<uint32_t> chording(s.host, AGES_MEM_TEMP);
    for (uint32_t i = first; i < first + count; ++i) {
        const ages_input_mapping_def& def = c.mappings[i];
        const ActionAsset* action = find_action(s, def.action_id);
        if (!action) continue;
        Candidate cand = {&def, action, 0};
        auto scan = [&](const ages_input_trigger_def* t, uint32_t n) {
            for (uint32_t k = 0; k < n; ++k) {
                if (t[k].type != AGES_INPUT_TRIG_CHORD) continue;
                cand.chorded = 1;
                if (!chording.push(t[k].action_id) || !edges.push(Edge{def.action_id, t[k].action_id}))
                    return false;
            }
            return true;
        };
        if (!scan(c.triggers + def.first_trigger, def.trigger_count)) return false;
        if (!scan(action->triggers, action->header->trigger_count)) return false;
        if (!in.push(cand)) return false;
    }
    out.clear();
    for (int pass = 0; pass < 4; ++pass) {
        const bool want_chording = pass < 2;
        const uint8_t want_chorded = (pass == 0 || pass == 2) ? 1 : 0;
        for (const Candidate& cand : in) {
            if (contains(chording, cand.def->action_id) != want_chording || cand.chorded != want_chorded) continue;
            if (!out.push(cand)) return false;
        }
    }
    return true;
}

// Topological order of chord participants (upstream FinalizeMappingOrder); ties
// and cycles resolve by action id. Fills `order` with indices into `pending`.
bool final_order(const State& s, const Array<Pending>& pending, const Array<Edge>& edges, Array<uint32_t>& order)
{
    Array<uint32_t> nodes(s.host, AGES_MEM_TEMP);
    for (const Edge& e : edges) {
        if (!contains(nodes, e.source) && !nodes.push(e.source)) return false;
        if (!contains(nodes, e.dependant) && !nodes.push(e.dependant)) return false;
    }
    Array<uint32_t> placed(s.host, AGES_MEM_TEMP);
    while (placed.size() < nodes.size()) {
        uint32_t best = 0, best_any = 0;
        bool found = false, found_any = false;
        for (uint32_t id : nodes) {
            if (contains(placed, id)) continue;
            if (!found_any || id < best_any) {
                best_any = id;
                found_any = true;
            }
            bool ready = true;
            for (const Edge& e : edges)
                if (e.source == id && !contains(placed, e.dependant)) {
                    ready = false;
                    break;
                }
            if (ready && (!found || id < best)) {
                best = id;
                found = true;
            }
        }
        if (!found) {
            s.host.logf(AGES_LOG_WARN, "input", "chord cycle involving action %u", best_any);
            best = best_any;
        }
        if (!placed.push(best)) return false;
    }

    auto position = [&](uint32_t i) {
        const uint32_t id = pending[i].def->action_id;
        for (uint32_t k = 0; k < placed.size(); ++k)
            if (placed[k] == id) return k;
        return placed.size();  // not a participant: to the back
    };
    order.clear();
    for (uint32_t i = 0; i < pending.size(); ++i) {  // stable insertion sort
        const uint32_t pos = position(i);
        uint32_t at = order.size();
        while (at > 0 && position(order[at - 1]) > pos) --at;
        if (!order.insert(at, i)) return false;
    }
    return true;
}

bool same_chains(const Mapping& a, const Array<ModInst>& am, const Array<TrigInst>& at, const Mapping& b,
                 const Array<ModInst>& bm, const Array<TrigInst>& bt)
{
    if (a.action_id != b.action_id || a.key_id != b.key_id || a.mod_count != b.mod_count ||
        a.trig_count != b.trig_count)
        return false;
    for (uint32_t i = 0; i < a.mod_count; ++i)
        if (am[a.mod_first + i].def.type != bm[b.mod_first + i].def.type) return false;
    for (uint32_t i = 0; i < a.trig_count; ++i)
        if (at[a.trig_first + i].def.type != bt[b.trig_first + i].def.type) return false;
    return true;
}

const KeyState* key_state(const State& s, const Player& p, uint32_t key_id)
{
    const ages_input_key_desc* desc = find_key(s, key_id);
    const uint32_t read = desc && desc->virtual_of ? desc->virtual_of : key_id;
    for (const KeyState& k : p.keys)
        if (k.key_id == read) return &k;
    return nullptr;
}

}  // namespace

uint32_t ensure_action(const State& s, Player& p, uint32_t action_id)
{
    const uint32_t at = find_instance(p.actions, action_id);
    if (at != kNoAction) {
        p.actions[at].remove_after_update = 0;
        return at;
    }
    const ActionAsset* asset = find_action(s, action_id);
    if (!asset || !append_action(p.actions, p.action_mods, p.action_trigs, *asset, nullptr, p.action_mods,
                                 p.action_trigs))
        return kNoAction;
    return p.actions.size() - 1;
}

ages_result rebuild(State& s, Player& p)
{
    // 1. Applied contexts, highest priority first; equal priorities keep the order they were added.
    Array<uint32_t> sorted(s.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < p.contexts.size(); ++i) {
        uint32_t at = sorted.size();
        while (at > 0 && p.contexts[sorted[at - 1]].priority < p.contexts[i].priority) --at;
        if (!sorted.insert(at, i)) return AGES_ERR_OUT_OF_MEMORY;
    }

    // 2. Choose mappings: remaps, consumption, de-duplication.
    Array<Pending> pending(s.host, AGES_MEM_TEMP);
    Array<Edge> edges(s.host, AGES_MEM_TEMP);
    Array<Candidate> candidates(s.host, AGES_MEM_TEMP);
    Array<uint32_t> applied_keys(s.host, AGES_MEM_TEMP);
    Array<uint32_t> context_keys(s.host, AGES_MEM_TEMP);
    bool full = false;
    for (uint32_t ci : sorted) {
        const AppliedContext applied = p.contexts[ci];
        const ContextAsset* c = find_context(s, applied.context_id);
        if (!c || !mode_matches(p, *c)) continue;
        const ages_input_profile_def* range = &c->profiles[0];
        for (uint32_t i = 1; i < c->header->profile_count; ++i)
            if (c->profiles[i].profile_id == p.profile_id) range = &c->profiles[i];
        if (!order_context(s, *c, range->first_mapping, range->mapping_count, candidates, edges))
            return AGES_ERR_OUT_OF_MEMORY;

        context_keys.clear();
        for (const Candidate& cand : candidates) {
            uint32_t keys[kMaxKeysPerMapping];
            const uint32_t n = resolve_keys(s, p, *c, range->first_mapping, range->mapping_count, *cand.def, keys,
                                            kMaxKeysPerMapping);
            for (uint32_t k = 0; k < n; ++k) {
                if (contains(applied_keys, keys[k])) continue;
                if (!cand.chorded && (cand.action->header->flags & AGES_INPUT_ACTION_CONSUME_INPUT) &&
                    !context_keys.push(keys[k]))
                    return AGES_ERR_OUT_OF_MEMORY;

                bool duplicate = false;
                for (const Pending& other : pending) {
                    if (other.def->action_id != cand.def->action_id || other.key_id != keys[k] ||
                        other.def->modifier_count != cand.def->modifier_count ||
                        other.def->trigger_count != cand.def->trigger_count)
                        continue;
                    bool same = true;
                    for (uint32_t i = 0; i < cand.def->modifier_count; ++i)
                        same = same && other.context->modifiers[other.def->first_modifier + i].type ==
                                           c->modifiers[cand.def->first_modifier + i].type;
                    for (uint32_t i = 0; i < cand.def->trigger_count; ++i)
                        same = same && other.context->triggers[other.def->first_trigger + i].type ==
                                           c->triggers[cand.def->first_trigger + i].type;
                    duplicate = duplicate || same;
                }
                if (duplicate) continue;  // the higher-priority one stays
                if (pending.size() >= AGES_INPUT_MAX_MAPPINGS_PER_PLAYER) {
                    full = true;
                    continue;
                }
                uint32_t flags = cand.chorded ? AGES_INPUT_MAPPING_CHORDED : 0u;
                if (keys[k] != cand.def->key_id) flags |= AGES_INPUT_MAPPING_REMAPPED;
                if (!pending.push(Pending{c, cand.def, cand.action, keys[k], applied.priority, flags}))
                    return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        if (!applied_keys.append(context_keys.data(), context_keys.size())) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (full) s.host.logf(AGES_LOG_WARN, "input", "player has more than %u mappings", AGES_INPUT_MAX_MAPPINGS_PER_PLAYER);

    // 3. A chorded mapping blocks later mappings of the same key while its action fires.
    Array<Blocker> blockers(s.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < pending.size(); ++i) {
        if (!(pending[i].flags & AGES_INPUT_MAPPING_CHORDED)) continue;
        for (uint32_t j = i + 1; j < pending.size(); ++j) {
            if (pending[j].key_id != pending[i].key_id) continue;
            pending[j].flags |= AGES_INPUT_MAPPING_BLOCKABLE;
            if (!blockers.push(Blocker{j, pending[i].def->action_id})) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // 4. Final order, then copy the chains.
    Array<uint32_t> order(s.host, AGES_MEM_TEMP);
    if (!final_order(s, pending, edges, order)) return AGES_ERR_OUT_OF_MEMORY;

    Array<Mapping> mappings(s.host);
    Array<ModInst> mods(s.host);
    Array<TrigInst> trigs(s.host);
    for (uint32_t index : order) {
        const Pending& pd = pending[index];
        const ContextAsset& c = *pd.context;
        const ages_input_mapping_def& def = *pd.def;
        Mapping m{};
        m.context_id = c.id;
        m.action_id = def.action_id;
        m.key_id = pd.key_id;
        m.name_id = def.name_id;
        m.priority = pd.priority;
        m.flags = pd.flags;
        m.mod_first = mods.size();
        m.trig_first = trigs.size();
        for (uint32_t i = 0; i < def.modifier_count; ++i)
            if (!mods.push(modifier_instance(c.modifiers[def.first_modifier + i], c.floats)))
                return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < def.trigger_count; ++i)
            if (!trigs.push(trigger_instance(c.triggers[def.first_trigger + i]))) return AGES_ERR_OUT_OF_MEMORY;
        const ages_input_trigger_def* at = pd.action->triggers;
        const uint32_t an = pd.action->header->trigger_count;
        for (uint32_t i = 0; i < an; ++i)  // the action's chords also gate the mapping
            if (at[i].type == AGES_INPUT_TRIG_CHORD && !trigs.push(trigger_instance(at[i])))
                return AGES_ERR_OUT_OF_MEMORY;
        if (pd.flags & AGES_INPUT_MAPPING_BLOCKABLE) {
            if (!has_explicit(c.triggers + def.first_trigger, def.trigger_count) && !has_explicit(at, an)) {
                // "no trigger" behaviour, which a lone blocker would otherwise replace
                ages_input_trigger_def down{};
                down.type = AGES_INPUT_TRIG_DOWN;
                down.actuation = kSmall;
                if (!trigs.push(trigger_instance(down))) return AGES_ERR_OUT_OF_MEMORY;
            }
            for (const Blocker& b : blockers) {
                if (b.target != index) continue;
                ages_input_trigger_def block{};
                block.type = AGES_INPUT_TRIG_CHORD_BLOCKER;
                block.action_id = b.chord_action;
                if (!trigs.push(trigger_instance(block))) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        m.mod_count = mods.size() - m.mod_first;
        m.trig_count = trigs.size() - m.trig_first;
        for (uint32_t i = 0; i < m.trig_count; ++i)
            if (trigs[m.trig_first + i].def.type == AGES_INPUT_TRIG_REPEATED_TAP) m.flags |= kMapAlwaysTick;
        for (uint32_t i = 0; i < an; ++i)
            if (at[i].type == AGES_INPUT_TRIG_REPEATED_TAP) m.flags |= kMapAlwaysTick;
        if (!mappings.push(m)) return AGES_ERR_OUT_OF_MEMORY;
    }

    // 5. Carry state over, or ignore keys already held by a newly mapped button action.
    const bool flush = p.flush_actions_pending;
    if (!flush) {
        Array<uint8_t> used(s.host, AGES_MEM_TEMP);
        if (!used.resize(p.mappings.size())) return AGES_ERR_OUT_OF_MEMORY;
        for (const Mapping& m : mappings) {
            uint32_t found = p.mappings.size();
            for (uint32_t i = 0; i < p.mappings.size(); ++i) {
                if (!used[i] && same_chains(m, mods, trigs, p.mappings[i], p.mods, p.trigs)) {
                    found = i;
                    break;
                }
            }
            if (found < p.mappings.size()) {
                used[found] = 1;
                const Mapping& old = p.mappings[found];
                for (uint32_t i = 0; i < m.mod_count; ++i) mods[m.mod_first + i].state = p.mods[old.mod_first + i].state;
                for (uint32_t i = 0; i < m.trig_count; ++i)
                    trigs[m.trig_first + i].state = p.trigs[old.trig_first + i].state;
                continue;
            }
            const ActionAsset* action = find_action(s, m.action_id);
            const KeyState* k = key_state(s, p, m.key_id);
            if (p.ignore_held_pending && action->header->value_type == AGES_INPUT_VALUE_BOOL && k && k->down &&
                !p.ignored.push(IgnoredKey{m.key_id, m.action_id}))
                return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // 6. Action instances, in order of first mapping.
    Array<ActionInst> actions(s.host);
    Array<ModInst> action_mods(s.host);
    Array<TrigInst> action_trigs(s.host);
    for (Mapping& m : mappings) {
        uint32_t at = find_instance(actions, m.action_id);
        if (at == kNoAction) {
            const uint32_t old = flush ? kNoAction : find_instance(p.actions, m.action_id);
            if (!append_action(actions, action_mods, action_trigs, *find_action(s, m.action_id),
                               old == kNoAction ? nullptr : &p.actions[old], p.action_mods, p.action_trigs))
                return AGES_ERR_OUT_OF_MEMORY;
            at = actions.size() - 1;
        }
        m.action = at;
    }
    // Instances no longer mapped: injected ones stay, the rest report once more and go.
    if (!flush) {
        for (const ActionInst& old : p.actions) {
            if (find_instance(actions, old.action_id) != kNoAction || old.remove_after_update) continue;
            const ActionAsset* asset = find_action(s, old.action_id);
            if (!asset) continue;
            bool injected = old.injected_last_update != 0;
            for (const ages_input_injection& in : p.continuous) injected = injected || in.action_id == old.action_id;
            if (!append_action(actions, action_mods, action_trigs, *asset, &old, p.action_mods, p.action_trigs))
                return AGES_ERR_OUT_OF_MEMORY;
            if (!injected) {
                actions.back().remove_after_update = 1;
                actions.back().value = make_value(asset->header->value_type, 0.f, 0.f, 0.f);
            }
        }
    }

    p.mappings.swap(mappings);
    p.mods.swap(mods);
    p.trigs.swap(trigs);
    p.actions.swap(actions);
    p.action_mods.swap(action_mods);
    p.action_trigs.swap(action_trigs);

    // 7. Run mapping modifiers once so stateful ones and value defaults are initialised.
    for (const Mapping& m : p.mappings) {
        ActionInst& a = p.actions[m.action];
        a.value = apply_modifiers(s, p, p.mods.data() + m.mod_first, m.mod_count, a.value, 0.f);
    }

    p.rebuild_pending = false;
    p.flush_actions_pending = false;
    p.ignore_held_pending = true;
    return AGES_OK;
}

}  // namespace input
}  // namespace ages
