// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Session and behavior handles, the table functions and their part of the state
// blob. What the events do is in epic/src/interact_rules.cpp.
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/interact_internal.hpp"

namespace ages {
namespace gplay {
namespace interact {
namespace {

constexpr uint32_t kMaxSessions = 1u << 16;
constexpr uint32_t kMaxBehaviors = 1u << 20;

void release_session(Session& s)
{
    if (s.interaction) --s.interaction->users;
    if (s.object_def) --s.object_def->users;
    memset(&s, 0, sizeof(s));
}

void clear_all(InteractWorld& w)
{
    for (uint32_t i = 0; i < w.sessions.size(); ++i) release_session(w.sessions[i]);
    w.sessions.clear();
    w.session_pool.clear();
    w.behaviors.clear();
    w.behavior_pool.clear();
}

// The world of a call, or null.
World* world_of(ages_plugin_ctx* ctx, ages_gplay_world world)
{
    if (!ctx) return nullptr;
    World* w = find_world(*ctx, world);
    return w && w->interact ? w : nullptr;
}

Session* find_session(World& w, ages_gplay_session session)
{
    return w.interact->session_pool.valid(session.id) ? &w.interact->sessions[HandlePool::index(session.id)] : nullptr;
}

}  // namespace

ages_result create(ages_plugin_ctx& ctx, World& world)
{
    world.interact = ctx.host.create<InteractWorld>(ctx.host);
    return world.interact ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void destroy(ages_plugin_ctx& ctx, World& world)
{
    if (!world.interact) return;
    clear_all(*world.interact);
    ctx.host.destroy(world.interact);
    world.interact = nullptr;
}

bool save(const World& world, BlobWriter& w)
{
    const InteractWorld& in = *world.interact;
    if (!in.session_pool.save(w)) return false;
    for (uint32_t i = 0; i < in.session_pool.size(); ++i) {
        const Session& s = in.sessions[in.session_pool.index_at(i)];
        Session plain;
        memcpy(&plain, &s, sizeof(plain));
        plain.interaction = nullptr;
        plain.object_def = nullptr;
        w.put(s.interaction->hash);
        w.put(s.object_def ? s.object_def->hash : 0u);
        w.write(&plain, sizeof(plain));
    }
    if (!in.behavior_pool.save(w)) return false;
    w.put(in.behaviors.size());
    if (in.behaviors.size()) w.write(in.behaviors.data(), uint64_t(in.behaviors.size()) * sizeof(Behavior));
    return w.ok();
}

ages_result load(ages_plugin_ctx& ctx, World& world, BlobReader& r)
{
    InteractWorld& in = *world.interact;
    clear_all(in);
    ages_result e = in.session_pool.load(r);
    if (e != AGES_OK) return e;
    if (in.session_pool.slot_count() > kMaxSessions) return AGES_ERR_CORRUPT_DATA;
    if (!in.sessions.resize(in.session_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < in.session_pool.size(); ++i) {
        uint32_t hash, object_hash;
        Session plain;
        if ((e = r.get(&hash)) != AGES_OK || (e = r.get(&object_hash)) != AGES_OK
            || (e = r.read(&plain, sizeof(plain))) != AGES_OK)
            return e;
        if (plain.mirror_count > AGES_GPLAY_MAX_SESSION_SLOTS || plain.phase < AGES_GPLAY_PHASE_MOVING
            || plain.phase > AGES_GPLAY_PHASE_ENDED)
            return AGES_ERR_CORRUPT_DATA;
        Asset* interaction = find_asset(ctx, plain.interaction_id, AGES_GPLAY_INTERACTION_MAGIC);
        Asset* object_def = plain.object_def_id
            ? find_asset(ctx, plain.object_def_id, AGES_GPLAY_OBJECT_MAGIC) : nullptr;
        if (!interaction || (plain.object_def_id && !object_def)) {
            ctx.host.logf(AGES_LOG_ERROR, "gplay", "state needs an interaction or object asset that is not registered");
            return AGES_ERR_STATE;
        }
        if (interaction->hash != hash || (object_def && object_def->hash != object_hash)) {
            ctx.host.logf(AGES_LOG_WARN, "gplay", "a session's asset changed: its active tasks are dropped");
            memset(plain.tasks, 0, sizeof(plain.tasks));
        }
        plain.interaction = interaction;
        plain.object_def = object_def;
        ++interaction->users;
        if (object_def) ++object_def->users;
        memcpy(&in.sessions[in.session_pool.index_at(i)], &plain, sizeof(plain));
    }
    if ((e = in.behavior_pool.load(r)) != AGES_OK) return e;
    uint32_t count;
    if ((e = r.get(&count)) != AGES_OK) return e;
    if (count > kMaxBehaviors || count != in.behavior_pool.size()) return AGES_ERR_CORRUPT_DATA;
    return r.read_array(&in.behaviors, count);
}

ages_result AGES_CALL session_begin(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_session_desc* desc,
                                    const ages_gplay_slot_snapshot* slots, uint32_t slot_count,
                                    ages_gplay_session* out_session)
{
    if (!ctx || !desc || !out_session || (slot_count && !slots)) return AGES_ERR_INVALID_ARG;
    out_session->id = 0;
    if (desc->size < sizeof(*desc) || desc->version != AGES_GPLAY_SESSION_DESC_VERSION
        || slot_count > AGES_GPLAY_MAX_SESSION_SLOTS)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < slot_count; ++i)
        if (slots[i].tags.count > 7u) return AGES_ERR_INVALID_ARG;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Asset* interaction = find_asset(*ctx, desc->interaction_id, AGES_GPLAY_INTERACTION_MAGIC);
    Asset* object_def = desc->object_def_id
        ? find_asset(*ctx, desc->object_def_id, AGES_GPLAY_OBJECT_MAGIC) : nullptr;
    if (!interaction || (desc->object_def_id && !object_def)) return AGES_ERR_NOT_FOUND;
    InteractWorld& in = *w->interact;
    if (in.session_pool.size() >= kMaxSessions) return AGES_ERR_STATE;
    const uint64_t id = in.session_pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= in.sessions.size() && !in.sessions.resize(index + 1u)) {
        in.session_pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Session& s = in.sessions[index];
    memset(&s, 0, sizeof(s));
    s.interaction = interaction;
    s.object_def = object_def;
    ++interaction->users;
    if (object_def) ++object_def->users;
    s.interaction_id = desc->interaction_id;
    s.object_def_id = desc->object_def_id;
    s.agent = desc->agent;
    s.object = desc->object;
    s.claim = desc->claim;
    s.slot = desc->slot;
    s.flags = desc->flags;
    s.mirror_count = slot_count;
    if (slot_count) memcpy(s.mirror, slots, size_t(slot_count) * sizeof(*slots));
    out_session->id = id;
    begin(*ctx, *w, s, *out_session);
    return AGES_OK;
}

ages_result AGES_CALL session_release(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_session session)
{
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Session* s = find_session(*w, session);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (s->phase != AGES_GPLAY_PHASE_ENDED) return AGES_ERR_STATE;
    release_session(*s);
    w->interact->session_pool.free(session.id);
    return AGES_OK;
}

ages_result AGES_CALL sessions_post(ages_plugin_ctx* ctx, ages_gplay_world world,
                                    const ages_gplay_session_event* events, uint32_t count)
{
    if (count && !events) return AGES_ERR_INVALID_ARG;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Session* s = find_session(*w, events[i].session);
        const ages_result r = s ? post_event(*ctx, *w, *s, events[i].session, events[i].kind) : AGES_ERR_INVALID_HANDLE;
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL slots_post(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_slot_event* events,
                                 uint32_t count)
{
    if (count && !events) return AGES_ERR_INVALID_ARG;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    InteractWorld& in = *w->interact;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (events[i].kind < AGES_GPLAY_SLOT_EVENT_TAG_ADDED || events[i].kind > AGES_GPLAY_SLOT_EVENT_DISABLED) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_ARG;
            continue;
        }
        for (uint32_t k = 0; k < in.session_pool.size(); ++k) {
            Session& s = in.sessions[in.session_pool.index_at(k)];
            if (s.object != events[i].object || s.phase == AGES_GPLAY_PHASE_ENDED) continue;
            const ages_gplay_session id = {in.session_pool.id_at(k)};
            post_slot(*ctx, *w, s, id, events[i]);
        }
    }
    return first;
}

ages_result AGES_CALL tasks_post(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_task_event* events,
                                 uint32_t count)
{
    if (count && !events) return AGES_ERR_INVALID_ARG;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Session* s = find_session(*w, events[i].session);
        const ages_result r = s ? post_task(*ctx, *w, *s, events[i]) : AGES_ERR_INVALID_HANDLE;
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL session_info(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_session session,
                                   ages_gplay_session_info* out_info)
{
    if (!out_info || out_info->size < sizeof(*out_info) || out_info->version != AGES_GPLAY_SESSION_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Session* s = find_session(*w, session);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    out_info->interaction_id = s->interaction_id;
    out_info->agent = s->agent;
    out_info->object = s->object;
    out_info->slot = s->slot;
    out_info->phase = s->phase;
    out_info->result = s->result;
    out_info->abort_reason = s->abort_reason;
    out_info->active_task_count = 0;
    for (uint32_t i = 0; i < kMaxInteractionTasks; ++i) out_info->active_task_count += s->tasks[i].active;
    out_info->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL behavior_begin(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent, uint64_t def_id,
                                     uint64_t user, ages_gplay_behavior* out_behavior)
{
    if (!out_behavior) return AGES_ERR_INVALID_ARG;
    out_behavior->id = 0;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->interact->behaviors.size() >= kMaxBehaviors) return AGES_ERR_STATE;
    out_behavior->id = add_behavior(*w->interact, agent, def_id, user, 0);
    return out_behavior->id ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL behavior_end(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_behavior behavior)
{
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    return remove_behavior(*w->interact, behavior.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL behavior_stop(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent, uint64_t def_id)
{
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    stop_behaviors(*ctx, *w, agent, def_id);
    return AGES_OK;
}

ages_result AGES_CALL behaviors_list(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent,
                                     ages_gplay_behavior_info* out_infos, uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out_infos)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* w = world_of(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Array<Behavior>& list = w->interact->behaviors;
    uint32_t n = 0;
    for (uint32_t i = 0; i < list.size(); ++i) {
        if (list[i].agent != agent) continue;
        if (n < capacity) out_infos[n] = ages_gplay_behavior_info{{list[i].id}, agent, list[i].def_id, list[i].user};
        ++n;
    }
    *out_count = n;
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace interact
}  // namespace gplay
}  // namespace ages
