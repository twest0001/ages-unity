// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_state_play.cpp - player hot-swap state: one RPLY chunk per player (DESIGN 10)
// (AGES own code, track R3). Decoded data is not saved: a loaded player re-reads it and
// rebuilds the state at its playhead without reporting anything ("silent seek").
#include "replay_player.hpp"

namespace ages {
namespace replay {

namespace {

constexpr uint32_t kTagRply = AGES_FOURCC('R', 'P', 'L', 'Y');
constexpr uint32_t kRplyVersion = 1;

constexpr uint32_t kHasSource = 1u, kLoaded = 2u, kEnded = 4u, kWaiting = 8u, kLooped = 16u, kFollowing = 32u,
                   kHasBytes = 64u, kResume = 128u;
constexpr uint32_t kSeekActive = 1u, kSeekToLive = 2u, kSeekThen = 4u, kSeekThenToLive = 8u, kSeekSilent = 16u;

struct Out {
    Buf b;
    bool ok = true;
    void bytes(const void* p, uint64_t n) { ok = ok && b.append(p, n); }
    void u8(uint8_t v) { bytes(&v, 1); }
    void u32(uint32_t v) { bytes(&v, 4); }
    void u64(uint64_t v) { bytes(&v, 8); }
    void f64(double v) { bytes(&v, 8); }
};

bool finite(double v) { return v - v == 0.0; }

ages_result save_one(const Player& p, uint64_t id, Out& o)
{
    const Playback& pb = p.pb;
    const bool copied = p.copy != nullptr;
    o.u64(id);
    o.bytes(&p.desc, sizeof(p.desc));
    // Bytes the host owns can't be saved: that player resumes at set_source_memory.
    const bool lost = p.desc.source == AGES_REPLAY_SOURCE_MEMORY && !copied && (pb.has_source || p.resume);
    uint32_t flags = (pb.has_source && !lost ? kHasSource : 0u) | (pb.loaded ? kLoaded : 0u) |
                     (pb.ended ? kEnded : 0u) | (pb.waiting ? kWaiting : 0u) | (pb.looped ? kLooped : 0u) |
                     (pb.following ? kFollowing : 0u) | (copied ? kHasBytes : 0u) | (lost ? kResume : 0u);
    o.u32(flags);
    o.u32((uint32_t)pb.failure);
    o.f64(pb.playhead_s);
    o.u64(pb.applied_us);
    const SeekTask& k = pb.seek;
    o.u32((k.active ? kSeekActive : 0u) | (k.to_live ? kSeekToLive : 0u) | (k.then_active ? kSeekThen : 0u) |
          (k.then_to_live ? kSeekThenToLive : 0u) | (k.silent ? kSeekSilent : 0u));
    o.f64(k.target_s);
    o.f64(k.then_target_s);
    o.u32(p.req.next_id);
    o.u32(p.tick[0]);
    o.u32(p.segment[0]);
    if (copied) {
        o.u64(p.mem.size);
        o.bytes(p.copy, p.mem.size);
    }
    // Slots, with those despawned in the last call counted as free already.
    o.u32(p.pslots.count());
    for (uint32_t i = 0; i < p.pslots.count(); ++i) {
        const PSlot& s = p.pslots[i];
        const bool live = (s.flags & kPsLive) != 0;
        o.u8(live ? 1 : 0);
        if (!live) continue;
        o.u64(s.key);
        o.u64(s.parent_key);
        o.u64(s.class_key);
        o.u32(s.class_index);
        o.u32(s.owner);
    }
    uint32_t dying = 0;
    for (uint32_t i = 0; i < p.touched.count(); ++i) dying += (p.pslots[p.touched[i]].flags & kPsLive) ? 0u : 1u;
    o.u32(p.free_pslots.count() + dying);
    for (uint32_t i = 0; i < p.free_pslots.count(); ++i) o.u32(p.free_pslots[i]);
    for (uint32_t i = 0; i < p.touched.count(); ++i)
        if (!(p.pslots[p.touched[i]].flags & kPsLive)) o.u32(p.touched[i]);
    return o.ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

bool read_slots(Player& p, Reader& r)
{
    const uint32_t count = r.u32();
    // Every slot takes at least its flag byte, so this bounds the allocation.
    if (!r.ok || count > r.remaining() || count / 2 > p.desc.max_objects) return false;
    if (count != 0 && !p.pslots.resize(count)) return false;
    uint32_t live = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t is_live = r.u8();
        if (!r.ok || is_live > 1) return false;
        if (!is_live) continue;
        PSlot s{};
        s.key = r.u64();
        s.parent_key = r.u64();
        s.class_key = r.u64();
        s.class_index = r.u32();
        s.owner = r.u32();
        s.flags = kPsUsed | kPsLive;
        if (!r.ok || s.key == 0 || s.class_index >= AGES_REPLAY_MAX_CLASSES || p.keys.find(s.key, nullptr))
            return false;
        p.pslots[i] = s;
        if (!p.keys.reserve(p.keys.used + 1) || !p.keys.insert(s.key, i)) return false;
        ++live;
    }
    if (live > p.desc.max_objects) return false;
    p.live_count = live;
    const uint32_t free_count = r.u32();
    if (!r.ok || free_count != count - live) return false;
    for (uint32_t i = 0; i < free_count; ++i) {
        const uint32_t slot = r.u32();
        // Marked used while checking, so a slot can't be listed twice.
        if (!r.ok || slot >= count || p.pslots[slot].flags != 0) return false;
        p.pslots[slot].flags = kPsUsed;
        if (!p.free_pslots.push(slot)) return false;
    }
    for (uint32_t i = 0; i < free_count; ++i) p.pslots[p.free_pslots[i]].flags = 0;
    return true;
}

ages_result load_into(Player& p, Reader& r)
{
    const uint32_t flags = r.u32();
    const int32_t failure = (int32_t)r.u32();
    Playback& pb = p.pb;
    pb.playhead_s = r.f64();
    pb.applied_us = r.u64();
    const uint32_t seek = r.u32();
    const double target = r.f64();
    const double then_target = r.f64();
    const uint32_t next_id = r.u32();
    p.tick[0] = r.u32();
    p.segment[0] = r.u32();
    if (!r.ok || failure > 0 || !finite(pb.playhead_s) || !finite(target) || !finite(then_target) ||
        p.segment[0] > AGES_REPLAY_MAX_SEGMENTS)
        return AGES_ERR_CORRUPT_DATA;
    if (flags & kHasBytes) {
        const uint64_t size = r.u64();
        const uint8_t* bytes = r.bytes(size);
        if (!r.ok || size == 0 || p.desc.source != AGES_REPLAY_SOURCE_MEMORY) return AGES_ERR_CORRUPT_DATA;
        p.copy = (uint8_t*)mem_alloc(p.budget.real, size, AGES_MEM_FILE);
        if (!p.copy) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(p.copy, bytes, size);
        p.mem.data = p.copy;
        p.mem.size = size;
    }
    if (!read_slots(p, r) || r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;

    pb.loaded = (flags & kLoaded) != 0;
    pb.ended = (flags & kEnded) != 0;
    pb.waiting = (flags & kWaiting) != 0;
    pb.looped = (flags & kLooped) != 0;
    pb.following = (flags & kFollowing) != 0;
    // A rebuild that was itself unfinished carries the caller's seek in then_*.
    const bool silent = (seek & kSeekSilent) != 0;
    pb.seek.active = (seek & (silent ? kSeekThen : kSeekActive)) != 0;
    pb.seek.to_live = (seek & (silent ? kSeekThenToLive : kSeekToLive)) != 0;
    pb.seek.target_s = silent ? then_target : target;
    p.resume = (flags & kResume) != 0;
    p.req.next_id = next_id ? next_id : 1; // reissued requests get ids the host has not seen

    if (failure != 0) {
        pb.has_source = (flags & kHasSource) != 0;
        pb.failure = failure;
        pb.seek = SeekTask();
        return AGES_OK;
    }
    if (!(flags & kHasSource)) return AGES_OK; // waits for set_source_memory
    switch (p.desc.source) {
    case AGES_REPLAY_SOURCE_MEMORY:
        if (!p.copy) return AGES_ERR_CORRUPT_DATA;
        p.src = &p.mem;
        break;
    case AGES_REPLAY_SOURCE_REQUESTS:
        p.src = &p.req;
        break;
    default: // the recorder is found again by its handle at the next call
        break;
    }
    playback_restore(pb);
    return AGES_OK;
}

} // namespace

ages_result save_players(Ctx* ctx, const ages_writer* out, uint32_t* io_chunk_count)
{
    if (!ctx || !out || !out->write || !io_chunk_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->players.items.count(); ++i) {
        const Player* p = static_cast<const Player*>(ctx->players.items[i]);
        if (!p) continue;
        Out o;
        o.b.host = ctx->host;
        o.b.tag = AGES_MEM_STATE;
        ages_result r = save_one(*p, ((uint64_t)ctx->players.generation[i] << 32) | (i + 1u), o);
        if (r == AGES_OK) {
            ages_state_chunk c{};
            c.tag = kTagRply;
            c.version = kRplyVersion;
            c.flags = AGES_CHUNK_REQUIRED;
            c.size = o.b.size;
            const uint8_t zero[8] = {};
            r = out->write(out->user, &c, sizeof(c));
            if (r == AGES_OK) r = out->write(out->user, o.b.data, o.b.size);
            if (r == AGES_OK && (o.b.size & 7u)) r = out->write(out->user, zero, 8 - (o.b.size & 7u));
        }
        o.b.release();
        if (r != AGES_OK) return r;
        ++*io_chunk_count;
    }
    return AGES_OK;
}

ages_result load_player_chunk(Ctx* ctx, uint32_t version, const void* payload, uint64_t size)
{
    if (!ctx || !payload) return AGES_ERR_INVALID_ARG;
    if (version != kRplyVersion) return AGES_ERR_VERSION;
    Reader r(payload, size);
    const uint64_t id = r.u64();
    const uint8_t* raw = r.bytes(sizeof(ages_replay_player_desc));
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    ages_replay_player_desc desc;
    memcpy(&desc, raw, sizeof(desc));
    if (!player_desc_ok(desc)) return AGES_ERR_CORRUPT_DATA;
    // The handle pool (RCTX) has been restored; this player's slot must be waiting for it.
    const uint32_t low = (uint32_t)id;
    if (low == 0 || low > ctx->players.generation.count() || low > ctx->players.items.count() ||
        ctx->players.generation[low - 1] != (uint32_t)(id >> 32) || ctx->players.items[low - 1] != nullptr)
        return AGES_ERR_CORRUPT_DATA;
    Player* p = player_new(ctx, desc);
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result res = load_into(*p, r);
    if (res != AGES_OK) {
        player_delete(p);
        return res;
    }
    ctx->players.items[low - 1] = p;
    player_finish_restore(*p);
    return AGES_OK;
}

} // namespace replay
} // namespace ages
