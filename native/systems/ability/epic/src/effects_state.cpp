// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h (FActiveGameplayEffect, FGameplayEffectSpec serialization);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp (PostReplicatedAdd, PostReplicatedChange,
//            RecomputeStartWorldTime)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Active effects as bytes: save/load, replication records and rebuild.
#include "effects_internal.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kSavedFlags =
    kEffectInhibited | kEffectPredicted | kEffectReplicated | kEffectLiveSource | kEffectLiveTarget;
constexpr uint32_t kEffectRelink = 256u;  // definition changed: reshape before the next rebuild

bool finite_value(double v) { return v - v == 0.0; }

bool spec_ok(const ages_ab_effect_spec& s)
{
    return s.stack_count > 0 && s.sbc_count <= 4 && s.dynamic_asset_tags.count <= AGES_TAG_SET_MAX
        && s.dynamic_granted_tags.count <= AGES_TAG_SET_MAX && finite_value(s.level) && finite_value(s.ability_level);
}

struct Header {  // everything but handles, spec and arrays
    double start_time, next_period, period_origin;
    uint64_t period_count, start_seq, order_seq, frame_stamp;
    uint32_t frame_execs, flags;
    float duration, period;
    int32_t parent_stacks;
    uint32_t src_explicit, src_expanded, src_actor, mags, caps;
};
static_assert(sizeof(Header) == 96, "no padding");

Header header_of(const ActiveEffect& e)
{
    return Header{e.start_time, e.next_period, e.period_origin, e.period_count, e.start_seq, e.order_seq,
                  e.frame_stamp, e.frame_execs, e.flags & kSavedFlags, e.duration, e.period, e.parent_stacks,
                  e.src_explicit, e.src_expanded, e.src_actor, e.mags, e.caps};
}

void apply_header(ActiveEffect& e, const Header& h)
{
    e.start_time = h.start_time;
    e.next_period = h.next_period;
    e.period_origin = h.period_origin;
    e.period_count = h.period_count;
    e.start_seq = h.start_seq;
    e.order_seq = h.order_seq;
    e.frame_stamp = h.frame_stamp;
    e.frame_execs = h.frame_execs;
    e.flags = h.flags & kSavedFlags;
    e.duration = h.duration;
    e.period = h.period;
    e.parent_stacks = h.parent_stacks;
    e.src_explicit = h.src_explicit;
    e.src_expanded = h.src_expanded;
    e.src_actor = h.src_actor;
    e.mags = h.mags;
    e.caps = h.caps;
}

bool header_ok(const Header& h, uint64_t remaining)
{
    const uint64_t words = uint64_t(h.src_explicit) + h.src_expanded + h.src_actor + h.mags + h.caps;
    return words <= remaining / 4 && finite_value(h.start_time) && finite_value(h.next_period)
        && finite_value(h.period_origin) && finite_value(h.duration) && finite_value(h.period) && h.period >= 0.0f
        && (h.period == 0.0f || h.period > 1e-6f);
}

// Make the data layout match the definition. True if it did already.
bool conform(ActiveEffect& e)
{
    const uint32_t mags = effect_def(*e.def).magnitudes.count;
    const uint32_t caps = linked_effect(*e.def).slots.size();
    if (e.mags == mags && e.caps == caps) return true;
    e.mags = mags;
    e.caps = caps;
    e.data.resize(e.tag_words());
    e.data.resize(e.tag_words() + mags + caps);
    return false;
}

void reshape(World& w, Actor& a, ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const LinkedEffect& l = linked_effect(*e.def);
    e.flags &= ~(kEffectRelink | kEffectLiveSource | kEffectLiveTarget);
    if (l.live_source) e.flags |= kEffectLiveSource;
    if (l.live_target) e.flags |= kEffectLiveTarget;
    const bool same_shape = conform(e);
    if (e.flags & kEffectReplicated) return;  // the server's values stand
    Actor* source = e.spec.source.id == a.handle ? &a : actor_from(w, e.spec.source.id);
    for (uint32_t i = 0; i < l.slots.size() && i < e.caps; ++i) {
        const CaptureSlot& s = l.slots[i];
        if (s.snapshot && same_shape) continue;
        const Actor* from = s.source == AGES_AB_CAPTURE_SOURCE ? source : &a;
        if (from) e.captured()[i] = capture_value(*from, e, s);
    }
    for (uint32_t i = 0; i < d.magnitudes.count && i < e.mags; ++i) e.mag_values()[i] = read_magnitude(w, e, i);
    if (d.duration_policy == AGES_AB_DURATION_HAS) e.duration = effect_duration(w, e, 0.0f);
    else if (d.duration_policy == AGES_AB_DURATION_INFINITE) e.duration = -1.0f;
    const float period = d.duration_policy == AGES_AB_DURATION_INSTANT ? 0.0f
        : scalable_value(*w.ctx, d.period, e.spec.level);
    const float new_period = period > 1e-6f ? period : 0.0f;
    if (new_period != e.period) {
        e.period = new_period;
        if (new_period > 0.0f) effect_reset_period(e, now_of(w));
    }
}

// A saved effect: a mask, the fields every effect has, then only what differs
// from the defaults. The target is the owning actor. Saving 10,000 actors with
// four effects each must stay small, so the spec is not written as a struct.
enum : uint32_t {
    kHasSource = 1u << 0,  // a source other than the target
    kHasCauser = 1u << 1,
    kHasSourceObject = 1u << 2,
    kHasAbility = 1u << 3,
    kHasActivation = 1u << 4,
    kHasLevel = 1u << 5,  // level != 1
    kHasAbilityLevel = 1u << 6,
    kHasStacks = 1u << 7,  // stack_count != 1
    kHasSpecFlags = 1u << 8,
    kHasKey = 1u << 9,
    kHasPlace = 1u << 10,  // origin or normal
    kHasSbc = 1u << 11,
    kHasAssetTags = 1u << 12,
    kHasGrantedTags = 1u << 13,
    kHasParent = 1u << 14,
    kHasPeriod = 1u << 15,
    kHasSourceTags = 1u << 16,
    kHasParentStacks = 1u << 17,
    kHasExecs = 1u << 18,
    kHasChildren = 1u << 19,
    kHasGrants = 1u << 20,
    kKnownMask = (1u << 21) - 1
};
constexpr uint64_t kMinRecord = 8 + 8 + 4 + 4 + 8 + 8 + 8 + 4 + 4 + 4;

bool any_bytes(const void* p, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i)
        if (b[i]) return true;
    return false;
}

// The fixed fields of one record, gathered so the blob takes one write.
struct Record {
    uint8_t bytes[512];
    uint32_t size = 0;
    void write(const void* data, uint64_t n)
    {
        if (n > sizeof bytes - size) return;  // cannot happen: the fields total less than 400
        memcpy(bytes + size, data, size_t(n));
        size += uint32_t(n);
    }
    template <class T>
    void put(const T& value)
    {
        write(&value, sizeof value);
    }
};

void put_tags(Record& out, const ages_tag_set& t)
{
    out.put(t.count);
    out.write(t.ids, uint64_t(t.count) * 4u);
}

bool get_tags(BlobReader& r, ages_tag_set& t)
{
    return r.get(&t.count) >= 0 && t.count <= AGES_TAG_SET_MAX && r.read(t.ids, uint64_t(t.count) * 4u) >= 0;
}

void save_effect(const ActiveEffect& e, BlobWriter& blob)
{
    const ages_ab_effect_spec& s = e.spec;
    uint32_t mask = 0;
    if (s.source.id != s.target.id) mask |= kHasSource;
    if (s.causer) mask |= kHasCauser;
    if (s.source_object) mask |= kHasSourceObject;
    if (s.ability_def) mask |= kHasAbility;
    if (s.activation.id) mask |= kHasActivation;
    if (s.level != 1.0f) mask |= kHasLevel;
    if (any_bytes(&s.ability_level, sizeof s.ability_level)) mask |= kHasAbilityLevel;
    if (s.stack_count != 1) mask |= kHasStacks;
    if (s.flags) mask |= kHasSpecFlags;
    if (any_bytes(&s.pkey, sizeof s.pkey)) mask |= kHasKey;
    if (any_bytes(&s.origin, sizeof s.origin) || any_bytes(&s.normal, sizeof s.normal)) mask |= kHasPlace;
    if (s.sbc_count) mask |= kHasSbc;
    if (s.dynamic_asset_tags.count) mask |= kHasAssetTags;
    if (s.dynamic_granted_tags.count) mask |= kHasGrantedTags;
    if (e.parent) mask |= kHasParent;
    if (e.period > 0.0f) mask |= kHasPeriod;
    if (e.tag_words()) mask |= kHasSourceTags;
    if (e.parent_stacks != -1) mask |= kHasParentStacks;
    if (e.frame_execs) mask |= kHasExecs;
    if (e.children.size()) mask |= kHasChildren;
    if (e.grants.size()) mask |= kHasGrants;

    Record out;
    out.put(e.handle);
    out.put(e.def->id);
    out.put(mask);
    out.put(uint32_t(e.flags & kSavedFlags));
    out.put(e.start_time);
    out.put(e.start_seq);
    out.put(e.order_seq);
    out.put(e.duration);
    out.put(e.mags);
    out.put(e.caps);
    if (mask & kHasSource) out.put(s.source.id);
    if (mask & kHasCauser) out.put(s.causer);
    if (mask & kHasSourceObject) out.put(s.source_object);
    if (mask & kHasAbility) out.put(s.ability_def);
    if (mask & kHasActivation) out.put(s.activation.id);
    if (mask & kHasLevel) out.put(s.level);
    if (mask & kHasAbilityLevel) out.put(s.ability_level);
    if (mask & kHasStacks) out.put(s.stack_count);
    if (mask & kHasSpecFlags) out.put(s.flags);
    if (mask & kHasKey) out.put(s.pkey);
    if (mask & kHasPlace) {
        out.put(s.origin);
        out.put(s.normal);
    }
    if (mask & kHasSbc) {
        out.put(s.sbc_count);
        out.write(s.sbc_tags, uint64_t(s.sbc_count) * 4u);
        out.write(s.sbc_values, uint64_t(s.sbc_count) * 4u);
    }
    if (mask & kHasAssetTags) put_tags(out, s.dynamic_asset_tags);
    if (mask & kHasGrantedTags) put_tags(out, s.dynamic_granted_tags);
    if (mask & kHasParent) out.put(e.parent);
    if (mask & kHasPeriod) {
        out.put(e.period);
        out.put(e.next_period);
        out.put(e.period_origin);
        out.put(e.period_count);
    }
    if (mask & kHasSourceTags) {
        out.put(e.src_explicit);
        out.put(e.src_expanded);
        out.put(e.src_actor);
    }
    if (mask & kHasParentStacks) out.put(e.parent_stacks);
    if (mask & kHasExecs) {
        out.put(e.frame_stamp);
        out.put(e.frame_execs);
    }
    blob.write(out.bytes, out.size);
    blob.write(e.data.data(), uint64_t(e.data.size()) * 4u);
    if (mask & kHasChildren) {
        blob.put(e.children.size());
        blob.write(e.children.data(), uint64_t(e.children.size()) * 8u);
    }
    if (mask & kHasGrants) {
        blob.put(e.grants.size());
        blob.write(e.grants.data(), uint64_t(e.grants.size()) * 8u);
    }
}

// Reads what follows the handle, definition and mask into a fresh instance.
ages_result load_effect(BlobReader& r, uint32_t mask, ActiveEffect& e)
{
    ages_ab_effect_spec& s = e.spec;
    s.source.id = s.target.id;
    s.level = 1.0f;
    s.stack_count = 1;
    bool ok = true;
    const auto get = [&](auto* value) { ok = ok && r.get(value) >= 0; };
    get(&e.flags);
    get(&e.start_time);
    get(&e.start_seq);
    get(&e.order_seq);
    get(&e.duration);
    get(&e.mags);
    get(&e.caps);
    if (mask & kHasSource) get(&s.source.id);
    if (mask & kHasCauser) get(&s.causer);
    if (mask & kHasSourceObject) get(&s.source_object);
    if (mask & kHasAbility) get(&s.ability_def);
    if (mask & kHasActivation) get(&s.activation.id);
    if (mask & kHasLevel) get(&s.level);
    if (mask & kHasAbilityLevel) get(&s.ability_level);
    if (mask & kHasStacks) get(&s.stack_count);
    if (mask & kHasSpecFlags) get(&s.flags);
    if (mask & kHasKey) get(&s.pkey);
    if (mask & kHasPlace) {
        get(&s.origin);
        get(&s.normal);
    }
    if (mask & kHasSbc) {
        get(&s.sbc_count);
        ok = ok && s.sbc_count <= 4 && r.read(s.sbc_tags, uint64_t(s.sbc_count) * 4u) >= 0
            && r.read(s.sbc_values, uint64_t(s.sbc_count) * 4u) >= 0;
    }
    if (mask & kHasAssetTags) ok = ok && get_tags(r, s.dynamic_asset_tags);
    if (mask & kHasGrantedTags) ok = ok && get_tags(r, s.dynamic_granted_tags);
    if (mask & kHasParent) get(&e.parent);
    if (mask & kHasPeriod) {
        get(&e.period);
        get(&e.next_period);
        get(&e.period_origin);
        get(&e.period_count);
    }
    if (mask & kHasSourceTags) {
        get(&e.src_explicit);
        get(&e.src_expanded);
        get(&e.src_actor);
    }
    if (mask & kHasParentStacks) get(&e.parent_stacks);
    if (mask & kHasExecs) {
        get(&e.frame_stamp);
        get(&e.frame_execs);
    }
    e.flags &= kSavedFlags;
    const uint64_t words = uint64_t(e.src_explicit) + e.src_expanded + e.src_actor + e.mags + e.caps;
    if (!ok || words > r.remaining() / 4 || !finite_value(e.start_time) || !finite_value(e.next_period)
        || !finite_value(e.period_origin) || !finite_value(e.duration) || !finite_value(e.period)
        || !(e.period == 0.0f || e.period > 1e-6f) || !spec_ok(s))
        return AGES_ERR_CORRUPT_DATA;
    ages_result res = r.read_array(&e.data, uint32_t(words));
    uint32_t n = 0;
    if (res >= 0 && (mask & kHasChildren)) res = r.get(&n) < 0 ? AGES_ERR_CORRUPT_DATA : r.read_array(&e.children, n);
    if (res >= 0 && (mask & kHasGrants)) res = r.get(&n) < 0 ? AGES_ERR_CORRUPT_DATA : r.read_array(&e.grants, n);
    return res;
}

}  // namespace

bool effects_save(const World& w, BlobWriter& out)
{
    w.effect_ids.save(out);
    for (uint32_t i = 0; i < w.actors.size(); ++i) {
        prefetch_effects(w, i);
        const Actor* a = w.actors[i];
        if (!a) continue;
        out.put(a->effects.size());
        for (const ActiveEffect* e : a->effects) save_effect(*e, out);
    }
    return out.ok();
}

ages_result effects_load(World& w, BlobReader& r)
{
    ages_result res = w.effect_ids.load(r);
    if (res < 0) return res;
    if (!w.effects.resize(w.effect_ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t total = 0;
    for (Actor* a : w.actors) {
        if (!a) continue;
        uint32_t count = 0;
        if (r.get(&count) < 0 || count > r.remaining() / kMinRecord) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < count; ++k, ++total) {
            uint64_t handle = 0, def_id = 0;
            uint32_t mask = 0;
            if (r.get(&handle) < 0 || r.get(&def_id) < 0 || r.get(&mask) < 0 || (mask & ~uint32_t(kKnownMask)))
                return AGES_ERR_CORRUPT_DATA;
            const Asset* def = w.ctx->find(def_id, AGES_AB_ASSET_EFFECT);
            const uint32_t slot = HandlePool::index(handle);
            if (!def || !w.effect_ids.valid(handle) || slot >= w.effects.size() || w.effects[slot])
                return AGES_ERR_CORRUPT_DATA;
            ActiveEffect* e = effect_pool_take(w);
            if (!e) return AGES_ERR_OUT_OF_MEMORY;
            w.effects[slot] = e;
            e->handle = handle;
            e->def = def;
            e->spec.def = def_id;
            e->spec.target.id = a->handle;
            res = load_effect(r, mask, *e);
            if (res < 0) return res;
            if (!conform(*e)) e->flags |= kEffectRelink;
            if (!a->effects.push(e)) return AGES_ERR_OUT_OF_MEMORY;
            if (e->order_seq > a->order_seq) a->order_seq = e->order_seq;
        }
    }
    return total == w.effect_ids.size() ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

void effects_relink_prepare(World& w)
{
    for (Actor* a : w.actors) {
        if (!a) continue;
        for (ActiveEffect* e : a->effects) {
            if (!e->def->pending) continue;
            e->flags |= kEffectRelink;
            if (!(e->flags & kEffectInhibited)) effect_cues_detach(w, *a, *e);
        }
        actor_tags_process(w, *a);
    }
}

void effects_mark_changed(World& w, uint64_t def)
{
    for (Actor* a : w.actors)
        if (a)
            for (ActiveEffect* e : a->effects)
                if (e->def->id == def) e->flags |= kEffectRelink;
}

void effects_rebuild(World& w)
{
    const tags::Dictionary& dict = w.ctx->dict;
    for (Actor* a : w.actors) {
        if (!a) continue;
        a->tags.clear();
        a->blocked.clear();
        a->changes.clear();
        a->dependents.clear();
        for (const TagCount& t : a->loose) a->tags.update(dict, t.tag, t.count, a->changes);
        for (const TagCount& t : a->blocked_loose) a->blocked.update(dict, t.tag, t.count, a->changes);
        a->mods.clear();
    }
    for (Actor* a : w.actors) {
        if (!a) continue;
        // Mods go back in the order they were first added.
        uint64_t done = 0;
        for (;;) {
            ActiveEffect* next = nullptr;
            for (ActiveEffect* e : a->effects)
                if (!(e->flags & kEffectInhibited) && e->order_seq > done && (!next || e->order_seq < next->order_seq))
                    next = e;
            if (!next) break;
            done = next->order_seq;
            effect_activate(w, *a, *next, true);
        }
        for (ActiveEffect* e : a->effects) effect_add_dependent(w, *e);
        a->changes.clear();
    }
}

void effects_relink(World& w)
{
    for (Actor* a : w.actors) {
        if (!a) continue;
        for (uint32_t i = 0; i < a->effects.size();) {
            ActiveEffect* e = a->effects[i];
            if (e->flags & kEffectRelink) {
                const bool instant = effect_def(*e->def).duration_policy == AGES_AB_DURATION_INSTANT;
                reshape(w, *a, *e);
                if (instant && !(e->flags & kEffectPredicted)) {
                    e->flags |= kEffectInhibited;  // its cues are already detached
                    effects_remove(w, e->handle, -1, false);
                } else if (!(e->flags & kEffectInhibited)) {
                    effect_cues_attach(w, *a, *e);
                }
            }
            if (i < a->effects.size() && a->effects[i] == e) ++i;
        }
    }
    effects_rebuild(w);
    for (Actor* a : w.actors) {
        if (!a) continue;
        for (uint32_t c = 0; c < a->dirty.size(); ++c) attr_mark_dirty(*a, c);
        for (uint32_t c = 0; c < a->base.size(); ++c)
            a->base[c] = schema_clamp(schema_of(*a), c, a->base[c], a->current.data());
        attr_flush(w, *a, 0);
    }
    effects_collect(w);
}

/* ---- replication ----------------------------------------------------------- */

bool effects_net_write(const World& w, const ActiveEffect& e, BlobWriter& out)
{
    const double now = now_of(w);
    ages_ab_effect_spec spec = e.spec;
    spec.target.id = 0;
    spec.source.id = 0;
    spec.activation.id = 0;
    Header h = header_of(e);
    h.start_time = now - e.start_time;  // elapsed
    h.next_period = e.period > 0.0f ? e.next_period - now : 0.0;
    h.period_origin = e.period > 0.0f ? now - e.period_origin : 0.0;
    h.start_seq = h.order_seq = h.frame_stamp = 0;
    h.frame_execs = 0;
    h.flags &= kEffectInhibited;
    h.parent_stacks = -1;
    out.put(e.def->id);
    out.put(spec);
    out.put(h);
    return out.write(e.data.data(), uint64_t(e.data.size()) * 4u);
}

uint64_t effects_net_read(World& w, Actor& a, uint64_t existing, BlobReader& r)
{
    uint64_t def_id = 0;
    ages_ab_effect_spec spec;
    Header h;
    if (r.get(&def_id) < 0 || r.get(&spec) < 0 || r.get(&h) < 0) return 0;
    const Asset* def = w.ctx->find(def_id, AGES_AB_ASSET_EFFECT);
    if (!def || !spec_ok(spec) || !header_ok(h, r.remaining())) return 0;
    const ages_ab_effect_def& d = effect_def(*def);
    if (h.mags != d.magnitudes.count || h.caps != linked_effect(*def).slots.size()) return 0;
    const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*def, d.modifiers);
    for (uint32_t i = 0; i < d.modifiers.count; ++i)
        if (attr_index(a, mods[i].attribute) < 0) return 0;
    Array<uint32_t> data(w.host, AGES_MEM_TEMP);
    if (r.read_array(&data, h.src_explicit + h.src_expanded + h.src_actor + h.mags + h.caps) < 0) return 0;

    const double now = now_of(w);
    const bool inhibited = (h.flags & kEffectInhibited) != 0;
    spec.def = def_id;
    spec.target.id = a.handle;
    spec.source.id = 0;
    spec.activation.id = 0;

    ActiveEffect* e = existing ? effect_from(w, existing) : nullptr;
    if (e && (e->def != def || e->spec.target.id != a.handle)) return 0;
    const bool fresh = !e;
    int32_t old_stacks = 0;
    if (fresh) {
        e = effect_store_new(w);
        if (!e || !a.effects.push(e)) return 0;
    } else {
        old_stacks = e->spec.stack_count;
        // Take the old tags and mods off; cues stay up while the effect does.
        if (!(e->flags & kEffectInhibited)) {
            aggregator_remove_effect(a, e);
            effect_tags(w, a, *e, -1);
        }
    }
    const bool was_inhibited = !fresh && (e->flags & kEffectInhibited);
    const uint64_t order = e->order_seq;
    e->def = def;
    e->spec = spec;
    const double elapsed = h.start_time, to_next = h.next_period, since_origin = h.period_origin;
    apply_header(*e, h);
    e->start_time = now - elapsed;
    e->next_period = now + to_next;
    e->period_origin = now - since_origin;
    e->order_seq = order;
    e->start_seq = w.frame_seq;
    e->parent_stacks = -1;
    e->flags = kEffectReplicated | (inhibited ? kEffectInhibited : 0u);
    if (!e->data.resize(data.size())) return 0;
    if (data.size()) memcpy(e->data.data(), data.data(), size_t(data.size()) * 4u);
    const uint64_t handle = e->handle;
    net_mark_dirty(w, a);

    if (fresh) {
        effect_emit(w, a, *e, AGES_AB_EV_EFFECT_APPLIED, e->spec.stack_count, 0, e->duration, e->spec.level);
        if (!inhibited) effect_activate(w, a, *e, false);
    } else {
        if (old_stacks != e->spec.stack_count)
            effect_emit(w, a, *e, AGES_AB_EV_EFFECT_STACK_CHANGED, e->spec.stack_count, old_stacks, 0.0f, 0.0f);
        if (was_inhibited != inhibited)
            effect_emit(w, a, *e, AGES_AB_EV_EFFECT_INHIBITION, inhibited ? 1 : 0, 0, 0.0f, 0.0f);
        if (!inhibited) {
            if (!order) e->order_seq = ++a.order_seq;
            add_mods(w, a, *e);
            effect_tags(w, a, *e, 1);
            if (was_inhibited) effect_cues_attach(w, a, *e);
        } else if (!was_inhibited) {
            effect_cues_detach(w, a, *e);
        }
    }
    attr_flush(w, a, handle);
    actor_tags_process(w, a);
    return handle;
}

}  // namespace ab
}  // namespace ages
