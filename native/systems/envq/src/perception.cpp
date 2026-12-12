// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The perception half of seam.hpp: listener pool, update order, events and the
// queries the other half makes.

#include <float.h>

#include "ages/core/dmath.hpp"
#include "perception.hpp"

namespace ages {
namespace envq {

namespace {

bool entity_team(void* user, uint64_t entity, uint32_t* out_team)
{
    const Entity* e = world_entity_find(*static_cast<Perception*>(user)->world, entity);
    if (e) *out_team = e->team;
    return e != nullptr;
}

int32_t attitude(void* user, uint32_t a, uint32_t b) { return world_attitude(*static_cast<Perception*>(user)->world, a, b); }

void forgetting(void* user, uint64_t listener, uint64_t entity)
{
    sight_forget(*static_cast<Perception*>(user), listener, entity);
}

Perception* get(const World& world) { return world_perception(world); }

// A listener whose host never set a view looks from its body's pose.
void follow_body(Perception& p, Listener& l)
{
    if (l.has_view) return;
    const Entity* body = world_entity_find(*p.world, l.body);
    if (!body) return;
    l.eye = body->pos;
    l.dir = p.world->space.forward_of(body->rot);
}

bool finite3(ages_vec3 v)
{
    const auto ok = [](float f) { return f >= -FLT_MAX && f <= FLT_MAX; };
    return ok(v.x) && ok(v.y) && ok(v.z);
}

void destroy_listener(Perception& p, uint64_t handle)
{
    Listener* l = p.find_listener(handle);
    if (!l) return;
    sight_remove_listener(p, handle);
    p.slots[HandlePool::index(handle)] = nullptr;
    p.pool.free(handle);
    p.host.destroy(l);
    p.rebuild_listener_list();
}

}  // namespace

bool Perception::rebuild_listener_list()
{
    listeners.clear();
    for (Listener* l : slots)
        if (l && !listeners.push(l)) return false;
    return true;
}

MemoryEnv Perception::memory_env()
{
    MemoryEnv env;
    env.user = this;
    env.entity_team = entity_team;
    env.attitude = attitude;
    env.forgetting = forgetting;
    env.events = &events_out;
    return env;
}

Perception* perception_create(World& world)
{
    const Host host = world_host(world);
    Perception* p = host.create<Perception>();
    if (!p) return nullptr;
    p->world = &world;
    p->host = host;
    p->pool.init(host, AGES_ENVQ_MAX_LISTENERS);
    p->slots.init(host);
    p->listeners.init(host);
    p->sight.init(host);
    p->events_in.init(host);
    p->delayed.init(host);
    p->events_out.init(host);
    return p;
}

void perception_destroy(World&, Perception* p)
{
    if (!p) return;
    const Host host = p->host;
    for (Listener* l : p->slots) host.destroy(l);
    host.destroy(p);
}

ages_result perception_listener_create(World& world, const ages_envq_listener_desc& desc, ages_envq_listener* out_listener)
{
    Perception& p = *get(world);
    if (!out_listener) return AGES_ERR_INVALID_ARG;
    out_listener->id = AGES_NULL_ID;
    if (desc.size < sizeof(desc) || !desc.config || desc.team > AGES_ENVQ_NO_TEAM) return AGES_ERR_INVALID_ARG;
    if (desc.version != AGES_ENVQ_LISTENER_DESC_VERSION) return AGES_ERR_VERSION;
    const ages_envq_listener_config& config = *static_cast<const ages_envq_listener_config*>(desc.config);
    if (config.size < sizeof(config)) return AGES_ERR_INVALID_ARG;
    if (config.version != AGES_ENVQ_LISTENER_CONFIG_VERSION) return AGES_ERR_VERSION;

    const uint64_t handle = p.pool.alloc();
    if (handle == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(handle);
    Listener* l = nullptr;
    if (index < p.slots.size() || p.slots.resize(index + 1)) l = p.host.create<Listener>();
    if (!l || !p.listeners.reserve(p.listeners.size() + 1)) {
        p.host.destroy(l);
        p.pool.free(handle);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    l->handle = handle;
    l->body = desc.body;
    l->team = desc.team;
    l->config = resolve_listener_config(config, world.space.units);
    l->dir = world.space.forward;
    l->memory.init(p.host);
    l->memory.listener = handle;
    l->memory.user = desc.user;
    apply_listener_config(*l);
    follow_body(p, *l);
    p.slots[index] = l;
    p.rebuild_listener_list();
    sight_rebuild_listener(p, *l);
    out_listener->id = handle;
    return AGES_OK;
}

ages_result perception_listener_destroy(World& world, ages_envq_listener listener)
{
    Perception& p = *get(world);
    if (!p.find_listener(listener.id)) return AGES_ERR_INVALID_HANDLE;
    destroy_listener(p, listener.id);
    return AGES_OK;
}

ages_result perception_listener_configure(World& world, ages_envq_listener listener, uint32_t team, const void* config)
{
    Perception& p = *get(world);
    Listener* l = p.find_listener(listener.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    if (team > AGES_ENVQ_NO_TEAM) return AGES_ERR_INVALID_ARG;
    const ages_envq_sense_config before = l->config.senses[AGES_ENVQ_SENSE_SIGHT];
    const uint32_t old_team = l->team;
    if (config) {
        const ages_envq_listener_config& c = *static_cast<const ages_envq_listener_config*>(config);
        if (c.size < sizeof(c)) return AGES_ERR_INVALID_ARG;
        if (c.version != AGES_ENVQ_LISTENER_CONFIG_VERSION) return AGES_ERR_VERSION;
        l->config = resolve_listener_config(c, world.space.units);
    }
    l->team = team;
    apply_listener_config(*l);
    const ages_envq_sense_config& after = l->config.senses[AGES_ENVQ_SENSE_SIGHT];
    // 5.9 skips the rebuild when the affiliation flags are unchanged.
    if (old_team != team || before.enabled != after.enabled || before.affiliation != after.affiliation)
        sight_rebuild_listener(p, *l);
    return AGES_OK;
}

ages_result perception_listeners_set_view(World& world, const ages_envq_listener_view* views, uint32_t count)
{
    Perception& p = *get(world);
    if (!views && count) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Listener* l = p.find_listener(views[i].listener.id);
        ages_result r = AGES_OK;
        if (!l) r = AGES_ERR_INVALID_HANDLE;
        else if (!finite3(views[i].eye) || !finite3(views[i].dir)) r = AGES_ERR_INVALID_ARG;
        if (r != AGES_OK) {
            if (result == AGES_OK) result = r;
            continue;
        }
        l->eye = views[i].eye;
        l->dir = dmath::normalize(views[i].dir, world.space.forward);
        l->has_view = 1;
    }
    return result;
}

ages_result perception_listener_forget(World& world, ages_envq_listener listener, uint64_t entity)
{
    Perception& p = *get(world);
    Listener* l = p.find_listener(listener.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    const MemoryEnv env = p.memory_env();
    if (entity) forget_entity(l->memory, entity, env);
    else forget_all(l->memory, env);
    return AGES_OK;
}

ages_result perception_listener_known(const World& world, ages_envq_listener listener, ages_envq_perception_event* out_rows,
                                      uint32_t capacity, uint32_t* out_count)
{
    const Perception& p = *get(world);
    if (!out_count || (!out_rows && capacity)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Listener* l = p.find_listener(listener.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    uint32_t n = 0;
    for (const PerceivedInfo& info : l->memory.perceived) {
        for (int32_t sense = 0; sense < kSenseCount; ++sense) {
            if (!info.stimuli[sense].is_valid()) continue;
            if (n < capacity)
                out_rows[n] = stimulus_event(AGES_ENVQ_PERCEPT_KNOWN, l->memory, info, info.stimuli[sense], sense);
            ++n;
        }
    }
    *out_count = n;
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result perception_sense_events_push(World& world, const ages_envq_sense_event* events, uint32_t count)
{
    Perception& p = *get(world);
    if (!events && count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {  // all or nothing
        const ages_envq_sense_event& e = events[i];
        if (e.kind < AGES_ENVQ_SENSE_EVENT_NOISE || e.kind > AGES_ENVQ_SENSE_EVENT_HOST) return AGES_ERR_INVALID_ARG;
        if (!(e.strength >= -FLT_MAX && e.strength <= FLT_MAX) || !(e.range >= -FLT_MAX && e.range <= FLT_MAX)
            || !(e.age >= 0.0f && e.age <= FLT_MAX) || !finite3(e.location) || !finite3(e.location2))  // FLT_MAX = unset
            return AGES_ERR_INVALID_ARG;
        const bool directed = e.kind != AGES_ENVQ_SENSE_EVENT_NOISE && e.kind != AGES_ENVQ_SENSE_EVENT_TEAM;
        if (directed && !p.find_listener(e.listener.id)) return AGES_ERR_INVALID_HANDLE;
    }
    return p.events_in.append(events, count) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result perception_update_begin(World& world, float dt, ages_envq_los_request* out_requests, uint32_t capacity,
                                    uint32_t* out_count)
{
    Perception& p = *get(world);
    if (!out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    if (!(dt >= 0.0f && dt <= FLT_MAX)) return AGES_ERR_INVALID_ARG;
    const uint32_t max_los = world_desc(world).max_los_per_update;
    if (capacity < max_los) return AGES_ERR_BUFFER_TOO_SMALL;
    if (!out_requests) return AGES_ERR_INVALID_ARG;
    if (p.in_update) return AGES_ERR_STATE;

    p.now += dt;
    p.aging += dt;
    for (Listener* l : p.listeners) follow_body(p, *l);
    // UAIPerceptionSystem::AgeStimuli, before every sense.
    if (p.aging >= world_desc(world).perception_aging_rate) {
        for (Listener* l : p.listeners) age_stimuli(l->memory, p.aging);
        p.aging = 0.0f;
    }
    p.events_in_update = p.events_in.size();
    *out_count = sight_begin(p, out_requests, max_los);
    p.in_update = 1;
    return AGES_OK;
}

ages_result perception_update_end(World& world, const ages_envq_los_result* results, uint32_t count)
{
    Perception& p = *get(world);
    if (!p.in_update) return AGES_ERR_STATE;
    if ((count != 0 && count != p.sight.pending.size()) || (count && !results)) return AGES_ERR_INVALID_ARG;
    // 5.9 order: sight (sense id 0), the event senses, delayed delivery, then
    // each listener's queue.
    sight_end(p, count ? results : nullptr);
    run_event_senses(p, p.events_in_update);
    deliver_delayed_stimuli(p);
    const MemoryEnv env = p.memory_env();
    for (Listener* l : p.listeners) process_stimuli(l->memory, env);
    p.in_update = 0;
    p.events_in_update = 0;
    return AGES_OK;
}

ages_result perception_events_drain(World& world, ages_envq_perception_event* out_events, uint32_t capacity, uint32_t* out_count)
{
    Perception& p = *get(world);
    if (!out_count || (!out_events && capacity)) return AGES_ERR_INVALID_ARG;
    const uint32_t total = p.events_out.size();
    const uint32_t n = capacity < total ? capacity : total;
    for (uint32_t i = 0; i < n; ++i) out_events[i] = p.events_out[i];
    for (uint32_t i = n; i < total; ++i) p.events_out[i - n] = p.events_out[i];
    p.events_out.resize(total - n);
    *out_count = n;
    return AGES_OK;
}

void perception_entities_removed(World& world, const uint64_t* ids, uint32_t count)
{
    Perception& p = *get(world);
    const MemoryEnv env = p.memory_env();
    for (uint32_t i = 0; i < count; ++i) {
        sight_remove_target(p, ids[i]);
        for (Listener* l : p.listeners)
            if (find_perceived(l->memory, ids[i]) != UINT32_MAX) forget_entity(l->memory, ids[i], env);
    }
}

void perception_entities_added(World& world, const uint64_t* ids, uint32_t count)
{
    Perception& p = *get(world);
    for (uint32_t i = 0; i < count; ++i) {
        const Entity* e = world_entity_find(world, ids[i]);
        if (!e) continue;
        if (e->flags & AGES_ENVQ_ENTITY_SIGHT_TARGET) sight_register_target(p, ids[i]);
        else sight_remove_target(p, ids[i]);
    }
}

ages_envq_listener perception_listener_of_body(const World& world, uint64_t entity)
{
    if (entity) {
        for (const Listener* l : get(world)->listeners)
            if (l->body == entity) return ages_envq_listener{l->handle};
    }
    return ages_envq_listener{AGES_NULL_ID};
}

uint32_t perception_perceived(const World& world, ages_envq_listener listener, int32_t sense, uint32_t known,
                              ages_vec3 center, float radius, uint64_t* out_ids, uint32_t capacity)
{
    const Listener* l = get(world)->find_listener(listener.id);
    if (!l || sense >= kSenseCount) return 0;
    uint32_t n = 0;
    for (const PerceivedInfo& info : l->memory.perceived) {
        const bool match = known ? (sense < 0 ? info.has_known_stimulus() : info.has_known_stimulus_of(sense))
                                 : (sense < 0 ? info.has_current_stimulus() : info.sense_active(sense));
        if (!match) continue;
        const Entity* e = world_entity_find(world, info.entity);
        if (!e || (radius > 0.0f && dmath::distance_sq(e->pos, center) > radius * radius)) continue;
        if (out_ids && n < capacity) out_ids[n] = info.entity;
        ++n;
    }
    return n;
}

uint32_t perception_perceived_bound(const World& world, ages_envq_listener listener)
{
    const Listener* l = get(world)->find_listener(listener.id);
    return l ? l->memory.perceived.size() : 0;
}

}  // namespace envq
}  // namespace ages
