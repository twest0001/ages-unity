// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Chunks: EPOL (world handles), ETPL (template ids and hashes), then per world
// EWLD, EENT, EQRY (one per instance), EQEV and the perception half's chunks.
// Pending request blocks are not saved: they are rebuilt identically.

#include "state.hpp"

#include "query.hpp"

namespace ages {
namespace envq {
namespace {

constexpr uint32_t kPool = AGES_FOURCC('E', 'P', 'O', 'L');
constexpr uint32_t kTemplates = AGES_FOURCC('E', 'T', 'P', 'L');
constexpr uint32_t kWorld = AGES_FOURCC('E', 'W', 'L', 'D');
constexpr uint32_t kEntities = AGES_FOURCC('E', 'E', 'N', 'T');
constexpr uint32_t kQuery = AGES_FOURCC('E', 'Q', 'R', 'Y');
constexpr uint32_t kEvents = AGES_FOURCC('E', 'Q', 'E', 'V');

static_assert(sizeof(Entity) == 104, "no padding: entities are saved as bytes");

template <class T>
bool put_array(BlobWriter& w, const Array<T>& a)
{
    return w.put(a.size()) && (a.empty() || w.write(a.data(), uint64_t(a.size()) * sizeof(T)));
}

template <class T>
ages_result get_array(BlobReader& r, Array<T>* out, uint32_t limit)
{
    uint32_t n = 0;
    const ages_result result = r.get(&n);
    if (result != AGES_OK) return result;
    if (n > limit) return AGES_ERR_CORRUPT_DATA;
    return r.read_array(out, n);
}

bool save_world(const World& world, BlobWriter& w)
{
    const QueryWorld& qw = *world.queries;
    w.begin_chunk(kWorld, 1, AGES_CHUNK_REQUIRED);
    w.put(world.self.id);
    w.put(world.desc);
    put_array(w, world.attitudes);
    world.tags.save(w);
    qw.pool.save(w);
    w.put(qw.next_index);
    put_array(w, qw.slots);
    w.end_chunk();

    w.begin_chunk(kEntities, 1, AGES_CHUNK_REQUIRED);
    w.put(world.self.id);
    put_array(w, world.entities);
    w.end_chunk();

    for (uint32_t i = 0; i < qw.instances.size(); ++i) {
        const QueryInstance* q = qw.instances[i];
        if (!q) continue;
        QueryState s;
        __builtin_memcpy(&s, &q->s, sizeof s);  // padding too: the blob is compared as bytes
        s.pending_count = 0;
        w.begin_chunk(kQuery, 1, AGES_CHUNK_REQUIRED);
        w.put(world.self.id);
        w.put(i);
        w.put(s);
        put_array(w, q->items);
        put_array(w, q->values);
        put_array(w, q->debug_values);
        put_array(w, q->failed);
        put_array(w, q->debug_scores);
        put_array(w, q->params);
        put_array(w, q->contexts);
        w.put(q->ids.size());
        w.end_chunk();
    }

    w.begin_chunk(kEvents, 1, AGES_CHUNK_REQUIRED);
    w.put(world.self.id);
    put_array(w, qw.events);
    w.end_chunk();
    return w.ok();
}

#define READ(expr)                          \
    do {                                    \
        const ages_result read_ = (expr);   \
        if (read_ != AGES_OK) return read_; \
    } while (0)

ages_result load_world(ages_plugin_ctx& ctx, BlobReader& r)
{
    uint64_t id = 0;
    ages_envq_world_desc desc;
    READ(r.get(&id));
    READ(r.get(&desc));
    if (!ctx.world_pool.valid(id) || ctx.worlds[HandlePool::index(id)]) return AGES_ERR_CORRUPT_DATA;
    ages_envq_world_desc resolved;
    if (world_resolve_desc(desc, Space(ctx.host.space()), &resolved) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    World* world = world_new(ctx, resolved);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    world->self.id = id;
    ctx.worlds[HandlePool::index(id)] = world;

    Array<AttitudeRec> attitudes(ctx.host);
    READ(get_array(r, &attitudes, 65536u));
    world->attitudes.swap(attitudes);
    READ(world->tags.load(r));
    QueryWorld& qw = *world->queries;
    READ(qw.pool.load(r));
    READ(r.get(&qw.next_index));
    READ(get_array(r, &qw.slots, AGES_ENVQ_MAX_QUERIES));
    if (!qw.instances.resize(qw.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    if (!qw.events.reserve(qw.pool.size()) || !qw.slots.reserve(qw.pool.size())) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result load_entities(World& world, BlobReader& r)
{
    READ(get_array(r, &world.entities, AGES_ENVQ_MAX_ENTITIES));
    for (uint32_t i = 0; i < world.entities.size(); ++i) {
        const Entity& e = world.entities[i];
        if (e.id == 0 || e.team > 255 || e.tags.count > AGES_TAG_SET_MAX || (i && world.entities[i - 1].id >= e.id))
            return AGES_ERR_CORRUPT_DATA;
    }
    return world.rebuild_grid() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

const Template* find_template(const ages_plugin_ctx& ctx, uint64_t id)
{
    for (uint32_t i = 0; i < ctx.templates.size(); ++i)
        if (ctx.templates[i]->id == id) return ctx.templates[i];
    return nullptr;
}

// Every index a step or an output reads must be in range.
bool state_fits(const QueryInstance& q, uint32_t id_count)
{
    const QueryState& s = q.s;
    const uint32_t n = q.items.size();
    if (s.mode < 0 || s.mode >= AGES_ENVQ_RUN_MODE_COUNT || s.status < 0 || s.status > AGES_ENVQ_STATUS_OWNER_LOST
        || s.phase > kPhaseTest || s.gen_stage > kGenCompact || s.item_cap > AGES_ENVQ_MAX_ENTITIES
        || s.test_cap > AGES_ENVQ_MAX_TESTS || n > s.item_cap || s.cursor > n || s.gen_begin > n || s.valid_count > n
        || s.result_count > n || s.cursor_ctx > AGES_ENVQ_MAX_CONTEXT_VALUES || id_count > AGES_ENVQ_MAX_ENTITIES
        || !s.rng.valid())
        return false;
    if (s.phase == kPhaseTest && q.values.size() < n) return false;
    const uint64_t floats = q.debug() ? uint64_t(s.item_cap) * s.test_cap * 2 : 0;
    const uint32_t slots = q.debug() ? s.item_cap : 0;
    if (q.debug_values.size() != floats || q.failed.size() != slots || q.debug_scores.size() != slots) return false;
    for (uint32_t i = 0; i < n; ++i)
        if (q.items[i].index >= s.item_cap
            || ((s.phase == kPhaseTest || s.status != AGES_ENVQ_STATUS_PROCESSING) && q.items[i].index >= n))
            return false;
    return true;
}

bool template_fits(const QueryState& s, const Template& tpl)
{
    if (s.option >= tpl.options.size()) return false;
    const OptionPlan& plan = tpl.options[s.option];
    uint32_t tests = 0;
    for (uint32_t o = 0; o < tpl.options.size(); ++o)
        if (tpl.options[o].test_count > tests) tests = tpl.options[o].test_count;
    return s.leaf <= plan.leaf_count && s.test_pos <= plan.test_count && s.test_cap == tests;
}

ages_result load_query(ages_plugin_ctx& ctx, World& world, BlobReader& r)
{
    QueryWorld& qw = *world.queries;
    uint32_t index = 0;
    READ(r.get(&index));
    if (index >= qw.instances.size() || qw.instances[index]) return AGES_ERR_CORRUPT_DATA;
    QueryInstance* q = ctx.host.create<QueryInstance>(ctx.host);
    if (!q) return AGES_ERR_OUT_OF_MEMORY;
    qw.instances[index] = q;
    READ(r.get(&q->s));
    if (q->s.handle != qw.pool.id_of_index(index)) return AGES_ERR_CORRUPT_DATA;
    q->s.pending_count = 0;
    READ(get_array(r, &q->items, AGES_ENVQ_MAX_ENTITIES));
    READ(get_array(r, &q->values, AGES_ENVQ_MAX_ENTITIES));
    READ(get_array(r, &q->debug_values, 1u << 24));
    READ(get_array(r, &q->failed, AGES_ENVQ_MAX_ENTITIES));
    READ(get_array(r, &q->debug_scores, AGES_ENVQ_MAX_ENTITIES));
    READ(get_array(r, &q->params, AGES_ENVQ_MAX_PARAMS));
    READ(get_array(r, &q->contexts, AGES_ENVQ_MAX_CONTEXT_VALUES));
    uint32_t id_count = 0;
    READ(r.get(&id_count));
    if (!state_fits(*q, id_count)) return AGES_ERR_CORRUPT_DATA;
    // Steps must not allocate: restore the reservations.
    if (!q->items.reserve(q->s.item_cap) || !q->values.reserve(q->s.item_cap) || !q->ids.resize(id_count))
        return AGES_ERR_OUT_OF_MEMORY;

    const Template* tpl = find_template(ctx, q->s.template_id);
    if (tpl && tpl->hash == q->s.template_hash) {
        if (!template_fits(q->s, *tpl)) return AGES_ERR_CORRUPT_DATA;
        q->tpl = tpl;
    } else if (q->s.status == AGES_ENVQ_STATUS_PROCESSING) {
        q->s.status = AGES_ENVQ_STATUS_ABORTED;  // reported at the next frame end
    }
    return AGES_OK;
}

ages_result load_events(World& world, BlobReader& r)
{
    QueryWorld& qw = *world.queries;
    READ(get_array(r, &qw.events, 1u << 20));
    return qw.events.reserve(qw.events.size() + qw.pool.size()) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result load_all(ages_plugin_ctx& ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    READ(r.open(blob, size, "envq"));
    if (r.schema() != AGES_ENVQ_STATE_SCHEMA) return AGES_ERR_VERSION;
    ages_state_chunk chunk;
    // Worlds, entities and queries first; the perception chunks need them.
    while (r.next_chunk(&chunk)) {
        if (perception_chunk_tag(chunk.tag) || chunk.tag == kTemplates) continue;
        const bool known = chunk.tag == kPool || chunk.tag == kWorld || chunk.tag == kEntities || chunk.tag == kQuery
                           || chunk.tag == kEvents;
        if (!known) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version != 1) return AGES_ERR_VERSION;
        if (chunk.tag == kPool) {
            if (!ctx.worlds.empty()) return AGES_ERR_CORRUPT_DATA;
            READ(ctx.world_pool.load(r));
            if (!ctx.worlds.resize(ctx.world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        } else if (chunk.tag == kWorld) {
            READ(load_world(ctx, r));
        } else {
            uint64_t id = 0;
            READ(r.get(&id));
            World* world = ctx.world(ages_envq_world{ id });
            if (!world) return AGES_ERR_CORRUPT_DATA;
            if (chunk.tag == kEntities)
                READ(load_entities(*world, r));
            else if (chunk.tag == kQuery)
                READ(load_query(ctx, *world, r));
            else
                READ(load_events(*world, r));
        }
    }
    r.rewind();
    while (r.next_chunk(&chunk)) {
        if (!perception_chunk_tag(chunk.tag)) continue;
        uint64_t id = 0;
        READ(r.get(&id));
        World* world = ctx.world(ages_envq_world{ id });
        if (!world) return AGES_ERR_CORRUPT_DATA;
        READ(perception_load_chunk(*world, chunk, r));
    }
    return AGES_OK;
}

#undef READ

}  // namespace

ages_result envq_state_save(ages_plugin_ctx& ctx, const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx.host, "envq", AGES_ENVQ_STATE_SCHEMA);
    w.begin_chunk(kPool, 1, AGES_CHUNK_REQUIRED);
    ctx.world_pool.save(w);
    w.end_chunk();
    w.begin_chunk(kTemplates, 1, 0);
    w.put(ctx.templates.size());
    for (uint32_t i = 0; i < ctx.templates.size(); ++i) {
        w.put(ctx.templates[i]->id);
        w.put(ctx.templates[i]->hash);
    }
    w.end_chunk();
    for (uint32_t i = 0; i < ctx.worlds.size(); ++i) {
        const World* world = ctx.worlds[i];
        if (!world) continue;
        save_world(*world, w);
        const ages_result r = perception_save(*world, w);
        if (r != AGES_OK) return r;
    }
    return w.finish(out);
}

ages_result envq_state_load(ages_plugin_ctx& ctx, const void* blob, uint64_t size)
{
    if (!blob) return AGES_ERR_INVALID_ARG;
    const ages_result r = load_all(ctx, blob, size);
    if (r != AGES_OK) worlds_clear(ctx);
    return r;
}

}  // namespace envq
}  // namespace ages
