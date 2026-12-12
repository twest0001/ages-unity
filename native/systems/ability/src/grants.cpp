// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Grant and activation records: storage, auto-end timers, state chunks (AGRN,
// AACV) and debug output. What the records mean is decided in epic/src.
#include <math.h>

#include "abilities_iface.hpp"
#include "iface_abilities.hpp"
#include "json.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kGrantChunk = AGES_FOURCC('A', 'G', 'R', 'N');
constexpr uint32_t kActivationChunk = AGES_FOURCC('A', 'A', 'C', 'V');
constexpr uint32_t kChunkVersion = 1;

uint32_t index_of(uint64_t handle) { return HandlePool::index(handle); }

bool set_owner(Array<uint64_t>& owners, uint64_t handle, uint64_t actor)
{
    const uint32_t i = index_of(handle);
    if (i >= owners.size() && !owners.resize(i + 1)) return false;
    owners[i] = actor;
    return true;
}

Actor* owner_of(World& w, const HandlePool& pool, const Array<uint64_t>& owners, uint64_t handle)
{
    if (!pool.valid(handle) || index_of(handle) >= owners.size()) return nullptr;
    return actor_from(w, owners[index_of(handle)]);
}

void free_tags(World& w, Activation& act)
{
    if (act.tags) w.ctx->host.free(act.tags);
    act.tags = nullptr;
    act.owned_count = act.blocked_count = 0;
}

const Actor* actor_at(const World& w, uint32_t dense)
{
    const uint32_t i = w.actor_ids.index_at(dense);
    return i < w.actors.size() ? w.actors[i] : nullptr;
}

bool has_records(const Actor& a) { return a.grants.size() || a.cues.size(); }

}  // namespace

/* ---- records --------------------------------------------------------------- */

Grant* grant_find(World& w, uint64_t grant, Actor** out_actor)
{
    Actor* a = owner_of(w, w.grant_ids, w.grant_owner, grant);
    if (!a) return nullptr;
    for (Grant& g : a->grants)
        if (g.handle == grant) {
            if (out_actor) *out_actor = a;
            return &g;
        }
    return nullptr;
}

Activation* activation_find(World& w, uint64_t activation, Actor** out_actor)
{
    Actor* a = owner_of(w, w.activation_ids, w.activation_owner, activation);
    if (!a) return nullptr;
    for (Activation& act : a->activations)
        if (act.handle == activation) {
            if (out_actor) *out_actor = a;
            return &act;
        }
    return nullptr;
}

uint64_t grant_insert(World& w, Actor& a, const Grant& proto)
{
    const uint64_t h = w.grant_ids.alloc();
    if (!h) return 0;
    Grant g = proto;
    g.handle = h;
    if (!set_owner(w.grant_owner, h, a.handle) || !a.grants.push(g)) {
        w.grant_ids.free(h);
        return 0;
    }
    return h;
}

void grant_erase(World& w, Actor& a, uint64_t grant)
{
    for (uint32_t i = 0; i < a.grants.size(); ++i)
        if (a.grants[i].handle == grant) {
            a.grants.remove_at(i);
            w.grant_owner[index_of(grant)] = 0;
            w.grant_ids.free(grant);
            return;
        }
}

uint64_t activation_insert(World& w, Actor& a, const Activation& proto)
{
    Activation act = proto;
    act.handle = w.activation_ids.alloc();
    if (!act.handle || !set_owner(w.activation_owner, act.handle, a.handle) || !a.activations.push(act)) {
        if (act.handle) w.activation_ids.free(act.handle);
        free_tags(w, act);
        return 0;
    }
    return act.handle;
}

void activation_erase(World& w, Actor& a, uint64_t activation)
{
    for (uint32_t i = 0; i < a.activations.size(); ++i)
        if (a.activations[i].handle == activation) {
            free_tags(w, a.activations[i]);
            a.activations.remove_at(i);
            w.activation_owner[index_of(activation)] = 0;
            w.activation_ids.free(activation);
            return;
        }
}

/* ---- frame and lifetime ---------------------------------------------------- */

double abl_advance_actor(World& w, Actor& a, double now)
{
    double next = __builtin_inf();
    for (Activation& act : a.activations) {
        if (act.auto_end_time < 0) continue;
        if (act.auto_end_time <= now) {
            DeferredItem item = {};
            item.kind = kDeferAutoEnd;
            item.actor = a.handle;
            item.a = act.handle;
            act.auto_end_time = -1.0;
            defer(w, a, item);
        } else if (act.auto_end_time < next) {
            next = act.auto_end_time;
        }
    }
    return next;
}

void abl_actor_destroy(World& w, Actor& a)
{
    for (Activation& act : a.activations) {
        free_tags(w, act);
        w.activation_owner[index_of(act.handle)] = 0;
        w.activation_ids.free(act.handle);
    }
    for (const Grant& g : a.grants) {
        w.grant_owner[index_of(g.handle)] = 0;
        w.grant_ids.free(g.handle);
    }
    a.activations.clear();
    a.grants.clear();
}

/* ---- state ----------------------------------------------------------------- */
// AGRN: grant pool, u32 actor count, then per actor: handle, u32 grants, u32
// cues, the grants, the cue counts. AACV: activation pool, u32 actor count, then
// per actor: handle, u32 activations, the activations with their added tags.
// Fields are written one by one: no padding reaches a blob.

bool abl_state_save(const World& w, BlobWriter& out)
{
    uint32_t with_records = 0, with_activations = 0;
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d) {
        const Actor* a = actor_at(w, d);
        if (!a) continue;
        if (has_records(*a)) ++with_records;
        if (a->activations.size()) ++with_activations;
    }

    out.begin_chunk(kGrantChunk, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.grant_ids.save(out);
    out.put(with_records);
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d) {
        const Actor* a = actor_at(w, d);
        if (!a || !has_records(*a)) continue;
        out.put(a->handle);
        out.put(a->grants.size());
        out.put(a->cues.size());
        for (const Grant& g : a->grants) {
            out.put(g.handle);
            out.put(g.def->id);
            out.put(g.source_object);
            out.put(g.net_id);
            out.put(g.granted_by_effect);
            out.put(g.level);
            out.put(g.input_id);
            out.put(g.flags);
            out.put(g.input_pressed);
            out.put(g.removal_policy);
            out.put(g.dynamic_tags);
        }
        for (const CueCount& c : a->cues) {
            out.put(c.tag);
            out.put(c.count);
        }
    }
    out.end_chunk();

    out.begin_chunk(kActivationChunk, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.activation_ids.save(out);
    out.put(with_activations);
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d) {
        const Actor* a = actor_at(w, d);
        if (!a || !a->activations.size()) continue;
        out.put(a->handle);
        out.put(a->activations.size());
        for (const Activation& act : a->activations) {
            out.put(act.handle);
            out.put(act.grant);
            out.put(act.pkey.current);
            out.put(act.pkey.base);
            out.put(act.pkey.flags);
            out.put(act.mode);
            out.put(act.flags);
            out.put(act.start_time);
            out.put(act.auto_end_time);
            out.put(act.trigger);
            out.put(act.owned_count);
            out.put(act.blocked_count);
            out.write(act.tags, (uint64_t(act.owned_count) + act.blocked_count) * sizeof(uint32_t));
        }
    }
    out.end_chunk();
    return out.ok();
}

namespace {

#define READ(field)                                  \
    do {                                             \
        const ages_result rr = r.get(&(field));      \
        if (rr < 0) return rr;                       \
    } while (0)

ages_result load_grants(World& w, BlobReader& r)
{
    ages_result res = w.grant_ids.load(r);
    if (res < 0) return res;
    if (!w.grant_owner.resize(w.grant_ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint64_t& owner : w.grant_owner) owner = 0;
    uint32_t actors = 0, total = 0;
    READ(actors);
    for (uint32_t i = 0; i < actors; ++i) {
        uint64_t handle = 0;
        uint32_t grants = 0, cues = 0;
        READ(handle);
        READ(grants);
        READ(cues);
        Actor* a = actor_from(w, handle);
        if (!a || a->grants.size()) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < grants; ++k) {
            Grant g = {};
            uint64_t def = 0;
            READ(g.handle);
            READ(def);
            READ(g.source_object);
            READ(g.net_id);
            READ(g.granted_by_effect);
            READ(g.level);
            READ(g.input_id);
            READ(g.flags);
            READ(g.input_pressed);
            READ(g.removal_policy);
            READ(g.dynamic_tags);
            g.def = w.ctx->find(def, AGES_AB_ASSET_ABILITY);
            if (!g.def || !w.grant_ids.valid(g.handle) || w.grant_owner[index_of(g.handle)] || !isfinite(g.level) ||
                g.dynamic_tags.count > AGES_TAG_SET_MAX)
                return AGES_ERR_CORRUPT_DATA;
            w.grant_owner[index_of(g.handle)] = handle;
            if (!a->grants.push(g)) return AGES_ERR_OUT_OF_MEMORY;
            ++total;
        }
        a->cues.clear();
        for (uint32_t k = 0; k < cues; ++k) {
            CueCount c = {};
            READ(c.tag);
            READ(c.count);
            if (c.count <= 0 || c.tag == AGES_TAG_NONE) return AGES_ERR_CORRUPT_DATA;
            if (!a->cues.push(c)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    // Every live handle must belong to someone.
    return total == w.grant_ids.size() && !r.remaining() ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result load_activations(World& w, BlobReader& r)
{
    ages_result res = w.activation_ids.load(r);
    if (res < 0) return res;
    if (!w.activation_owner.resize(w.activation_ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint64_t& owner : w.activation_owner) owner = 0;
    uint32_t actors = 0, total = 0;
    READ(actors);
    for (uint32_t i = 0; i < actors; ++i) {
        uint64_t handle = 0;
        uint32_t count = 0;
        READ(handle);
        READ(count);
        Actor* a = actor_from(w, handle);
        if (!a || a->activations.size()) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < count; ++k) {
            Activation act = {};
            READ(act.handle);
            READ(act.grant);
            READ(act.pkey.current);
            READ(act.pkey.base);
            READ(act.pkey.flags);
            READ(act.mode);
            READ(act.flags);
            READ(act.start_time);
            READ(act.auto_end_time);
            READ(act.trigger);
            uint32_t owned = 0, blocked = 0;
            READ(owned);
            READ(blocked);
            Actor* grant_actor = nullptr;
            Grant* g = grant_find(w, act.grant, &grant_actor);
            const uint64_t tags = uint64_t(owned) + blocked;
            if (!g || grant_actor != a || !w.activation_ids.valid(act.handle) ||
                w.activation_owner[index_of(act.handle)] || !isfinite(act.start_time) ||
                !isfinite(act.auto_end_time) || tags > r.remaining() / sizeof(uint32_t) ||
                act.trigger.instigator_tags.count > AGES_TAG_SET_MAX ||
                act.trigger.target_tags.count > AGES_TAG_SET_MAX)
                return AGES_ERR_CORRUPT_DATA;
            if (tags) {
                act.tags = w.ctx->host.alloc<uint32_t>(tags, AGES_MEM_STATE);
                if (!act.tags) return AGES_ERR_OUT_OF_MEMORY;
                res = r.read(act.tags, tags * sizeof(uint32_t));
                act.owned_count = owned;
                act.blocked_count = blocked;
            }
            if (res < 0 || !a->activations.push(act)) {
                free_tags(w, act);
                return res < 0 ? res : AGES_ERR_OUT_OF_MEMORY;
            }
            w.activation_owner[index_of(act.handle)] = handle;
            ++g->active_count;
            ++total;
            if (act.auto_end_time >= 0 && act.auto_end_time < a->next_due) a->next_due = act.auto_end_time;
        }
    }
    return total == w.activation_ids.size() && !r.remaining() ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

#undef READ

}  // namespace

ages_result abl_state_load(World& w, BlobReader& r, const ages_state_chunk& chunk)
{
    if (chunk.tag != kGrantChunk && chunk.tag != kActivationChunk) return AGES_ERR_NOT_FOUND;
    if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
    return chunk.tag == kGrantChunk ? load_grants(w, r) : load_activations(w, r);
}

/* ---- debug ----------------------------------------------------------------- */

void abl_debug_json(const World& w, const Actor& a, JsonWriter& json)
{
    json.begin_array("grants");
    for (const Grant& g : a.grants) {
        json.begin_object();
        json.integer("handle", g.handle);
        json.integer("def", g.def->id);
        json.number("level", g.level);
        json.number("input", g.input_id);
        json.integer("active", uint64_t(g.active_count > 0 ? g.active_count : 0));
        json.integer("flags", g.flags);
        json.integer("effect", g.granted_by_effect);
        json.end_object();
    }
    json.end_array();
    json.begin_array("activations");
    for (const Activation& act : a.activations) {
        json.begin_object();
        json.integer("handle", act.handle);
        json.integer("grant", act.grant);
        json.number("mode", act.mode);
        json.integer("flags", act.flags);
        json.number("time_active", ability_now(w) - act.start_time);
        json.number("auto_end_in", act.auto_end_time < 0 ? -1.0 : act.auto_end_time - ability_now(w));
        json.end_object();
    }
    json.end_array();
}

}  // namespace ab
}  // namespace ages
