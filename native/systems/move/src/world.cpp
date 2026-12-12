// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Worlds and characters: creation, destruction and the MAIN/READ accessors.
#include "src/net_api.hpp"
#include "src/runtime.hpp"

namespace ages {
namespace move {

void sync_of(const sim::FullState& state, ages_move_sync_state& out)
{
    memset(&out, 0, sizeof(out));
    sim::to_sync_state(state, out);
    out._pad0 = 0;
    out._pad1 = 0;
}

sim::Space space_of(const ages_plugin_ctx& ctx, const Character& c)
{
    return sim::Space::make(ctx.space, sim::Vec3(c.desc.gravity));
}

// ---- allocation ------------------------------------------------------------------

World* world_new(ages_plugin_ctx* ctx, const ages_move_world_desc& desc)
{
    World* w = ctx->host.create<World>(ctx->host);
    if (!w) return nullptr;
    w->desc = desc;
    w->tags.init(ctx->host);
    w->next_tick = desc.first_tick;
    w->stats.size = sizeof(w->stats);
    w->stats.version = AGES_MOVE_WORLD_STATS_VERSION;
    w->stats.last_tick = AGES_MOVE_NO_TICK;
    w->stats.resim_from = AGES_MOVE_NO_TICK;
    w->body_history = ctx->host.alloc<BodyHistory*>(desc.history_capacity, AGES_MEM_STATE);
    if (w->body_history) {
        memset(static_cast<void*>(w->body_history), 0, desc.history_capacity * sizeof(BodyHistory*));
        for (uint32_t i = 0; i < desc.history_capacity; ++i) {
            w->body_history[i] = ctx->host.create<BodyHistory>(ctx->host);
            if (!w->body_history[i]) {
                world_delete(ctx, w);
                return nullptr;
            }
        }
    }
    if (!w->body_history || net::world_created(ctx, *w) != AGES_OK) {
        world_delete(ctx, w);
        return nullptr;
    }
    return w;
}

void world_delete(ages_plugin_ctx* ctx, World* w)
{
    if (!w) return;
    net::world_destroyed(ctx, *w);
    if (w->body_history) {
        for (uint32_t i = 0; i < w->desc.history_capacity; ++i) ctx->host.destroy(w->body_history[i]);
        ctx->host.free(w->body_history);
    }
    ctx->host.destroy(w);
}

Character* character_new(ages_plugin_ctx* ctx, World& w)
{
    Character* c = ctx->host.create<Character>(ctx->host);
    if (!c) return nullptr;
    c->world = &w;
    memset(static_cast<void*>(&c->state), 0, sizeof(c->state));
    memset(static_cast<void*>(&c->start), 0, sizeof(c->start));
    memset(static_cast<void*>(&c->staged), 0, sizeof(c->staged));
    c->events.clear();
    memset(static_cast<void*>(c->tick_commands), 0, sizeof(c->tick_commands));
    c->input.control_rotation.w = 1.0f;
    c->input.root_motion_rotation.w = 1.0f;

    const uint32_t capacity = w.desc.history_capacity;
    c->journal = ctx->host.alloc<JournalEntry>(kMaxSlots, AGES_MEM_STATE);
    c->prev = ctx->host.alloc<PrevEntry>(kMaxSlots, AGES_MEM_STATE);
    c->history = ctx->host.alloc<HistorySlot>(capacity, AGES_MEM_STATE);
    if (c->journal) memset(static_cast<void*>(c->journal), 0, kMaxSlots * sizeof(JournalEntry));
    if (c->prev) memset(static_cast<void*>(c->prev), 0, kMaxSlots * sizeof(PrevEntry));
    if (c->history) {
        memset(static_cast<void*>(c->history), 0, capacity * sizeof(HistorySlot));
        for (uint32_t i = 0; i < capacity; ++i) c->history[i].tick = AGES_MOVE_NO_TICK;
    }
    if (!c->journal || !c->prev || !c->history) {
        character_delete(ctx, c);
        return nullptr;
    }
    return c;
}

void character_delete(ages_plugin_ctx* ctx, Character* c)
{
    if (!c) return;
    if (c->net) net::character_destroyed(ctx, *c);
    if (c->history) {
        for (uint32_t i = 0; i < c->world->desc.history_capacity; ++i) ctx->host.free(c->history[i].commands);
        ctx->host.free(c->history);
    }
    ctx->host.free(c->journal);
    ctx->host.free(c->prev);
    ctx->host.destroy(c);
}

namespace {

void destroy_world(ages_plugin_ctx* ctx, World* w)
{
    for (uint32_t i = 0; i < w->characters.size(); ++i) {
        Character* c = w->characters[i];
        const uint64_t id = c->id;
        character_delete(ctx, c);
        ctx->characters[HandlePool::index(id)] = nullptr;
        ctx->character_pool.free(id);
    }
    w->characters.clear();
    const uint64_t id = w->id;
    world_delete(ctx, w);
    ctx->worlds[HandlePool::index(id)] = nullptr;
    ctx->world_pool.free(id);
}

}  // namespace

void clear_all(ages_plugin_ctx* ctx)
{
    // By array, not by pool: a failed state_load leaves ids without a world.
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i)
        if (ctx->worlds[i]) destroy_world(ctx, ctx->worlds[i]);
    ctx->world_pool.clear();
    ctx->character_pool.clear();
    ctx->worlds.clear();
    ctx->characters.clear();
}

namespace {

bool finite3(const ages_vec3& v) { return sim::Vec3(v).is_finite(); }

// Zero becomes identity; anything else is normalised.
bool fix_quat(ages_quat& q)
{
    if (!sim::Quat(q).is_finite()) return false;
    if (q.x == 0.0f && q.y == 0.0f && q.z == 0.0f && q.w == 0.0f) q = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    else q = ages::dmath::quat_normalize(q);
    return true;
}

bool capsule_valid(const ages_move_capsule& c)
{
    return sim::is_finite(c.radius) && sim::is_finite(c.half_height) && c.radius > 0.0f && c.half_height >= c.radius;
}

}  // namespace

// ---- validation -----------------------------------------------------------------------

bool world_desc_valid(const ages_move_world_desc& d)
{
    return d.size == sizeof(d) && d.version == AGES_MOVE_WORLD_DESC_VERSION && d.tick_seconds > 0.0
        && d.tick_seconds <= 1.0 && d.first_tick >= 0 && d.first_tick <= (int64_t(1) << 60)
        && (d.flags & ~(AGES_MOVE_WORLD_CHARACTER_COLLISION | AGES_MOVE_WORLD_NETWORKED)) == 0
        && d.history_capacity >= 2 && d.history_capacity <= AGES_MOVE_MAX_HISTORY
        && (d.history_capacity & (d.history_capacity - 1)) == 0 && d.max_query_rounds <= AGES_MOVE_MAX_QUERY_ROUNDS
        && d.speculation >= AGES_MOVE_SPECULATE_DEFAULT && d.speculation <= AGES_MOVE_SPECULATE_CLEAR;
}

bool character_desc_valid(const ages_move_character_desc& d)
{
    const uint32_t known = AGES_MOVE_CHAR_HANDLE_JUMP | AGES_MOVE_CHAR_HANDLE_STANCE | AGES_MOVE_CHAR_PLANAR;
    return d.size == sizeof(d) && d.version == AGES_MOVE_CHARACTER_DESC_VERSION && capsule_valid(d.capsule)
        && d.role >= AGES_MOVE_ROLE_STANDALONE && d.role <= AGES_MOVE_ROLE_SIMULATED && (d.flags & ~known) == 0
        && finite3(d.position) && finite3(d.velocity) && finite3(d.gravity) && finite3(d.plane_normal)
        && finite3(d.plane_origin) && sim::Quat(d.orientation).is_finite() && !d._pad0 && !d._pad1 && !d._pad2;
}

// ---- worlds -------------------------------------------------------------------------

ages_result world_create(ages_plugin_ctx* ctx, const ages_move_world_desc* desc, ages_move_world* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!desc || desc->size < sizeof(*desc) || desc->version != AGES_MOVE_WORLD_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    ages_move_world_desc d = *desc;
    d.size = sizeof(d);
    if (!world_desc_valid(d)) return AGES_ERR_INVALID_ARG;
    if (!d.max_query_rounds) d.max_query_rounds = kDefaultRounds;

    World* w = world_new(ctx, d);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->world_pool.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->worlds.size() && !ctx->worlds.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->world_pool.free(id);
        world_delete(ctx, w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->id = id;
    ctx->worlds[index] = w;
    out->id = id;
    return AGES_OK;
}

ages_result world_destroy(ages_plugin_ctx* ctx, ages_move_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    destroy_world(ctx, w);
    return AGES_OK;
}

ages_result tags_define(ages_plugin_ctx* ctx, ages_move_world world, const uint32_t* pairs, uint32_t count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (count && !pairs) return AGES_ERR_INVALID_ARG;
    static_assert(sizeof(ages::TagDef) == 8, "id and parent id");
    Array<ages::TagDef> defs(ctx->host, AGES_MEM_TEMP);
    if (!defs.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    if (count) memcpy(defs.data(), pairs, size_t(count) * sizeof(ages::TagDef));
    return w->tags.define(defs.data(), count);
}

ages_result world_set_query_provider(ages_plugin_ctx* ctx, ages_move_world world,
                                     const ages_move_query_provider* provider)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->in_tick) return AGES_ERR_STATE;
    w->provider = ages_move_query_provider{};
    if (provider && provider->query) w->provider = *provider;
    return AGES_OK;
}

ages_result world_stats(ages_plugin_ctx* ctx, ages_move_world world, ages_move_world_stats* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (out->size < sizeof(*out) || out->version != AGES_MOVE_WORLD_STATS_VERSION) return AGES_ERR_INVALID_ARG;
    *out = w->stats;
    out->character_count = w->characters.size();
    out->resim_from = w->resim_next;
    return AGES_OK;
}

// ---- characters ----------------------------------------------------------------------

ages_result character_create(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_character_desc* desc,
                             ages_move_character* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!desc || desc->size < sizeof(*desc) || desc->version != AGES_MOVE_CHARACTER_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->characters.size() >= AGES_MOVE_MAX_CHARACTERS) return AGES_ERR_STATE;
    const Set* set = ctx->set(desc->set_id);
    if (!set) return AGES_ERR_NOT_FOUND;

    ages_move_character_desc d = *desc;
    d.size = sizeof(d);
    d._pad0 = d._pad1 = d._pad2 = 0;
    if (!character_desc_valid(d) || !fix_quat(d.orientation)) return AGES_ERR_INVALID_ARG;
    if (d.start_mode && set->view.find_mode(d.start_mode) < 0) return AGES_ERR_NOT_FOUND;
    if (sim::Vec3(d.gravity).is_zero())
        d.gravity = ages::dmath::scale(ctx->space.up, -9.81f / ctx->space.meters_per_unit);

    Character* c = character_new(ctx, *w);
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    c->desc = d;
    c->set = set;
    c->set_id = d.set_id;
    const uint64_t id = ctx->character_pool.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->characters.size() && !ctx->characters.resize(index + 1))
        || !w->characters.push(c)) {
        if (id != AGES_NULL_ID) ctx->character_pool.free(id);
        character_delete(ctx, c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c->id = id;
    ctx->characters[index] = c;
    const sim::Space space = space_of(*ctx, *c);
    // The state holds a real mode; the stored desc keeps 0 for "the set's default".
    ages_move_character_desc initial = d;
    if (!initial.start_mode) initial.start_mode = set->view.default_mode;
    sim::init_state(set->view, space, initial, c->state);
    reset_presentation(*c);
    if (net::character_created(ctx, *c) != AGES_OK) {
        const ages_move_character handle = {id};
        character_destroy(ctx, handle);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    out->id = id;
    return AGES_OK;
}

ages_result character_destroy(ages_plugin_ctx* ctx, ages_move_character character)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    World& w = *c->world;
    for (uint32_t i = 0; i < w.active.size(); ++i)
        if (w.active[i] == c) w.active[i] = nullptr;
    for (uint32_t i = 0; i < w.characters.size(); ++i)
        if (w.characters[i] == c) {
            w.characters.remove_at(i);
            break;
        }
    character_delete(ctx, c);
    ctx->characters[HandlePool::index(character.id)] = nullptr;
    ctx->character_pool.free(character.id);
    return AGES_OK;
}

ages_result character_set_capsule(ages_plugin_ctx* ctx, ages_move_character character, ages_move_capsule capsule)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (!capsule_valid(capsule)) return AGES_ERR_INVALID_ARG;
    ages_move_sync_state sync;
    sync_of(c->state, sync);
    if (c->world->in_tick || (sync.flags & AGES_MOVE_SYNC_CROUCHED)) return AGES_ERR_STATE;
    c->desc.capsule = capsule;
    sim::set_capsule(c->state, capsule);
    return AGES_OK;
}

ages_result character_set_state(ages_plugin_ctx* ctx, ages_move_character character,
                                const ages_move_sync_state* state)
{
    if (!ctx || !state) return AGES_ERR_INVALID_ARG;
    Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (c->world->in_tick) return AGES_ERR_STATE;
    ages_move_sync_state s = *state;
    s._pad0 = s._pad1 = 0;
    if (!finite3(s.position) || !finite3(s.velocity) || !finite3(s.angular_velocity) || !finite3(s.base_position)
        || !finite3(s.move_direction_intent) || !fix_quat(s.orientation) || !fix_quat(s.base_rotation))
        return AGES_ERR_INVALID_ARG;
    if (c->set->view.find_mode(s.mode) < 0) return AGES_ERR_NOT_FOUND;
    sim::set_sync_state(c->set->view, c->state, s);
    for (uint32_t i = 0; i < c->world->desc.history_capacity; ++i) c->history[i].tick = AGES_MOVE_NO_TICK;
    reset_presentation(*c);
    return AGES_OK;
}

ages_result characters_list(ages_plugin_ctx* ctx, ages_move_world world, ages_move_character* out, uint32_t capacity,
                            uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out_count = w->characters.size();
    if (capacity < w->characters.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < w->characters.size(); ++i) out[i].id = w->characters[i]->id;
    return AGES_OK;
}

ages_result character_tags(ages_plugin_ctx* ctx, ages_move_character character, uint32_t* out_ids, uint32_t capacity,
                           uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out_ids)) return AGES_ERR_INVALID_ARG;
    const Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    *out_count = sim::active_tags(c->set->view, c->state, out_ids, capacity);
    return *out_count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace move
}  // namespace ages
