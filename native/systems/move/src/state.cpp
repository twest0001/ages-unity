// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The state blob: MVWD (worlds), MVCH (characters), MVHI (history), all
// required, in that order, then the net track's MVNT. Loaded blobs are
// untrusted. Sets are not saved (the host registers them again first), nor is a
// query provider (a function pointer).
#include "src/net_api.hpp"
#include "src/runtime.hpp"

#ifdef AGES_MOVE_TEST_STATE_SCHEMA  // test-only image, see plugin.cpp
#define MOVE_STATE_SCHEMA AGES_MOVE_TEST_STATE_SCHEMA
#else
#define MOVE_STATE_SCHEMA AGES_MOVE_STATE_SCHEMA
#endif

namespace ages {
namespace move {

namespace {

constexpr uint32_t kChunkWorlds = AGES_FOURCC('M', 'V', 'W', 'D');
constexpr uint32_t kChunkCharacters = AGES_FOURCC('M', 'V', 'C', 'H');
constexpr uint32_t kChunkHistory = AGES_FOURCC('M', 'V', 'H', 'I');
constexpr uint32_t kChunkNet = AGES_FOURCC('M', 'V', 'N', 'T');
constexpr uint32_t kChunkVersion = 1;

struct Presented {
    ages_vec3 prev_position, last_position;
    ages_quat prev_orientation, last_orientation;
    ages_vec3 correction_offset;
};
static_assert(sizeof(Presented) == 68, "no padding");
static_assert(sizeof(PendingCommand) == 152 && sizeof(PendingInput) == 104 && sizeof(PrevEntry) == 424
                  && sizeof(PendingBody) == 80,
              "no padding");

#define AGES_TRY(expr)                           \
    do {                                         \
        const ages_result r_ = (expr);           \
        if (r_ != AGES_OK) return r_;            \
    } while (0)
#define AGES_CHECK(cond)                          \
    do {                                          \
        if (!(cond)) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

bool finite3(const ages_vec3& v) { return sim::Vec3(v).is_finite(); }

bool sync_valid(const Set& set, const ages_move_sync_state& s)
{
    return finite3(s.position) && finite3(s.velocity) && finite3(s.angular_velocity) && finite3(s.base_position)
        && finite3(s.move_direction_intent) && sim::Quat(s.orientation).is_finite()
        && sim::Quat(s.base_rotation).is_finite() && set.view.find_mode(s.mode) >= 0;
}

// ---- save -----------------------------------------------------------------------

void save_world(BlobWriter& b, const World& w)
{
    b.put(w.desc);
    b.put(w.next_tick);
    b.put(w.last_tick);
    b.put(w.resim_next);
    b.put(w.resim_end);
    b.put(w.stats);
    w.tags.save(b);
    const uint32_t bodies = w.bodies.size();
    b.put(bodies);
    if (bodies) b.write(w.bodies.data(), uint64_t(bodies) * sizeof(ages_move_body_pose));
    for (uint32_t i = 0; i < w.desc.history_capacity; ++i) {
        const BodyHistory& h = *w.body_history[i];
        const uint32_t n = h.tick == AGES_MOVE_NO_TICK ? 0 : h.poses.size();
        b.put(h.tick);
        b.put(n);
        if (n) b.write(h.poses.data(), uint64_t(n) * sizeof(ages_move_body_pose));
    }
    const uint32_t pending = w.pending_bodies.size();
    b.put(pending);
    if (pending) b.write(w.pending_bodies.data(), uint64_t(pending) * sizeof(PendingBody));
}

void save_character(BlobWriter& b, const Character& c)
{
    b.put(c.id);
    b.put(c.desc);
    b.put(c.state);
    b.put(c.input);
    b.put(c.next_id);
    const Presented p = {c.prev_position, c.last_position, c.prev_orientation, c.last_orientation,
                         c.correction_offset};
    b.put(p);
    const uint32_t commands = c.commands.size(), inputs = c.inputs.size();
    b.put(commands);
    if (commands) b.write(c.commands.data(), uint64_t(commands) * sizeof(PendingCommand));
    b.put(inputs);
    if (inputs) b.write(c.inputs.data(), uint64_t(inputs) * sizeof(PendingInput));
    b.put(c.prev_count);
    if (c.prev_count) b.write(c.prev, uint64_t(c.prev_count) * sizeof(PrevEntry));
}

void save_history(BlobWriter& b, const Character& c)
{
    const uint32_t capacity = c.world->desc.history_capacity;
    uint32_t used = 0;
    for (uint32_t i = 0; i < capacity; ++i)
        if (c.history[i].tick != AGES_MOVE_NO_TICK) ++used;
    b.put(used);
    for (uint32_t i = 0; i < capacity; ++i) {
        const HistorySlot& h = c.history[i];
        if (h.tick == AGES_MOVE_NO_TICK) continue;
        b.put(h.tick);
        b.put(h.command_count);
        b.put(h.input);
        b.put(h.start);
        b.put(h.end);
        if (h.command_count) b.write(h.commands, uint64_t(h.command_count) * sizeof(sim::Command));
    }
}

// ---- load -----------------------------------------------------------------------

// A count followed by that many elements, bounded before anything is allocated.
template <class T>
ages_result read_list(BlobReader& b, Array<T>& out, uint32_t max)
{
    uint32_t n = 0;
    AGES_TRY(b.get(&n));
    AGES_CHECK(n <= max);
    return b.read_array(&out, n);
}

bool poses_valid(const Array<ages_move_body_pose>& poses)
{
    for (uint32_t i = 0; i < poses.size(); ++i)
        if (!body_pose_valid(poses[i]) || (i && poses[i - 1].body >= poses[i].body)) return false;
    return true;
}

ages_result load_world(ages_plugin_ctx* ctx, BlobReader& b, uint64_t id)
{
    ages_move_world_desc d;
    AGES_TRY(b.get(&d));
    AGES_CHECK(world_desc_valid(d) && d.max_query_rounds != 0);
    World* w = world_new(ctx, d);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->id = id;
    ctx->worlds[HandlePool::index(id)] = w;

    AGES_TRY(b.get(&w->next_tick));
    AGES_TRY(b.get(&w->last_tick));
    AGES_TRY(b.get(&w->resim_next));
    AGES_TRY(b.get(&w->resim_end));
    AGES_TRY(b.get(&w->stats));
    AGES_CHECK(w->next_tick >= d.first_tick && w->next_tick <= (int64_t(1) << 61)
               && (w->last_tick == AGES_MOVE_NO_TICK || (w->last_tick >= 0 && w->last_tick <= w->next_tick))
               && (w->resim_next == AGES_MOVE_NO_TICK) == (w->resim_end == AGES_MOVE_NO_TICK)
               && (w->resim_next == AGES_MOVE_NO_TICK
                   || (w->resim_next >= 0 && w->resim_next <= w->resim_end && w->resim_end < w->next_tick)));
    AGES_TRY(w->tags.load(b));
    AGES_TRY(read_list(b, w->bodies, AGES_MOVE_MAX_BODIES));
    AGES_CHECK(poses_valid(w->bodies));
    for (uint32_t i = 0; i < d.history_capacity; ++i) {
        BodyHistory& h = *w->body_history[i];
        AGES_TRY(b.get(&h.tick));
        AGES_TRY(read_list(b, h.poses, AGES_MOVE_MAX_BODIES));
        if (h.tick == AGES_MOVE_NO_TICK) AGES_CHECK(h.poses.size() == 0);
        else AGES_CHECK(h.tick >= 0 && uint64_t(h.tick) % d.history_capacity == i && poses_valid(h.poses));
    }
    AGES_TRY(read_list(b, w->pending_bodies, AGES_MOVE_MAX_BODIES));
    for (uint32_t i = 0; i < w->pending_bodies.size(); ++i)
        AGES_CHECK(w->pending_bodies[i].tick >= 0 && body_pose_valid(w->pending_bodies[i].pose));
    return AGES_OK;
}

ages_result load_worlds(ages_plugin_ctx* ctx, BlobReader& b)
{
    AGES_TRY(ctx->world_pool.load(b));
    AGES_CHECK(ctx->world_pool.slot_count() <= AGES_MOVE_MAX_WORLDS);
    if (!ctx->worlds.resize(ctx->world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) AGES_TRY(load_world(ctx, b, ctx->world_pool.id_at(i)));
    AGES_CHECK(b.remaining() < 8);
    return AGES_OK;
}

ages_result load_character(ages_plugin_ctx* ctx, BlobReader& b, World& w)
{
    uint64_t id = 0;
    ages_move_character_desc d;
    AGES_TRY(b.get(&id));
    AGES_TRY(b.get(&d));
    AGES_CHECK(ctx->character_pool.valid(id) && !ctx->characters[HandlePool::index(id)] && character_desc_valid(d)
               && !sim::Vec3(d.gravity).is_zero());
    const Set* set = ctx->set(d.set_id);
    if (!set) {
        ctx->host.logf(AGES_LOG_ERROR, "move", "state needs set %llu, which is not registered",
                       static_cast<unsigned long long>(d.set_id));
        return AGES_ERR_NOT_FOUND;
    }
    Character* c = character_new(ctx, w);
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    c->id = id;
    c->desc = d;
    c->set = set;
    c->set_id = d.set_id;
    if (!w.characters.push(c)) {
        character_delete(ctx, c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->characters[HandlePool::index(id)] = c;
    if (net::character_created(ctx, *c) != AGES_OK) return AGES_ERR_OUT_OF_MEMORY;

    Presented p;
    AGES_TRY(b.get(&c->state));
    AGES_TRY(b.get(&c->input));
    AGES_TRY(b.get(&c->next_id));
    AGES_TRY(b.get(&p));
    ages_move_sync_state sync;
    AGES_CHECK(sim::validate_state(set->view, c->state));
    sync_of(c->state, sync);
    AGES_CHECK(sync_valid(*set, sync) && input_valid(c->input) && c->next_id != 0 && c->next_id < sim::kSimIdBit
               && finite3(p.prev_position) && finite3(p.last_position) && finite3(p.correction_offset)
               && sim::Quat(p.prev_orientation).is_finite() && sim::Quat(p.last_orientation).is_finite());
    c->prev_position = p.prev_position;
    c->last_position = p.last_position;
    c->prev_orientation = p.prev_orientation;
    c->last_orientation = p.last_orientation;
    c->correction_offset = p.correction_offset;

    AGES_TRY(read_list(b, c->commands, kMaxPendingCommands));
    for (uint32_t i = 0; i < c->commands.size(); ++i)
        AGES_CHECK(c->commands[i].tick >= 0 && (!i || c->commands[i - 1].tick <= c->commands[i].tick)
                   && command_valid(*set, c->commands[i].cmd));
    AGES_TRY(read_list(b, c->inputs, kMaxPendingInputs));
    for (uint32_t i = 0; i < c->inputs.size(); ++i)
        AGES_CHECK(c->inputs[i].tick >= 0 && (!i || c->inputs[i - 1].tick < c->inputs[i].tick)
                   && input_valid(c->inputs[i].input));
    AGES_TRY(b.get(&c->prev_count));
    if (c->prev_count > kMaxSlots) {
        c->prev_count = 0;
        return AGES_ERR_CORRUPT_DATA;
    }
    if (c->prev_count) AGES_TRY(b.read(c->prev, uint64_t(c->prev_count) * sizeof(PrevEntry)));
    for (uint32_t i = 0; i < c->prev_count; ++i) AGES_CHECK(c->prev[i].r.hit_count <= AGES_MOVE_MAX_HITS);
    return AGES_OK;
}

ages_result load_characters(ages_plugin_ctx* ctx, BlobReader& b)
{
    uint32_t version = 0, size = 0;
    AGES_TRY(b.get(&version));
    AGES_TRY(b.get(&size));
    // A newer library migrates older state layouts here.
    if (version != sim::kSimStateVersion || size != sizeof(sim::FullState)) return AGES_ERR_VERSION;
    AGES_TRY(ctx->character_pool.load(b));
    if (!ctx->characters.resize(ctx->character_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t total = 0;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World& w = *ctx->world(ctx->world_pool.id_at(i));
        uint32_t n = 0;
        AGES_TRY(b.get(&n));
        AGES_CHECK(n <= AGES_MOVE_MAX_CHARACTERS && n <= ctx->character_pool.size() - total);
        total += n;
        for (uint32_t k = 0; k < n; ++k) AGES_TRY(load_character(ctx, b, w));
    }
    AGES_CHECK(total == ctx->character_pool.size() && b.remaining() < 8);
    return AGES_OK;
}

ages_result load_slot(BlobReader& b, ages_plugin_ctx* ctx, Character& c)
{
    int64_t tick = 0;
    uint32_t commands = 0;
    AGES_TRY(b.get(&tick));
    AGES_TRY(b.get(&commands));
    AGES_CHECK(tick >= 0 && commands <= AGES_MOVE_MAX_COMMANDS_PER_TICK);
    HistorySlot& h = c.history[uint64_t(tick) % c.world->desc.history_capacity];
    AGES_CHECK(h.tick == AGES_MOVE_NO_TICK);
    AGES_TRY(b.get(&h.input));
    AGES_TRY(b.get(&h.start));
    AGES_TRY(b.get(&h.end));
    AGES_CHECK(input_valid(h.input) && sim::validate_state(c.set->view, h.start) && sync_valid(*c.set, h.end));
    if (commands) {
        h.commands = ctx->host.alloc<sim::Command>(commands, AGES_MEM_STATE);
        if (!h.commands) return AGES_ERR_OUT_OF_MEMORY;
        h.command_capacity = commands;
        AGES_TRY(b.read(h.commands, uint64_t(commands) * sizeof(sim::Command)));
        for (uint32_t i = 0; i < commands; ++i) AGES_CHECK(command_valid(*c.set, h.commands[i]));
    }
    h.command_count = commands;
    h.tick = tick;
    return AGES_OK;
}

ages_result load_histories(ages_plugin_ctx* ctx, BlobReader& b)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World& w = *ctx->world(ctx->world_pool.id_at(i));
        for (uint32_t k = 0; k < w.characters.size(); ++k) {
            uint32_t used = 0;
            AGES_TRY(b.get(&used));
            AGES_CHECK(used <= w.desc.history_capacity);
            for (uint32_t s = 0; s < used; ++s) AGES_TRY(load_slot(b, ctx, *w.characters[k]));
        }
    }
    AGES_CHECK(b.remaining() < 8);
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, BlobReader& b)
{
    uint32_t loaded = 0;  // MVWD, MVCH, MVHI in order
    ages_state_chunk chunk;
    while (b.next_chunk(&chunk)) {
        if (chunk.tag == kChunkWorlds || chunk.tag == kChunkCharacters || chunk.tag == kChunkHistory) {
            const uint32_t order = chunk.tag == kChunkWorlds ? 0u : chunk.tag == kChunkCharacters ? 1u : 2u;
            AGES_CHECK(order == loaded);
            if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
            if (order == 0) AGES_TRY(load_worlds(ctx, b));
            else if (order == 1) AGES_TRY(load_characters(ctx, b));
            else AGES_TRY(load_histories(ctx, b));
            ++loaded;
        } else if (chunk.tag == kChunkNet) {
            AGES_CHECK(loaded == 3);
            AGES_TRY(net::load(ctx, b, chunk.version));
        } else {
            AGES_CHECK(!(chunk.flags & AGES_CHUNK_REQUIRED));
        }
    }
    return loaded == 3 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i)
        if (ctx->world(ctx->world_pool.id_at(i))->in_tick) return AGES_ERR_STATE;

    BlobWriter b(ctx->host, "move", MOVE_STATE_SCHEMA);
    b.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->world_pool.save(b);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) save_world(b, *ctx->world(ctx->world_pool.id_at(i)));
    b.end_chunk();

    b.begin_chunk(kChunkCharacters, kChunkVersion, AGES_CHUNK_REQUIRED);
    b.put(uint32_t(sim::kSimStateVersion));
    b.put(uint32_t(sizeof(sim::FullState)));
    ctx->character_pool.save(b);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World& w = *ctx->world(ctx->world_pool.id_at(i));
        const uint32_t n = w.characters.size();
        b.put(n);
        for (uint32_t k = 0; k < n; ++k) save_character(b, *w.characters[k]);
    }
    b.end_chunk();

    b.begin_chunk(kChunkHistory, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World& w = *ctx->world(ctx->world_pool.id_at(i));
        for (uint32_t k = 0; k < w.characters.size(); ++k) save_history(b, *w.characters[k]);
    }
    b.end_chunk();

    if (!net::save(ctx, b)) return AGES_ERR_OUT_OF_MEMORY;
    return b.finish(out);
}

ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->world_pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "move");
    if (r != AGES_OK) return r;
    if (b.schema() != MOVE_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_all(ctx);
    r = load_chunks(ctx, b);
    if (r != AGES_OK) clear_all(ctx);  // leave the context valid and empty
    return r;
}

}  // namespace move
}  // namespace ages
