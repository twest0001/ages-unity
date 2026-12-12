// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World and actor lifetime.
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

World* world_from(ages_plugin_ctx* ctx, ages_ab_world world)
{
    if (!ctx || !ctx->c.world_ids.valid(world.id)) return nullptr;
    const uint32_t i = HandlePool::index(world.id);
    World* w = i < ctx->c.worlds.size() ? ctx->c.worlds[i] : nullptr;
    return w && w->handle == world.id ? w : nullptr;
}

Actor* actor_from(World& w, uint64_t actor)
{
    if (!w.actor_ids.valid(actor)) return nullptr;
    const uint32_t i = HandlePool::index(actor);
    Actor* a = i < w.actors.size() ? w.actors[i] : nullptr;
    return a && a->handle == actor ? a : nullptr;
}

World* world_new(Context& ctx, uint64_t handle, const ages_ab_world_desc& desc)
{
    World* w = ctx.host.create<World>(&ctx, ctx.host);
    if (!w) return nullptr;
    w->handle = handle;
    w->desc = desc;
    w->rng.seed(desc.seed);
    w->actor_ids.init(ctx.host);
    w->effect_ids.init(ctx.host, HandlePool::kDefaultMaxSlots, false);  // never walked in id order
    w->grant_ids.init(ctx.host);
    w->activation_ids.init(ctx.host);
    w->actors.reserve(desc.max_actors_hint < (1u << 20) ? desc.max_actors_hint : (1u << 20));
    return w;
}

Actor* actor_new(World& w, uint64_t handle, const Asset& schema)
{
    const uint32_t i = HandlePool::index(handle);
    if (i >= w.actors.size() && !w.actors.resize(i + 1)) return nullptr;
    Actor* a = w.host.create<Actor>(w.host);
    if (!a) return nullptr;
    a->handle = handle;
    a->schema = &schema;
    w.actors[i] = a;
    return a;
}

bool actor_init_attributes(World& w, Actor& a)
{
    const SchemaLink& s = schema_of(a);
    const uint32_t n = s.count;
    if (!a.base.resize(n) || !a.current.resize(n) || !a.dirty.resize(n)) return false;
    for (uint32_t c = 0; c < n; ++c)
        a.base[c] = a.current[c] = scalable_value(*w.ctx, s.attributes[c].default_value, a.level);
    for (const uint32_t c : s.order) a.base[c] = a.current[c] = schema_clamp(s, c, a.base[c], a.current.data());
    return true;
}

void actor_free(World& w, Actor* a)
{
    if (!a) return;
    w.host.destroy(a);
}

bool watched(const World&, const Actor& a, int32_t kind, uint32_t key)
{
    const int32_t all = kind == AGES_AB_WATCH_ATTRIBUTE ? AGES_AB_WATCH_ALL_ATTRIBUTES : AGES_AB_WATCH_ALL_TAGS;
    for (const Watch& x : a.watches)
        if (x.count > 0 && ((x.kind == kind && x.key == key) || x.kind == all)) return true;
    return false;
}

void world_destroy_all(World& w)
{
    net_world_destroy(w);
    for (Actor* a : w.actors) {
        if (!a) continue;
        abl_actor_destroy(w, *a);
        actor_free(w, a);
    }
    w.actors.clear();
    effect_pool_destroy(w);
    w.effects.clear();
    for (ActiveEffect* e : w.temps) w.host.destroy(e);
    w.temps.clear();
}

}  // namespace ab
}  // namespace ages
