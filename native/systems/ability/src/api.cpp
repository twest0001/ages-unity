// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The core entries of ages_ability_api: argument checks around the runtime.
// Abilities and networking fill their own entries.
#include <string.h>

#include "../epic/src/aggregator.hpp"
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kMaxWorlds = 1024;

bool finite_value(float v) { return v - v == 0.0f; }

bool framing(const Context& ctx)
{
    for (const World* w : ctx.worlds)
        if (w && w->in_frame) return true;
    return false;
}

// Looks the world up; mutators are rejected between frame_begin and frame_end.
ages_result open_world(ages_plugin_ctx* ctx, ages_ab_world world, bool mutates, World** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out = world_from(ctx, world);
    if (!*out) return AGES_ERR_NOT_FOUND;
    return mutates && (*out)->in_frame ? AGES_ERR_STATE : AGES_OK;
}

ages_result open_actor(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, bool mutates, World** w, Actor** a)
{
    const ages_result r = open_world(ctx, world, mutates, w);
    if (r != AGES_OK) return r;
    *a = actor_from(**w, actor.id);
    return *a ? AGES_OK : AGES_ERR_NOT_FOUND;
}

ages_result open_effect(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, bool mutates, World** w,
                        ActiveEffect** e)
{
    const ages_result r = open_world(ctx, world, mutates, w);
    if (r != AGES_OK) return r;
    *e = effect_from(**w, effect.id);
    return *e ? AGES_OK : AGES_ERR_NOT_FOUND;
}

// After a mutator: run what it queued and free what it removed.
void finish(World& w)
{
    run_queue(w);
    effects_collect(w);
}

/* ---- assets ---------------------------------------------------------------- */
ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return framing(ctx->c) ? AGES_ERR_STATE : assets_register(ctx->c, blob, size);
}
ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return framing(ctx->c) ? AGES_ERR_STATE : assets_unregister(ctx->c, id);
}
ages_result AGES_CALL assets_link(ages_plugin_ctx* ctx, uint32_t flags)
{
    return ctx ? assets_link_all(ctx->c, flags) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL calc_bind_native(ages_plugin_ctx* ctx, uint64_t id, ages_ab_calc_native_fn fn, void* user)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return framing(ctx->c) ? AGES_ERR_STATE : assets_bind_native(ctx->c, id, fn, user);
}

/* ---- worlds and actors ----------------------------------------------------- */
ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_ab_world_desc* desc, ages_ab_world* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof *desc || desc->version != AGES_AB_WORLD_DESC_VERSION
        || desc->net_mode < AGES_AB_NET_STANDALONE || desc->net_mode > AGES_AB_NET_CLIENT)
        return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    const uint64_t id = c.world_ids.size() < kMaxWorlds ? c.world_ids.alloc() : 0;
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t i = HandlePool::index(id);
    ages_ab_world_desc copy = *desc;
    copy.size = sizeof copy;
    World* w = i < c.worlds.size() || c.worlds.resize(i + 1) ? world_new(c, id, copy) : nullptr;
    if (!w) {
        c.world_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c.worlds[i] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_ab_world world)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    if (w->in_range) return AGES_ERR_STATE;
    Context& c = ctx->c;
    c.worlds[HandlePool::index(world.id)] = nullptr;
    world_destroy_all(*w);
    c.host.destroy(w);
    c.world_ids.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL actors_create(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_actor_desc* descs,
                                    uint32_t count, ages_ab_actor* out)
{
    World* w;
    const ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && (!descs || !out)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_actor_desc& d = descs[i];
        if (!w->ctx->find(d.schema, AGES_AB_ASSET_SCHEMA)) return AGES_ERR_NOT_FOUND;
        if (!finite_value(d.level) || d.net_role < AGES_AB_ROLE_AUTHORITY || d.net_role > AGES_AB_ROLE_SIMULATED
            || d.initial_tags.count > AGES_TAG_SET_MAX)
            return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_actor_desc& d = descs[i];
        const uint64_t id = w->actor_ids.alloc();
        Actor* a = id ? actor_new(*w, id, *w->ctx->find(d.schema, AGES_AB_ASSET_SCHEMA)) : nullptr;
        if (!a) {
            if (id) w->actor_ids.free(id);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        a->user = d.user;
        a->net_id = d.net_id;
        a->owner_peer = d.owner_peer;
        a->level = d.level;
        a->role = d.net_role;
        a->flags = d.flags;
        if (!actor_init_attributes(*w, *a)) return AGES_ERR_OUT_OF_MEMORY;
        uint32_t ids[AGES_TAG_SET_MAX];
        const uint32_t n = sorted_ids(d.initial_tags, ids);
        for (uint32_t k = 0; k < n; ++k) actor_tags_add(*w, *a, ids[k], 1, true);
        actor_tags_process(*w, *a);
        net_mark_dirty(*w, *a);
        out[i].id = id;
    }
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL actors_destroy(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_actor* actors, uint32_t count)
{
    World* w;
    ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !actors) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = actor_from(*w, actors[i].id);
        if (!a) {
            r = AGES_ERR_NOT_FOUND;
            continue;
        }
        abl_actor_destroy(*w, *a);
        effects_destroy_all(*w, *a);
        w->actors[HandlePool::index(a->handle)] = nullptr;
        w->actor_ids.free(a->handle);
        actor_free(*w, a);
    }
    finish(*w);
    return r;
}

ages_result AGES_CALL actor_set_level(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, float level,
                                      uint32_t reset_bases)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, true, &w, &a);
    if (r != AGES_OK) return r;
    if (!finite_value(level)) return AGES_ERR_INVALID_ARG;
    a->level = level;
    if (reset_bases) {
        const SchemaLink& s = schema_of(*a);
        for (const uint32_t c : s.order)
            attr_set_base(*w, *a, c, scalable_value(*w->ctx, s.attributes[c].default_value, level), 0);
        attr_flush(*w, *a, 0);
    }
    net_mark_dirty(*w, *a);
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL actor_info(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, ages_ab_actor_info* out)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    ages_ab_actor_info info = {};
    info.size = sizeof info;
    info.version = AGES_AB_ACTOR_INFO_VERSION;
    info.schema = a->schema->id;
    info.user = a->user;
    info.net_id = a->net_id;
    info.level = a->level;
    info.net_role = a->role;
    info.attribute_count = a->base.size();
    info.effect_count = a->effects.size();
    info.grant_count = a->grants.size();
    info.activation_count = a->activations.size();
    *out = info;
    return AGES_OK;
}

/* ---- attributes ------------------------------------------------------------ */
ages_result AGES_CALL attributes_set_base(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_attr_write* writes,
                                          uint32_t count)
{
    World* w;
    ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !writes) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = actor_from(*w, writes[i].actor.id);
        const int32_t c = a ? attr_index(*a, writes[i].attribute) : -1;
        if (c < 0) {
            r = AGES_ERR_NOT_FOUND;
        } else if (!finite_value(writes[i].value)) {
            r = AGES_ERR_INVALID_ARG;
        } else {
            attr_set_base(*w, *a, uint32_t(c), writes[i].value, 0);
            attr_flush(*w, *a, 0);
        }
    }
    finish(*w);
    return r;
}

ages_result AGES_CALL attributes_read(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_attr_ref* refs,
                                      uint32_t count, float* current, float* base)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    if (count && !refs) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const Actor* a = actor_from(*w, refs[i].actor.id);
        const int32_t c = a ? attr_index(*a, refs[i].attribute) : -1;
        if (current) current[i] = c < 0 ? __builtin_nanf("") : a->current[uint32_t(c)];
        if (base) base[i] = c < 0 ? __builtin_nanf("") : a->base[uint32_t(c)];
    }
    return AGES_OK;
}

ages_result AGES_CALL attributes_read_column(ages_plugin_ctx* ctx, ages_ab_world world, uint32_t attribute,
                                             const ages_ab_actor* actors, uint32_t count, float* current, float* base)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    if (count && !actors) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const Actor* a = actor_from(*w, actors[i].id);
        const int32_t c = a ? attr_index(*a, attribute) : -1;
        if (current) current[i] = c < 0 ? __builtin_nanf("") : a->current[uint32_t(c)];
        if (base) base[i] = c < 0 ? __builtin_nanf("") : a->base[uint32_t(c)];
    }
    return AGES_OK;
}

ages_result AGES_CALL attribute_mods(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t attribute,
                                     ages_ab_mod_info* out, uint32_t capacity, uint32_t* out_count)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    const int32_t c = attr_index(*a, attribute);
    if (c < 0) return AGES_ERR_NOT_FOUND;
    const uint32_t n = aggregator_describe(*w, *a, uint32_t(c), out, out ? capacity : 0);
    if (out_count) *out_count = n;
    return n > (out ? capacity : 0) ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

/* ---- tags ------------------------------------------------------------------ */
ages_result AGES_CALL tags_add_loose(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_tag_delta* deltas,
                                     uint32_t count)
{
    World* w;
    ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !deltas) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = actor_from(*w, deltas[i].actor.id);
        if (!a) {
            r = AGES_ERR_NOT_FOUND;
            continue;
        }
        actor_tags_add(*w, *a, deltas[i].tag, deltas[i].delta, true);
        actor_tags_process(*w, *a);
        run_queue(*w);
    }
    finish(*w);
    return r;
}

ages_result AGES_CALL tags_read(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t flags,
                                uint32_t* out_ids, int32_t* out_counts, uint32_t capacity, uint32_t* out_count)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    const bool expanded = (flags & AGES_AB_TAGS_WITH_PARENTS) != 0;
    const tags::Span set = expanded ? a->tags.expanded_tags() : a->tags.explicit_tags();
    if (out_count) *out_count = set.count;
    for (uint32_t i = 0; i < set.count && i < capacity; ++i) {
        if (out_ids) out_ids[i] = set.ids[i];
        if (out_counts) out_counts[i] = expanded ? a->tags.count(set.ids[i]) : a->tags.explicit_count(set.ids[i]);
    }
    return set.count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL tags_count(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t tag,
                                 int32_t* out)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = a->tags.count(tag);
    return AGES_OK;
}

ages_result AGES_CALL tags_query(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, const void* query,
                                 uint64_t size, int32_t* out)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    if (!query || !out) return AGES_ERR_INVALID_ARG;
    const ages_result valid = tags::query_validate(query, size);
    if (valid != AGES_OK) return valid;
    *out = tags::query_eval(query, a->tags.explicit_tags(), a->tags.expanded_tags()) ? 1 : 0;
    return AGES_OK;
}

ages_result AGES_CALL watches_set(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_watch* watches, uint32_t count)
{
    World* w;
    ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !watches) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_watch& x = watches[i];
        Actor* a = actor_from(*w, x.actor.id);
        if (!a || x.kind < AGES_AB_WATCH_ATTRIBUTE || x.kind > AGES_AB_WATCH_ALL_TAGS) {
            r = a ? AGES_ERR_INVALID_ARG : AGES_ERR_NOT_FOUND;
            continue;
        }
        const uint32_t key = x.kind >= AGES_AB_WATCH_ALL_ATTRIBUTES ? 0 : x.key;
        uint32_t k = 0;
        while (k < a->watches.size() && !(a->watches[k].kind == x.kind && a->watches[k].key == key)) ++k;
        if (x.enable) {
            if (k < a->watches.size()) ++a->watches[k].count;
            else if (!a->watches.push(Watch{x.kind, key, 1})) r = AGES_ERR_OUT_OF_MEMORY;
        } else if (k < a->watches.size() && --a->watches[k].count <= 0) {
            a->watches.remove_at(k);
        }
    }
    return r;
}

/* ---- effects --------------------------------------------------------------- */
bool spec_finite(const ages_ab_effect_spec& s)
{
    if (!finite_value(s.level) || !finite_value(s.ability_level)) return false;
    for (uint32_t i = 0; i < s.sbc_count && i < 4; ++i)
        if (!finite_value(s.sbc_values[i])) return false;
    return true;
}

// A batch visits many actors, each in a dozen separate heap blocks, and waiting
// for them one after another costs more than the work. While item `i` is handled,
// load what later items will need, one pointer hop per stage.
void prefetch_apply(World& w, const ages_ab_effect_spec* specs, uint32_t i, uint32_t count)
{
    // By slot, unchecked: validating would read the actor now. A stale handle only
    // loads some other live actor early.
    const auto ahead = [&](uint32_t by) -> const Actor* {
        if (i + by >= count) return nullptr;
        const uint32_t slot = HandlePool::index(specs[i + by].target.id);
        return slot < w.actors.size() ? w.actors[slot] : nullptr;
    };
    // The effects the pool will hand out next are cold if they were used before.
    const uint32_t spare = w.spare_effects.size();
    if (spare > 4) {
        const char* p = reinterpret_cast<const char*>(w.spare_effects[spare - 5]);
        for (size_t at = 0; at < sizeof(ActiveEffect); at += 64) __builtin_prefetch(p + at, 1);
        __builtin_prefetch(w.spare_effects[spare - 3]->data.data(), 1);
    }
    if (const Actor* a = ahead(12)) prefetch_lines(a, sizeof(Actor));
    if (const Actor* a = ahead(9)) {
        __builtin_prefetch(a->effects.data());
        __builtin_prefetch(a->mods.data(), 1);
        __builtin_prefetch(a->base.data(), 1);
        __builtin_prefetch(a->current.data(), 1);
        __builtin_prefetch(a->dirty.data(), 1);
        __builtin_prefetch(a->tags.explicit_tags().ids);
        __builtin_prefetch(a->tags.expanded_tags().ids);
    }
    if (const Actor* a = ahead(6)) {
        for (const ActiveEffect* e : a->effects) __builtin_prefetch(e);  // the hot first line only
        prefetch_lines(a->mods.data(), size_t(a->mods.size()) * sizeof(AggMod));
    }
}

ages_result AGES_CALL apply(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_effect_spec* specs, uint32_t count,
                            ages_ab_apply_result* out)
{
    World* w;
    const ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !specs) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        prefetch_apply(*w, specs, i, count);
        ages_ab_apply_result result = {{0}, AGES_AB_APPLY_INVALID, 0};
        if (spec_finite(specs[i])) result = effects_apply(*w, specs[i]);
        if (out) out[i] = result;
        run_queue(*w);
    }
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL remove(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_effect_remove* removes,
                             uint32_t count)
{
    World* w;
    ages_result r = open_world(ctx, world, true, &w);
    if (r != AGES_OK) return r;
    if (count && !removes) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        if (!effects_remove(*w, removes[i].effect.id, removes[i].stacks, false)) r = AGES_ERR_NOT_FOUND;
        run_queue(*w);
    }
    finish(*w);
    return r;
}

ages_result AGES_CALL remove_matching(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                      const ages_ab_effect_filter* filter, int32_t stacks, uint32_t* out_removed)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, true, &w, &a);
    if (r != AGES_OK) return r;
    if (!filter) return AGES_ERR_INVALID_ARG;
    const uint32_t n = effects_remove_matching(*w, *a, *filter, stacks);
    if (out_removed) *out_removed = n;
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL set_level(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, float level)
{
    World* w;
    ActiveEffect* e;
    const ages_result r = open_effect(ctx, world, effect, true, &w, &e);
    if (r != AGES_OK) return r;
    if (!finite_value(level)) return AGES_ERR_INVALID_ARG;
    effects_set_level(*w, *e, level);
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL set_inhibited(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, int32_t inhibited)
{
    World* w;
    ActiveEffect* e;
    const ages_result r = open_effect(ctx, world, effect, true, &w, &e);
    if (r != AGES_OK) return r;
    Actor* a = actor_from(*w, e->spec.target.id);
    effects_set_inhibited(*w, *e, inhibited != 0);
    if (a) actor_tags_process(*w, *a);
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL shift_time(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, float seconds)
{
    World* w;
    ActiveEffect* e;
    const ages_result r = open_effect(ctx, world, effect, true, &w, &e);
    if (r != AGES_OK) return r;
    if (!finite_value(seconds)) return AGES_ERR_INVALID_ARG;
    effects_shift_time(*w, *e, seconds);
    finish(*w);
    return AGES_OK;
}

ages_result AGES_CALL info(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, ages_ab_effect_info* out)
{
    World* w;
    ActiveEffect* e;
    const ages_result r = open_effect(ctx, world, effect, false, &w, &e);
    if (r != AGES_OK) return r;
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    effects_info(*w, *e, out);
    return AGES_OK;
}

ages_result AGES_CALL list(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                           const ages_ab_effect_filter* filter, ages_ab_effect* out, uint32_t capacity,
                           uint32_t* out_count)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    uint32_t n = 0;
    for (const ActiveEffect* e : a->effects) {
        if (filter && !effects_matches(*w, *e, *filter)) continue;
        if (out && n < capacity) out[n].id = e->handle;
        ++n;
    }
    if (out_count) *out_count = n;
    return n > (out ? capacity : 0) ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL time_remaining(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                     const ages_ab_effect_filter* filter, float* out_remaining, float* out_duration)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    float best = 0.0f, duration = 0.0f;
    bool found = false;
    for (const ActiveEffect* e : a->effects) {
        if (filter && !effects_matches(*w, *e, *filter)) continue;
        const float left = effects_time_remaining(*w, *e);
        if (!found || left < 0.0f || (best >= 0.0f && left > best)) {
            best = left;
            duration = e->duration;
        }
        found = true;
    }
    if (out_remaining) *out_remaining = best;
    if (out_duration) *out_duration = duration;
    return AGES_OK;
}

/* ---- frame and events ------------------------------------------------------ */
ages_result AGES_CALL begin(ages_plugin_ctx* ctx, ages_ab_world world, float dt, uint32_t* out_ranges)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    return r != AGES_OK ? r : frame_begin(*w, dt, out_ranges);
}

ages_result AGES_CALL advance_range(ages_plugin_ctx* ctx, ages_ab_world world, uint32_t from, uint32_t to, uint32_t)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    return r != AGES_OK ? r : frame_range(*w, from, to);
}

ages_result AGES_CALL end(ages_plugin_ctx* ctx, ages_ab_world world)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    return r != AGES_OK ? r : frame_end(*w);
}

ages_result AGES_CALL step(ages_plugin_ctx* ctx, ages_ab_world world, float dt)
{
    World* w;
    ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    uint32_t ranges = 0;
    r = frame_begin(*w, dt, &ranges);
    if (r != AGES_OK) return r;
    r = frame_range(*w, 0, ranges);
    const ages_result ended = frame_end(*w);
    return r != AGES_OK ? r : ended;
}

ages_result AGES_CALL events_get(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_event** out, uint64_t* count)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    if (!out || !count) return AGES_ERR_INVALID_ARG;
    *out = w->events.data();
    *count = w->events.size();
    return AGES_OK;
}

ages_result AGES_CALL events_consume(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t count)
{
    World* w;
    const ages_result r = open_world(ctx, world, false, &w);
    if (r != AGES_OK) return r;
    if (w->in_range) return AGES_ERR_STATE;
    if (count > w->events.size()) return AGES_ERR_INVALID_ARG;
    const uint32_t n = uint32_t(count), left = w->events.size() - n;
    if (n && left) memmove(w->events.data(), w->events.data() + n, size_t(left) * sizeof(ages_ab_event));
    w->events.resize(left);
    return AGES_OK;
}

ages_result AGES_CALL debug_actor_json(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                       const ages_writer* out)
{
    World* w;
    Actor* a;
    const ages_result r = open_actor(ctx, world, actor, false, &w, &a);
    if (r != AGES_OK) return r;
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    return debug_actor(*w, *a, out);
}

}  // namespace

void api_fill_core(ages_ability_api& api)
{
    api.asset_register = asset_register;
    api.asset_unregister = asset_unregister;
    api.assets_link = assets_link;
    api.calc_bind_native = calc_bind_native;
    api.world_create = world_create;
    api.world_destroy = world_destroy;
    api.actors_create = actors_create;
    api.actors_destroy = actors_destroy;
    api.actor_set_level = actor_set_level;
    api.actor_info = actor_info;
    api.attributes_set_base = attributes_set_base;
    api.attributes_read = attributes_read;
    api.attributes_read_column = attributes_read_column;
    api.attribute_mods = attribute_mods;
    api.tags_add_loose = tags_add_loose;
    api.tags_read = tags_read;
    api.tags_count = tags_count;
    api.tags_query = tags_query;
    api.watches_set = watches_set;
    api.effects_apply = apply;
    api.effects_remove = remove;
    api.effects_remove_matching = remove_matching;
    api.effect_set_level = set_level;
    api.effect_set_inhibited = set_inhibited;
    api.effect_shift_time = shift_time;
    api.effect_info = info;
    api.effects_list = list;
    api.effects_time_remaining = time_remaining;
    api.frame_begin = begin;
    api.frame_advance_range = advance_range;
    api.frame_end = end;
    api.frame_step = step;
    api.events_get = events_get;
    api.events_consume = events_consume;
    api.debug_actor_json = debug_actor_json;
}

}  // namespace ab
}  // namespace ages
