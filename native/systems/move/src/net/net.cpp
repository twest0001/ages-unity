// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Prediction and networking (docs/systems/move/DESIGN.md 9): the four net table
// entries and the hooks the runtime calls (src/net_api.hpp). The rules are the
// ported ones in epic/np/; this is their glue to the history ring.
//
// Ticks. Each world numbers its own. The server's owner state says which client
// input tick it had last used after server tick S; the client compares it with
// its own history at that tick I, and a disagreement means re-simulating from
// I + 1 with the server's state as that tick's start.
#include <string.h>

#include "src/net/net_impl.hpp"
#include "src/net_api.hpp"

namespace ages {
namespace move {
namespace net {

namespace {

namespace np = sim::np;

constexpr uint32_t kChunkNet = AGES_FOURCC('M', 'V', 'N', 'T');
constexpr uint32_t kChunkVersion = 1;

uint32_t slot_of(const World& w, int64_t tick) { return uint32_t(uint64_t(tick) % w.desc.history_capacity); }

float units_cm(const ages_plugin_ctx& ctx, float cm)
{
    const sim::Units units = {ctx.space.meters_per_unit};
    return units.cm(cm);
}

void character_reset(NetCharacter& n)
{
    memset(static_cast<void*>(&n), 0, sizeof(n));
    np::remote_input_reset(n.remote);
    n.last_input = neutral_input();
    for (uint32_t i = 0; i < np::kInputCapacity; ++i) {
        n.ring_tick[i] = -1;
        n.ring[i] = neutral_input();
    }
    n.last_state_tick = -1;
    n.correction_tick = -1;
    np::proxy_reset(n.proxy);
    for (uint32_t i = 0; i < AGES_MOVE_MAX_HISTORY; ++i) n.consumed[i] = Consumed{-1, -1};
}

// ---- the server's input for this tick ------------------------------------------------

void feed_remote(const World& w, Character& c, NetCharacter& n)
{
    const int64_t tick = np::remote_input_consume(n.remote);
    const uint32_t slot = tick >= 0 ? uint32_t(uint64_t(tick) % np::kInputCapacity) : 0u;
    if (tick >= 0) n.consumed_any = 1;
    if (tick >= 0 && n.ring_tick[slot] == tick) {
        n.last_input = n.ring[slot];
    } else {
        // Nothing to use (fault, starvation or a lost tick): hold the previous
        // controls, fading, without its one-shot parts.
        ages_move_input& in = n.last_input;
        in.flags &= ~(AGES_MOVE_INPUT_JUMP_JUST_PRESSED | AGES_MOVE_INPUT_HAS_ROOT_MOTION);
        in.root_motion_translation = ages_vec3{0.0f, 0.0f, 0.0f};
        in.root_motion_rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
        in.move_input = sim::Vec3(in.move_input) * (1.0f - np::kRepeatDecay);
    }
    c.input = n.last_input;
    c.tick_input = n.last_input;
    n.consumed[slot_of(w, w.tick)] = Consumed{w.tick, n.consumed_any ? n.remote.last_consumed : -1};
}

// ---- corrections ----------------------------------------------------------------------

// The re-simulation reached the tick a received state starts.
void inject(const World& w, Character& c, NetCharacter& n)
{
    if (n.correction_tick < w.tick) {
        n.has_correction = 0;  // from before the rollback
    } else if (n.correction_tick == w.tick && history_find(c, w.tick - 1)) {
        ages_move_sync_state before, after;
        sync_of(c.start, before);
        memcpy(static_cast<void*>(&c.start), &n.correction, sizeof(c.start));
        sync_of(c.start, after);
        if (n.diverged) {
            n.error = sim::Vec3(before.position) - sim::Vec3(after.position);
            n.report = 1;
        }
        n.has_correction = 0;
    }
}

// A correction for the state the character is in now: nothing to re-simulate.
void apply_direct(World& w, Character& c, NetCharacter& n)
{
    ages_move_sync_state before, after;
    sync_of(c.state, before);
    memcpy(static_cast<void*>(&c.state), &n.correction, sizeof(c.state));
    sync_of(c.state, after);

    // What is on screen stays; the difference fades out (present_range).
    const sim::Vec3 shown = sim::Vec3(c.last_position) + sim::Vec3(c.correction_offset);
    const sim::Vec3 delta = sim::Vec3(after.position) - sim::Vec3(c.last_position);
    c.prev_position = sim::Vec3(c.prev_position) + delta;
    c.last_position = after.position;
    c.last_orientation = after.orientation;
    c.correction_offset = shown - sim::Vec3(after.position);

    if (HistorySlot* h = history_find(c, w.last_tick)) h->end = after;
    n.error = sim::Vec3(before.position) - sim::Vec3(after.position);
    n.report = 1;
    n.has_correction = 0;
}

void finish_resimulation(World& w)
{
    for (uint32_t i = 0; i < w.characters.size(); ++i) {
        Character& c = *w.characters[i];
        NetCharacter* n = net_of(c);
        if (!n) continue;
        if (n->smoothing) {
            c.correction_offset = sim::Vec3(n->shown_before) - sim::Vec3(c.last_position);
            n->smoothing = 0;
        }
        if (n->has_correction && n->correction_tick == w.next_tick && n->diverged) apply_direct(w, c, *n);
        n->has_correction = 0;
    }
    net_of(w)->resimulating = 0;
}

// ---- simulated proxies -----------------------------------------------------------------

// A proxy is not simulated: its state for the tick is the authority's, delayed.
void hold_proxy(const ages_plugin_ctx& ctx, const World& w, Character& c, NetCharacter& n)
{
    np::ProxyBuffer& buffer = n.proxy;
    if (!w.resim) {
        const int64_t delay = np::round_to_int(double(np::kInterpolationSeconds) / w.desc.tick_seconds);
        np::proxy_advance(buffer, delay > 0 ? delay : 1);
    }
    const int64_t at = buffer.render - (w.resim ? w.resim_end - w.tick : 0);

    memcpy(static_cast<void*>(&c.staged), &c.start, sizeof(c.start));
    np::ProxySample s;
    if (np::proxy_sample(buffer, at, units_cm(ctx, np::kTeleportCm), s) && c.set->view.find_mode(s.mode) >= 0) {
        ages_move_sync_state sync;
        sync_of(c.staged, sync);
        sync.position = s.position;
        sync.velocity = s.velocity;
        sync.orientation = s.orientation;
        sync.mode = s.mode;
        sync.angular_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
        sync.move_direction_intent = ages_vec3{0.0f, 0.0f, 0.0f};
        sync.base_body = s.base_body;
        sync.base_bone = s.base_bone;
        sync.base_position = s.base_position;
        sync.base_rotation = s.base_rotation;
        sim::set_sync_state(c.set->view, c.staged, sync);
        ages_move_capsule shape = c.desc.capsule;
        if (s.half_height >= shape.radius) shape.half_height = s.half_height;
        sim::set_capsule(c.staged, shape);
        c.staged.sync.flags
            = s.flags & (AGES_MOVE_SYNC_ON_GROUND | AGES_MOVE_SYNC_IN_AIR | AGES_MOVE_SYNC_CROUCHED);
    }
    c.events.clear();
    c.query_count = 0;
    c.final = true;
}

// ---- receiving ----------------------------------------------------------------------------

// Normalised as inputs_write leaves them: renormalising would change the bits.
bool unit_quat(const ages_quat& q)
{
    const float length_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return length_sq > 0.998f && length_sq < 1.002f;
}

ages_result receive_inputs(NetCharacter& n, const Head& head, Reader& r)
{
    const uint32_t count = head.count;
    if (count == 0 || count > AGES_MOVE_NET_MAX_INPUTS || head.tick < int64_t(count) - 1)
        return AGES_ERR_CORRUPT_DATA;
    ages_move_input inputs[AGES_MOVE_NET_MAX_INPUTS];
    if (!read_inputs(r, inputs, count) || !r.done()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i)
        if (!input_valid(inputs[i]) || !unit_quat(inputs[i].control_rotation)
            || !unit_quat(inputs[i].root_motion_rotation))
            return AGES_ERR_CORRUPT_DATA;

    const int64_t first = head.tick - int64_t(count) + 1;
    np::remote_input_receive(n.remote, first, head.tick);
    n.has_remote = 1;
    for (uint32_t i = 0; i < count; ++i) {
        const int64_t tick = first + int64_t(i);
        if (tick <= n.remote.last_consumed) continue;
        const uint32_t slot = uint32_t(uint64_t(tick) % np::kInputCapacity);
        if (n.ring_tick[slot] > tick) continue;  // a late packet does not undo a newer one
        n.ring_tick[slot] = tick;
        n.ring[slot] = inputs[i];
    }
    return AGES_OK;
}

ages_result receive_owner(World& w, Character& c, NetCharacter& n, const Head& head, Reader& r)
{
    int64_t consumed = -1;
    sim::FullState state;
    if (head.count != 1 || !read_owner(r, consumed, state) || !r.done() || !sim::validate_state(c.set->view, state))
        return AGES_ERR_CORRUPT_DATA;
    if (w.resim_next != AGES_MOVE_NO_TICK) return AGES_ERR_STATE;
    if (head.tick <= n.last_state_tick) return AGES_OK;  // late or repeated
    n.last_state_tick = head.tick;
    // Nothing to compare with: the server has used none of our inputs yet, or the
    // tick is no longer (or not yet) in history.
    if (consumed < 0 || consumed > w.last_tick || !history_find(c, consumed)) return AGES_OK;

    // Layered moves carry the server's simulation times.
    const int64_t offset = head.tick - consumed;
    for (uint32_t i = 0; i < state.move_count; ++i) {
        state.moves[i].start_ms = np::rebase_ms(state.moves[i].start_ms, offset, w.desc.tick_seconds);
        if (state.moves[i].last_jump_ms != 0.0)
            state.moves[i].last_jump_ms = np::rebase_ms(state.moves[i].last_jump_ms, offset, w.desc.tick_seconds);
    }
    memcpy(static_cast<void*>(&n.correction), &state, sizeof(state));
    n.correction_tick = consumed + 1;
    n.has_correction = 1;
    n.fresh = 1;
    return AGES_OK;
}

ages_result receive_proxy(const ages_plugin_ctx& ctx, Character& c, NetCharacter& n, const Head& head, Reader& r)
{
    np::ProxySample s;
    if (head.count != 1 || !read_proxy(r, s, ctx.space.meters_per_unit) || !r.done()
        || c.set->view.find_mode(s.mode) < 0)
        return AGES_ERR_CORRUPT_DATA;
    s.tick = head.tick;
    np::proxy_push(n.proxy, s);
    return AGES_OK;
}

ages_result receive_one(ages_plugin_ctx* ctx, World& w, const ages_move_net_packet& p)
{
    Character* c = ctx->character(p.character.id);
    if (!c || c->world != &w || !net_of(*c)) return AGES_ERR_INVALID_HANDLE;
    NetCharacter& n = *net_of(*c);
    Head head;
    Reader r;
    if (!open_packet(p.data, p.size, head, r)) return AGES_ERR_CORRUPT_DATA;
    // A packet of another kind than the receiver's role takes is as bad as noise.
    if (head.kind == kKindInputs && c->desc.role == AGES_MOVE_ROLE_AUTHORITY) return receive_inputs(n, head, r);
    if (head.kind == kKindOwner && c->desc.role == AGES_MOVE_ROLE_AUTONOMOUS)
        return receive_owner(w, *c, n, head, r);
    if (head.kind == kKindProxy && c->desc.role == AGES_MOVE_ROLE_SIMULATED)
        return receive_proxy(*ctx, *c, n, head, r);
    return AGES_ERR_CORRUPT_DATA;
}

// Compares the newest state of each character with what it predicted, then
// settles what each correction is for.
void reconcile(const ages_plugin_ctx& ctx, World& w)
{
    NetWorld& nw = *net_of(w);
    const float tolerance = units_cm(ctx, np::kReconcileCm);
    for (uint32_t i = 0; i < w.characters.size(); ++i) {
        Character& c = *w.characters[i];
        NetCharacter* n = net_of(c);
        if (!n || !n->fresh) continue;
        n->fresh = 0;
        const HistorySlot* h = history_find(c, n->correction_tick - 1);
        ages_move_sync_state authority;
        sync_of(n->correction, authority);
        n->diverged = h && np::should_reconcile(h->end, authority, tolerance) ? 1u : 0u;
        if (!n->diverged) continue;
        ++w.stats.corrections;
        if (n->correction_tick < w.next_tick)
            nw.pending_from = np::earliest_rollback(nw.pending_from, n->correction_tick);
    }
    for (uint32_t i = 0; i < w.characters.size(); ++i) {
        Character& c = *w.characters[i];
        NetCharacter* n = net_of(c);
        if (!n || !n->has_correction || w.resim_next != AGES_MOVE_NO_TICK) continue;
        if (nw.pending_from == AGES_MOVE_NO_TICK) {
            // No rollback: agreeing states are dropped.
            if (n->diverged && n->correction_tick == w.next_tick) apply_direct(w, c, *n);
            n->has_correction = 0;
        } else if (n->correction_tick < nw.pending_from) {
            n->has_correction = 0;
        }
    }
}

// ---- state chunk ---------------------------------------------------------------------

bool character_state_valid(const World& w, const Character& c, const NetCharacter& n)
{
    const np::RemoteInput& r = n.remote;
    if (r.last_received < -1 || r.last_received > kMaxTick || r.last_consumed < -2 || r.last_consumed > kMaxTick
        || r.fault > 1 || r.fault_limit < 1 || r.fault_limit > int32_t(np::kInputCapacity))
        return false;
    if (n.has_remote > 1 || n.consumed_any > 1 || n.has_correction > 1 || n.diverged > 1 || n.report > 1
        || n.smoothing > 1 || n.fresh != 0)
        return false;
    if (!input_valid(n.last_input) || !sim::Vec3(n.error).is_finite() || !sim::Vec3(n.shown_before).is_finite())
        return false;
    for (uint32_t i = 0; i < np::kInputCapacity; ++i)
        if (n.ring_tick[i] < -1 || !input_valid(n.ring[i])) return false;
    if (n.last_state_tick < -1 || n.correction_tick < -1 || n.correction_tick > kMaxTick) return false;
    if (n.has_correction && !sim::validate_state(c.set->view, n.correction)) return false;
    const np::ProxyBuffer& p = n.proxy;
    if (p.count > np::kProxySamples || p.render < -1 || p.render > kMaxTick) return false;
    for (uint32_t i = 0; i < p.count; ++i) {
        const np::ProxySample& s = p.samples[i];
        if (s.tick < 0 || s.tick > kMaxTick || (i && p.samples[i - 1].tick >= s.tick)
            || !sim::Vec3(s.position).is_finite() || !sim::Vec3(s.velocity).is_finite()
            || !sim::Vec3(s.base_position).is_finite() || !sim::Quat(s.orientation).is_finite()
            || !sim::Quat(s.base_rotation).is_finite() || !sim::is_finite(s.half_height))
            return false;
    }
    for (uint32_t i = 0; i < w.desc.history_capacity; ++i)
        if (n.consumed[i].tick < -1 || n.consumed[i].input_tick < -1) return false;
    return true;
}

}  // namespace

// ---- lifetime ------------------------------------------------------------------------

ages_result world_created(ages_plugin_ctx* ctx, World& w)
{
    if (!(w.desc.flags & AGES_MOVE_WORLD_NETWORKED)) return AGES_OK;
    NetWorld* n = ctx->host.alloc<NetWorld>(1, AGES_MEM_STATE);
    if (!n) return AGES_ERR_OUT_OF_MEMORY;
    *n = NetWorld{AGES_MOVE_NO_TICK, 0, 0};
    w.net = n;
    return AGES_OK;
}

void world_destroyed(ages_plugin_ctx* ctx, World& w)
{
    ctx->host.free(w.net);
    w.net = nullptr;
}

ages_result character_created(ages_plugin_ctx* ctx, Character& c)
{
    if (!c.world->net) return AGES_OK;
    NetCharacter* n = ctx->host.alloc<NetCharacter>(1, AGES_MEM_STATE);
    if (!n) return AGES_ERR_OUT_OF_MEMORY;
    character_reset(*n);
    c.net = n;
    return AGES_OK;
}

void character_destroyed(ages_plugin_ctx* ctx, Character& c)
{
    ctx->host.free(c.net);
    c.net = nullptr;
}

// ---- tick hooks ------------------------------------------------------------------------

void tick_begin(ages_plugin_ctx* ctx, World& w)
{
    if (!w.net) return;
    for (uint32_t i = 0; i < w.characters.size(); ++i) {
        Character& c = *w.characters[i];
        NetCharacter* n = net_of(c);
        if (!n) continue;
        if (c.desc.role == AGES_MOVE_ROLE_AUTHORITY && n->has_remote && !w.resim) feed_remote(w, c, *n);
        if (w.resim && n->has_correction) inject(w, c, *n);
        if (c.desc.role == AGES_MOVE_ROLE_SIMULATED) hold_proxy(*ctx, w, c, *n);
    }
}

void tick_events(Character& c)
{
    NetCharacter* n = net_of(c);
    if (!n || !n->report) return;
    c.events.emit(AGES_MOVE_EVENT_CORRECTED, 0, 0, sim::Vec3(n->error));
    n->report = 0;
}

void tick_end(ages_plugin_ctx*, World& w)
{
    NetWorld* nw = net_of(w);
    if (!nw) return;
    if (nw->resimulating && w.resim_next == AGES_MOVE_NO_TICK) finish_resimulation(w);
    // A rollback the host never ran is dropped once history has left it behind.
    if (nw->pending_from != AGES_MOVE_NO_TICK && w.next_tick - nw->pending_from >= int64_t(w.desc.history_capacity))
        nw->pending_from = AGES_MOVE_NO_TICK;
}

// ---- table entries -----------------------------------------------------------------------

ages_result pack_inputs(ages_plugin_ctx* ctx, ages_move_character character, uint32_t count, const ages_view* out,
                        uint32_t* out_size)
{
    if (!ctx || !out_size) return AGES_ERR_INVALID_ARG;
    *out_size = 0;
    const Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (!count || count > AGES_MOVE_NET_MAX_INPUTS || !out || !out->data || out->stride != 1)
        return AGES_ERR_INVALID_ARG;
    const World& w = *c->world;
    if (w.last_tick == AGES_MOVE_NO_TICK) return AGES_ERR_NOT_FOUND;

    ages_move_input inputs[AGES_MOVE_NET_MAX_INPUTS];
    uint32_t have = 0;
    while (have < count && int64_t(have) <= w.last_tick && history_find(*c, w.last_tick - int64_t(have))) ++have;
    if (!have) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < have; ++i)
        inputs[i] = history_find(*c, w.last_tick - int64_t(have - 1 - i))->input;

    const uint32_t capacity = out->count < AGES_MOVE_NET_MAX_INPUT_BYTES ? uint32_t(out->count)
                                                                         : AGES_MOVE_NET_MAX_INPUT_BYTES;
    // Drop the oldest until the rest fit.
    for (uint32_t first = 0; first < have; ++first) {
        uint8_t bytes[AGES_MOVE_NET_MAX_INPUT_BYTES];
        Writer writer = {bytes, capacity, 0};
        begin_packet(writer, kKindInputs, uint16_t(have - first), w.last_tick);
        write_inputs(writer, inputs + first, have - first);
        end_packet(writer);
        if (!writer.fits()) {
            *out_size = writer.size;
            continue;
        }
        memcpy(out->data, bytes, writer.size);
        *out_size = writer.size;
        return AGES_OK;
    }
    return AGES_ERR_BUFFER_TOO_SMALL;
}

ages_result pack_state(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, int32_t audience,
                       const ages_view* out, uint32_t* out_size)
{
    if (!ctx || !out_size) return AGES_ERR_INVALID_ARG;
    *out_size = 0;
    const Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if ((audience != AGES_MOVE_NET_OWNER && audience != AGES_MOVE_NET_PROXY) || !out || !out->data
        || out->stride != 1)
        return AGES_ERR_INVALID_ARG;
    const World& w = *c->world;
    const NetCharacter* n = net_of(*c);
    if (!n || w.resim_next != AGES_MOVE_NO_TICK) return AGES_ERR_STATE;
    if (tick < 0) return AGES_ERR_NOT_FOUND;
    // The full state after `tick` is the next tick's start, or the current one.
    // The last tick needs no history: a teleport after it clears the ring.
    const sim::FullState* state = &c->state;
    if (tick != w.last_tick) {
        const HistorySlot* next = history_find(*c, tick + 1);
        if (!history_find(*c, tick) || !next) return AGES_ERR_NOT_FOUND;
        state = &next->start;
    }

    uint8_t bytes[kMaxPacketBytes];
    Writer writer = {bytes, sizeof(bytes), 0};
    if (audience == AGES_MOVE_NET_OWNER) {
        const Consumed& used = n->consumed[slot_of(w, tick)];
        begin_packet(writer, kKindOwner, 1, tick);
        write_owner(writer, used.tick == tick ? used.input_tick : -1, *state);
    } else {
        ages_move_sync_state sync;
        sync_of(*state, sync);
        np::ProxySample s;
        memset(&s, 0, sizeof(s));
        s.tick = tick;
        s.position = sync.position;
        s.velocity = sync.velocity;
        s.orientation = sync.orientation;
        s.mode = sync.mode;
        s.flags = sync.flags;
        s.half_height = sim::capsule(*state).half_height;
        s.base_body = sync.base_body;
        s.base_bone = sync.base_bone;
        s.base_position = sync.base_position;
        s.base_rotation = sync.base_rotation;
        begin_packet(writer, kKindProxy, 1, tick);
        write_proxy(writer, s, ctx->space.meters_per_unit);
    }
    end_packet(writer);
    *out_size = writer.size;
    if (!writer.fits() || writer.size > out->count) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(out->data, bytes, writer.size);
    return AGES_OK;
}

ages_result receive(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_net_packet* packets, uint32_t count,
                    int64_t* out_resim_from)
{
    if (out_resim_from) *out_resim_from = AGES_MOVE_NO_TICK;
    if (!ctx || !out_resim_from || (count && !packets)) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!w->net || w->in_tick) return AGES_ERR_STATE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = receive_one(ctx, *w, packets[i]);
        if (first == AGES_OK) first = r;
    }
    reconcile(*ctx, *w);
    *out_resim_from = net_of(*w)->pending_from;
    return first;
}

ages_result resim_begin(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    NetWorld* nw = net_of(*w);
    if (!nw) return rewind(ctx, *w, tick);
    if (w->in_tick || w->resim_next != AGES_MOVE_NO_TICK) return AGES_ERR_STATE;
    const ages_result r = rewind(ctx, *w, tick);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < w->characters.size(); ++i) {
        Character& c = *w->characters[i];
        if (NetCharacter* n = net_of(c)) {
            n->shown_before = sim::Vec3(c.last_position) + sim::Vec3(c.correction_offset);
            n->smoothing = 1;
        }
    }
    nw->resimulating = 1;
    nw->pending_from = AGES_MOVE_NO_TICK;
    return AGES_OK;
}

// ---- state chunk (MVNT) -------------------------------------------------------------------

bool save(ages_plugin_ctx* ctx, BlobWriter& b)
{
    uint32_t worlds = 0;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i)
        if (ctx->world(ctx->world_pool.id_at(i))->net) ++worlds;
    if (!worlds) return true;

    b.begin_chunk(kChunkNet, kChunkVersion, 0);
    b.put(worlds);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World& w = *ctx->world(ctx->world_pool.id_at(i));
        if (!w.net) continue;
        b.put(w.id);
        b.put(*net_of(w));
        const uint32_t n = w.characters.size();
        b.put(n);
        for (uint32_t k = 0; k < n; ++k) {
            const Character& c = *w.characters[k];
            b.put(c.id);
            b.write(net_of(c), offsetof(NetCharacter, consumed));
            b.write(net_of(c)->consumed, uint64_t(w.desc.history_capacity) * sizeof(Consumed));
        }
    }
    b.end_chunk();
    return b.ok();
}

ages_result load(ages_plugin_ctx* ctx, BlobReader& b, uint32_t chunk_version)
{
    if (chunk_version != kChunkVersion) return AGES_ERR_VERSION;
    uint32_t worlds = 0;
    ages_result r = b.get(&worlds);
    if (r != AGES_OK) return r;
    if (worlds > ctx->world_pool.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < worlds; ++i) {
        uint64_t id = 0;
        NetWorld saved;
        uint32_t n = 0;
        if ((r = b.get(&id)) != AGES_OK || (r = b.get(&saved)) != AGES_OK || (r = b.get(&n)) != AGES_OK) return r;
        World* w = ctx->world(id);
        if (!w || !w->net || n != w->characters.size() || saved.resimulating > 1 || saved._pad0
            || saved.pending_from < AGES_MOVE_NO_TICK || saved.pending_from > kMaxTick)
            return AGES_ERR_CORRUPT_DATA;
        *net_of(*w) = saved;
        for (uint32_t k = 0; k < n; ++k) {
            uint64_t character = 0;
            if ((r = b.get(&character)) != AGES_OK) return r;
            Character& c = *w->characters[k];
            if (character != c.id || !net_of(c)) return AGES_ERR_CORRUPT_DATA;
            NetCharacter& state = *net_of(c);
            if ((r = b.read(&state, offsetof(NetCharacter, consumed))) != AGES_OK) return r;
            if ((r = b.read(state.consumed, uint64_t(w->desc.history_capacity) * sizeof(Consumed))) != AGES_OK)
                return r;
            if (!character_state_valid(*w, c, state)) return AGES_ERR_CORRUPT_DATA;
        }
    }
    return b.remaining() < 8 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace net
}  // namespace move
}  // namespace ages
