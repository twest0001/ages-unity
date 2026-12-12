// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The fixed tick (docs/systems/move/DESIGN.md 5.2-5.3). Every round re-runs a
// character's whole tick from its start state. Query n of the run uses journal
// slot n: the same request with a real answer returns it; anything else is
// emitted and answered with a guess. A run that used no guess is final.
#include "src/net_api.hpp"
#include "src/runtime.hpp"

namespace ages {
namespace move {

namespace {

constexpr uint32_t kPerRound = AGES_MOVE_MAX_QUERIES_PER_ROUND;
const ages_move_query_result kNoHits = {};

struct Run {
    Character* c;
    uint32_t index;
    int32_t speculation;
    uint32_t slot;
    ages_move_query* out;  // queries of this round, `capacity` entries
    uint32_t capacity;
    uint32_t emitted;
    uint32_t guessed;      // of the emitted, those that followed a guess
    bool speculated;
    bool overflow;
};

// What an unanswered query pretends to have found. It only decides how many
// rounds a tick takes, never its result.
void guess(const Run& run, uint32_t slot, const ages_move_query& q, ages_move_query_result& out)
{
    const Character& c = *run.c;
    memset(&out, 0, sizeof(out));
    if (run.speculation == AGES_MOVE_SPECULATE_CLEAR || slot >= c.prev_count || c.prev[slot].q.kind != q.kind)
        return;
    const PrevEntry& p = c.prev[slot];
    out = p.r;
    const sim::Vec3 moved = sim::Vec3(q.start) - sim::Vec3(p.q.start);
    for (uint32_t i = 0; i < out.hit_count; ++i) {
        out.hits[i].location = sim::Vec3(out.hits[i].location) + moved;
        out.hits[i].impact_point = sim::Vec3(out.hits[i].impact_point) + moved;
    }
}

const ages_move_query_result& answer(void* user, const ages_move_query& in)
{
    Run& run = *static_cast<Run*>(user);
    Character& c = *run.c;
    const uint32_t slot = run.slot;
    if (slot >= kMaxSlots) {
        run.overflow = true;
        return kNoHits;
    }
    ++run.slot;

    ages_move_query q = in;
    q.character.id = c.id;
    q.user = c.desc.user;
    q.character_index = run.index;
    q.slot = slot;
    q.channel = c.desc.channel;

    JournalEntry& e = c.journal[slot];
    const bool same = (e.flags & kEntryFilled) && memcmp(&e.q, &q, sizeof(q)) == 0;
    if (same && (e.flags & kEntryReal)) return e.r;
    if (!same) {
        e.q = q;
        e.flags = kEntryFilled;
    }
    if (run.emitted < run.capacity) {
        run.out[run.emitted++] = q;
        e.flags |= kEntryPending;
        if (run.speculated) ++run.guessed;
    }
    guess(run, slot, q, e.r);
    run.speculated = true;
    return e.r;
}

// One run of one character. Returns the number of queries written to `out`.
uint32_t run_character(ages_plugin_ctx* ctx, World& w, Character& c, uint32_t index, ages_move_query* out,
                       uint32_t capacity)
{
    Run run = {};
    run.c = &c;
    run.index = index;
    run.speculation = w.desc.speculation;
    run.out = out;
    run.capacity = capacity;

    sim::SimTickArgs a = {};
    a.set = &c.set->view;
    a.tags = &w.tags;
    a.space = &c.space;
    a.units.meters_per_unit = ctx->space.meters_per_unit;
    a.input = &c.tick_input;
    a.commands = c.tick_commands;
    a.command_count = c.tick_command_count;
    if (const BodyHistory* b = w.body_history[uint64_t(w.tick) % w.desc.history_capacity]) {
        if (b->tick == w.tick) {
            a.bodies = b->poses.data();
            a.body_count = b->poses.size();
        }
    }
    a.gravity = c.desc.gravity;
    a.dt = float(w.desc.tick_seconds);
    a.step_ms = a.dt * 1000.0f;
    a.base_time_ms = double(w.tick) * w.desc.tick_seconds * 1000.0;
    a.tick = w.tick;
    a.resim = w.resim;
    a.capsule = c.desc.capsule;
    a.flags = c.desc.flags;
    a.plane_normal = c.desc.plane_normal;
    a.plane_origin = c.desc.plane_origin;

    sim::FullState state;
    memcpy(static_cast<void*>(&state), &c.start, sizeof(state));
    sim::EventSink events;
    events.clear();
    sim::QueryHook hook = {&run, answer};
    ctx->simulate(a, state, hook, events);

    c.speculated += run.guessed;
    if (!run.speculated) {
        if (run.overflow) {
            c.budget = true;  // more queries than the journal holds, on real answers
        } else {
            c.final = true;
            c.query_count = run.slot;
            memcpy(static_cast<void*>(&c.staged), &state, sizeof(state));
            memcpy(static_cast<void*>(&c.events), &events, sizeof(events));
        }
    }
    return run.emitted;
}

// Copies a host or provider result into a journal slot: unused hits zeroed,
// hits with non-finite numbers dropped, other characters added.
void store_result(const World& w, Character& c, uint32_t index, JournalEntry& e, const ages_move_query_result& in)
{
    ages_move_query_result& r = e.r;
    memset(&r, 0, sizeof(r));
    r.flags = in.flags
        & (AGES_MOVE_RESULT_OVERLAP_BLOCKED | AGES_MOVE_RESULT_NAV_FOUND | AGES_MOVE_RESULT_TRUNCATED);
    const uint32_t n = in.hit_count < AGES_MOVE_MAX_HITS ? in.hit_count : AGES_MOVE_MAX_HITS;
    for (uint32_t i = 0; i < n; ++i) {
        const ages_move_hit& h = in.hits[i];
        if (sim::is_finite(h.time) && sim::is_finite(h.distance) && sim::is_finite(h.penetration_depth)
            && sim::is_finite(h.walkable_slope_cos) && sim::Vec3(h.location).is_finite()
            && sim::Vec3(h.normal).is_finite() && sim::Vec3(h.impact_point).is_finite()
            && sim::Vec3(h.impact_normal).is_finite())
            r.hits[r.hit_count++] = h;
    }
    if (w.desc.flags & AGES_MOVE_WORLD_CHARACTER_COLLISION) merge_characters(w, index, e.q, r, c.space);
    e.flags = kEntryFilled | kEntryReal;
}

void run_with_provider(ages_plugin_ctx* ctx, World& w, Character& c, uint32_t index)
{
    ages_move_query queries[kPerRound];
    ages_move_query_result results[kPerRound];
    // Every pass answers at least one more slot, so this ends.
    for (uint32_t pass = 0; pass <= kMaxSlots && !c.final && !c.budget; ++pass) {
        const uint32_t n = run_character(ctx, w, c, index, queries, kPerRound);
        if (c.final || c.budget || n == 0) break;
        memset(static_cast<void*>(results), 0, n * sizeof(results[0]));
        if (w.provider.query(w.provider.user, queries, n, results) < 0) {
            c.budget = true;
            break;
        }
        for (uint32_t i = 0; i < n; ++i) store_result(w, c, index, c.journal[queries[i].slot], results[i]);
    }
}

// Moves what is due at `tick` from the pending lists into the tick's input and
// commands. Commands past the per-tick limit wait for the next tick.
void take_pending(Character& c, int64_t tick)
{
    uint32_t used = 0;
    bool written = false;
    while (used < c.inputs.size() && c.inputs[used].tick <= tick) {
        if (c.inputs[used].tick == tick) {
            c.input = c.inputs[used].input;
            written = true;
        }
        ++used;
    }
    for (uint32_t i = 0; i < used; ++i) c.inputs.remove_at(0);
    if (!written) {
        // No input for this tick: held controls stay, one-shot ones do not.
        c.input.flags &= ~(AGES_MOVE_INPUT_JUMP_JUST_PRESSED | AGES_MOVE_INPUT_HAS_ROOT_MOTION);
        c.input.root_motion_translation = ages_vec3{0.0f, 0.0f, 0.0f};
        c.input.root_motion_rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    }
    c.tick_input = c.input;

    c.tick_command_count = 0;
    while (c.commands.size() && c.commands[0].tick <= tick
           && c.tick_command_count < AGES_MOVE_MAX_COMMANDS_PER_TICK) {
        memcpy(static_cast<void*>(&c.tick_commands[c.tick_command_count++]), &c.commands[0].cmd, sizeof(sim::Command));
        c.commands.remove_at(0);
    }
}

void snapshot_bodies(ages_plugin_ctx* ctx, World& w, int64_t tick)
{
    uint32_t keep = 0;
    for (uint32_t i = 0; i < w.pending_bodies.size(); ++i) {
        const PendingBody p = w.pending_bodies[i];
        if (p.tick > tick) {
            w.pending_bodies[keep++] = p;
            continue;
        }
        const ages_move_world world = {w.id};  // tick == next_tick here
        bodies_write(ctx, world, tick, &p.pose, 1);
    }
    w.pending_bodies.resize(keep);
    BodyHistory& h = *w.body_history[uint64_t(tick) % w.desc.history_capacity];
    h.poses.clear();
    if (h.poses.append(w.bodies.data(), w.bodies.size())) h.tick = tick;
    else h.tick = AGES_MOVE_NO_TICK;
}

// The next tick's speculation source. A final tick keeps its run's queries,
// which are the same whatever the rounds were. A tick that ran out of rounds
// keeps what was answered: it starts from the same state next time, so without
// this a character whose cold run needs more rounds than the budget never gets
// past it.
void keep_for_speculation(Character& c)
{
    uint32_t n = c.final ? 0 : c.prev_count;
    const uint32_t end = c.final ? c.query_count : kMaxSlots;
    for (uint32_t k = 0; k < end; ++k) {
        const JournalEntry& e = c.journal[k];
        if (!c.final && !(e.flags & kEntryReal)) continue;
        for (; n < k; ++n) c.prev[n].q.kind = 0;  // matches no query
        c.prev[k].q = e.q;
        c.prev[k].r = e.r;
        if (n == k) ++n;
    }
    c.prev_count = n;
}

void remember(ages_plugin_ctx* ctx, World& w, Character& c)
{
    HistorySlot& h = c.history[uint64_t(w.tick) % w.desc.history_capacity];
    h.tick = AGES_MOVE_NO_TICK;
    if (c.tick_command_count > h.command_capacity) {
        sim::Command* bigger = ctx->host.alloc<sim::Command>(c.tick_command_count, AGES_MEM_STATE);
        if (!bigger) {
            ctx->host.logf(AGES_LOG_ERROR, "move", "out of memory: tick %lld left out of history",
                           static_cast<long long>(w.tick));
            return;
        }
        ctx->host.free(h.commands);
        h.commands = bigger;
        h.command_capacity = c.tick_command_count;
    }
    h.command_count = c.tick_command_count;
    if (c.tick_command_count)
        memcpy(static_cast<void*>(h.commands), c.tick_commands, c.tick_command_count * sizeof(sim::Command));
    h.input = c.tick_input;
    memcpy(static_cast<void*>(&h.start), &c.start, sizeof(h.start));
    sync_of(c.state, h.end);
    h.tick = w.tick;
}

void write_events(const Character& c, const World& w, const ages_view& view, uint32_t& count)
{
    for (uint32_t i = 0; i < c.events.count; ++i) {
        const sim::SimEvent& s = c.events.events[i];
        ages_move_event e;
        memset(&e, 0, sizeof(e));
        e.character.id = c.id;
        e.user = c.desc.user;
        e.tick = w.tick;
        e.kind = s.kind;
        e.flags = w.resim ? AGES_MOVE_EVENTF_RESIM : 0u;
        e.a = s.a;
        e.b = s.b;
        e.v0 = s.v0;
        e.v1 = s.v1;
        e.hit = s.hit;
        memcpy(static_cast<uint8_t*>(view.data) + uint64_t(count) * view.stride, &e, sizeof(e));
        ++count;
    }
}

}  // namespace

ages_result tick_begin(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, uint32_t flags, uint32_t* out_count)
{
    if (!ctx || !out_count || (flags & ~AGES_MOVE_TICK_RESIM)) return AGES_ERR_INVALID_ARG;
    World* wp = ctx->world(world.id);
    if (!wp) return AGES_ERR_INVALID_HANDLE;
    World& w = *wp;
    if (w.in_tick) return AGES_ERR_STATE;
    const bool resim = (flags & AGES_MOVE_TICK_RESIM) != 0;
    if (resim != (w.resim_next != AGES_MOVE_NO_TICK)) return AGES_ERR_STATE;
    if (tick != (resim ? w.resim_next : w.next_tick)) return AGES_ERR_INVALID_ARG;

    const uint32_t n = w.characters.size();
    if (!w.active.resize(n) || !w.capsules.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    // A re-simulation reads inputs, commands and bodies from history.
    if (!resim) snapshot_bodies(ctx, w, tick);
    w.tick = tick;
    w.resim = resim;
    w.round_budget = w.desc.max_query_rounds;

    for (uint32_t i = 0; i < n; ++i) {
        Character& c = *w.characters[i];
        w.active[i] = &c;
        memcpy(static_cast<void*>(&c.start), &c.state, sizeof(c.state));
        c.space = space_of(*ctx, c);
        const HistorySlot* h = resim ? history_find(c, tick) : nullptr;
        if (h) {
            c.input = h->input;
            c.tick_input = h->input;
            c.tick_command_count = h->command_count;
            if (h->command_count)
                memcpy(static_cast<void*>(c.tick_commands), h->commands, h->command_count * sizeof(sim::Command));
        } else if (!resim) {
            take_pending(c, tick);
        } else {
            c.tick_input = c.input;
            c.tick_command_count = 0;
        }
        for (uint32_t k = 0; k < kMaxSlots; ++k) c.journal[k].flags = 0;
        c.final = false;
        c.budget = false;
        c.query_count = 0;
        c.emitted = 0;
        c.speculated = 0;
        c.rounds = 0;
        c.events.clear();
    }
    w.in_tick = true;
    net::tick_begin(ctx, w);  // may replace inputs or inject corrections

    for (uint32_t i = 0; i < n; ++i) {
        const Character& c = *w.characters[i];
        ages_move_sync_state sync;
        sync_of(c.start, sync);
        const ages_move_capsule capsule = sim::capsule(c.start);
        BodyCapsule& b = w.capsules[i];
        b.position = sync.position;
        b.radius = capsule.radius;
        b.half_height = capsule.half_height;
        b.axis = c.space.up_of(sim::Quat(sync.orientation));
    }
    *out_count = n;
    return AGES_OK;
}

ages_result step_range(ages_plugin_ctx* ctx, const ages_move_step_packet* packet, uint32_t begin, uint32_t end,
                       uint32_t* out_count)
{
    if (!ctx || !packet || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* wp = ctx->world(packet->world.id);
    if (!wp) return AGES_ERR_INVALID_HANDLE;
    World& w = *wp;
    if (!w.in_tick) return AGES_ERR_STATE;
    if (begin > end || end > w.active.size()) return AGES_ERR_INVALID_ARG;
    const ages_view* view = packet->queries;
    const bool provider = w.provider.query != nullptr;
    if (!provider && end > begin
        && (!view || !view->data || view->stride < sizeof(ages_move_query)
            || view->count < uint64_t(end - begin) * kPerRound))
        return AGES_ERR_INVALID_ARG;
    if (packet->round >= w.round_budget) return AGES_OK;  // tick_end settles what is left

    ages_move_query queries[kPerRound];
    for (uint32_t i = begin; i < end; ++i) {
        Character* c = w.active[i];
        if (!c || c->final || c->budget) continue;
        if (provider) {
            run_with_provider(ctx, w, *c, i);
            continue;
        }
        const uint32_t n = run_character(ctx, w, *c, i, queries, kPerRound);
        if (c->final || c->budget) continue;
        if (n) {
            c->rounds = packet->round + 1;
            c->emitted += n;
        }
        for (uint32_t k = 0; k < n; ++k) {
            memcpy(static_cast<uint8_t*>(view->data) + uint64_t(*out_count) * view->stride, &queries[k],
                   sizeof(queries[k]));
            ++*out_count;
        }
    }
    return AGES_OK;
}

ages_result resolve_range(ages_plugin_ctx* ctx, const ages_move_resolve_packet* packet, uint32_t begin, uint32_t end)
{
    if (!ctx || !packet) return AGES_ERR_INVALID_ARG;
    World* wp = ctx->world(packet->world.id);
    if (!wp) return AGES_ERR_INVALID_HANDLE;
    World& w = *wp;
    if (!w.in_tick) return AGES_ERR_STATE;
    const ages_cview* qs = packet->queries;
    const ages_cview* rs = packet->results;
    if (begin == end) return AGES_OK;
    if (begin > end || !qs || !rs || !qs->data || !rs->data || qs->count < end || rs->count < end
        || qs->stride < sizeof(ages_move_query) || rs->stride < sizeof(ages_move_query_result))
        return AGES_ERR_INVALID_ARG;

    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_move_query q;
        memcpy(&q, static_cast<const uint8_t*>(qs->data) + uint64_t(i) * qs->stride, sizeof(q));
        Character* c = q.character_index < w.active.size() ? w.active[q.character_index] : nullptr;
        if (!c || c->id != q.character.id || q.slot >= kMaxSlots) {
            // A character destroyed since step_range just drops its answers.
            if (q.character_index >= w.active.size() || q.slot >= kMaxSlots) first = AGES_ERR_INVALID_ARG;
            continue;
        }
        JournalEntry& e = c->journal[q.slot];
        if (!(e.flags & kEntryPending) || memcmp(&e.q, &q, sizeof(q)) != 0) {
            first = AGES_ERR_INVALID_ARG;
            continue;
        }
        ages_move_query_result result;
        memcpy(&result, static_cast<const uint8_t*>(rs->data) + uint64_t(i) * rs->stride, sizeof(result));
        store_result(w, *c, q.character_index, e, result);
    }
    return first;
}

ages_result tick_end(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* events, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* wp = ctx->world(world.id);
    if (!wp) return AGES_ERR_INVALID_HANDLE;
    World& w = *wp;
    if (!w.in_tick) return AGES_ERR_STATE;
    if (w.active.size()
        && (!events || !events->data || events->stride < sizeof(ages_move_event)
            || events->count < uint64_t(w.active.size()) * AGES_MOVE_MAX_EVENTS_PER_TICK))
        return AGES_ERR_BUFFER_TOO_SMALL;

    ages_move_world_stats stats = w.stats;
    stats.last_tick = w.tick;
    stats.rounds = stats.queries = stats.speculated = stats.budget_exceeded = 0;

    for (uint32_t i = 0; i < w.active.size(); ++i) {
        Character* cp = w.active[i];
        if (!cp) continue;
        Character& c = *cp;
        // The host's last results may be enough to finish.
        if (!c.final && !c.budget) run_character(ctx, w, c, i, nullptr, 0);
        if (!c.final) {
            c.budget = true;
            memcpy(static_cast<void*>(&c.staged), &c.start, sizeof(c.start));
            c.events.clear();
            c.events.emit(AGES_MOVE_EVENT_QUERY_BUDGET);
            ++stats.budget_exceeded;
        }
        memcpy(static_cast<void*>(&c.state), &c.staged, sizeof(c.state));
        net::tick_events(c);
        write_events(c, w, *events, *out_count);
        remember(ctx, w, c);

        keep_for_speculation(c);

        ages_move_sync_state sync;
        sync_of(c.state, sync);
        c.prev_position = c.last_position;
        c.prev_orientation = c.last_orientation;
        c.last_position = sync.position;
        c.last_orientation = sync.orientation;
        for (uint32_t k = 0; k < c.events.count; ++k)
            if (c.events.events[k].kind == AGES_MOVE_EVENT_TELEPORT_SUCCEEDED) {
                c.prev_position = c.last_position;
                c.prev_orientation = c.last_orientation;
            }

        if (c.rounds > stats.rounds) stats.rounds = c.rounds;
        stats.queries += c.emitted;
        stats.speculated += c.speculated;
    }
    if (stats.rounds > stats.max_rounds_seen) stats.max_rounds_seen = stats.rounds;
    w.stats = stats;
    w.stats.corrections = 0;

    w.last_tick = w.tick;
    if (w.resim) {
        if (w.tick >= w.resim_end) w.resim_next = w.resim_end = AGES_MOVE_NO_TICK;
        else w.resim_next = w.tick + 1;
    } else {
        w.next_tick = w.tick + 1;
    }
    w.in_tick = false;
    w.resim = false;
    net::tick_end(ctx, w);
    return AGES_OK;
}

ages_result rewind(ages_plugin_ctx* ctx, World& w, int64_t tick)
{
    (void)ctx;
    if (w.in_tick) return AGES_ERR_STATE;
    const int64_t last = w.next_tick - 1;
    if (tick < w.desc.first_tick || tick > last) return AGES_ERR_INVALID_ARG;
    if (last - tick >= int64_t(w.desc.history_capacity)) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < w.characters.size(); ++i) {
        Character& c = *w.characters[i];
        const HistorySlot* h = history_find(c, tick);
        if (!h) continue;  // joined later
        memcpy(static_cast<void*>(&c.state), &h->start, sizeof(c.state));
    }
    w.resim_next = tick;
    w.resim_end = last;
    return AGES_OK;
}

}  // namespace move
}  // namespace ages
