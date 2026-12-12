// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_player.cpp - sources, the frame and keyframe feed of the playback state machine,
// player slots, change and event lists, and the player half of the API table
// (AGES own code, track R3). Spec: docs/systems/replay/DESIGN.md §7, §11.
#include "replay_interp.hpp"
#include "replay_player.hpp"

#include <new>

namespace ages {
namespace replay {

namespace {

constexpr uint64_t kDefaultBudget = 128ull << 20;
constexpr uint32_t kDefaultObjects = 65536;
constexpr double kDefaultBufferAhead = 5.0;
constexpr uint32_t kBlocked = 0xFFFFFFFFu;
constexpr uint32_t kMaxPendingReadAhead = 256;

double seconds_of(uint64_t us) { return (double)us / 1e6; }

// ---------------------------------------------------------------------------
// The budget host
// ---------------------------------------------------------------------------

struct AllocHeader { uint64_t total, pad; };

void* AGES_CALL budget_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    Budget* b = (Budget*)user;
    const uint64_t pad = align > sizeof(AllocHeader) ? align : sizeof(AllocHeader);
    if (size > b->cap || pad > 4096) return nullptr;
    const uint64_t total = size + pad;
    if (total > b->cap - b->used) return nullptr;
    uint8_t* base = (uint8_t*)b->real->mem_alloc(b->real->user, total, pad, tag);
    if (!base) return nullptr;
    b->used += total;
    const AllocHeader h = {total, pad};
    memcpy(base + pad - sizeof(h), &h, sizeof(h));
    return base + pad;
}

void AGES_CALL budget_free(void* user, void* ptr)
{
    if (!ptr) return;
    Budget* b = (Budget*)user;
    AllocHeader h;
    memcpy(&h, (uint8_t*)ptr - sizeof(h), sizeof(h));
    b->used -= h.total;
    b->real->mem_free(b->real->user, (uint8_t*)ptr - h.pad);
}

void AGES_CALL budget_log(void* user, int32_t level, const char* system, const char* message)
{
    const ages_host_api* h = ((Budget*)user)->real;
    h->log(h->user, level, system, message);
}
ages_result AGES_CALL budget_read_file(void* user, const char*, ages_buffer*) { (void)user; return AGES_ERR_UNSUPPORTED; }
ages_result AGES_CALL budget_write_file(void* user, const char*, const void*, uint64_t) { (void)user; return AGES_ERR_UNSUPPORTED; }
void AGES_CALL budget_parallel_for(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    const ages_host_api* h = ((Budget*)user)->real;
    h->parallel_for(h->user, count, grain, fn, fn_user);
}
uint32_t AGES_CALL budget_worker_count(void* user)
{
    const ages_host_api* h = ((Budget*)user)->real;
    return h->worker_count(h->user);
}
uint64_t AGES_CALL budget_time_ns(void* user)
{
    const ages_host_api* h = ((Budget*)user)->real;
    return h->time_ns(h->user);
}

void budget_init(Budget& b, const ages_host_api* real, uint64_t cap)
{
    memset(&b, 0, sizeof(b));
    b.real = real;
    b.cap = cap;
    b.api.size = sizeof(b.api);
    b.api.version = AGES_HOST_API_VERSION;
    b.api.user = &b;
    b.api.space = real->space;
    b.api.mem_alloc = budget_alloc;
    b.api.mem_free = budget_free;
    b.api.log = budget_log;
    b.api.read_file = budget_read_file;
    b.api.write_file = budget_write_file;
    b.api.parallel_for = budget_parallel_for;
    b.api.worker_count = budget_worker_count;
    b.api.time_ns = budget_time_ns;
}

} // namespace

// ---------------------------------------------------------------------------
// Sources
// ---------------------------------------------------------------------------

ages_result MemorySource::get(uint64_t offset, uint64_t n, uint32_t, const uint8_t** out)
{
    if (!data || offset > size || n > size - offset) return kPastEnd;
    *out = data + offset;
    return AGES_OK;
}

ages_result RequestSource::get(uint64_t offset, uint64_t n, uint32_t priority, const uint8_t** out)
{
    if (n > (uint64_t)AGES_REPLAY_MAX_CHUNK_BYTES + sizeof(ages_replay_chunk_header) || offset > (1ull << 62))
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < ranges.count(); ++i) {
        Range& r = ranges[i];
        if (offset < r.offset || offset + n > r.offset + (r.ready ? r.got : r.want)) continue;
        if (r.ready) {
            *out = r.data.data + (offset - r.offset);
            r.used = 1;
            return AGES_OK;
        }
        if (priority < r.priority) r.priority = priority;
        return AGES_REPLAY_PENDING;
    }
    if (offset + n > eof_at) return kPastEnd;
    if (priority != 0 && pending() >= kMaxPendingReadAhead) return AGES_REPLAY_PENDING;
    Range r{};
    r.offset = offset;
    r.want = n;
    r.id = next_id;
    r.priority = priority;
    r.data.host = host;
    if (!ranges.push(r)) return AGES_ERR_OUT_OF_MEMORY;
    if (++next_id == 0) next_id = 1;
    return AGES_REPLAY_PENDING;
}

ages_result RequestSource::provide(uint32_t id, const void* bytes, uint64_t n)
{
    for (uint32_t i = 0; i < ranges.count(); ++i) {
        Range& r = ranges[i];
        if (r.id != id || r.ready) continue;
        if (n > r.want || (n != 0 && !bytes)) return AGES_ERR_INVALID_ARG;
        r.data.clear();
        if (!r.data.append(bytes, n)) return AGES_ERR_OUT_OF_MEMORY;
        r.got = n;
        r.ready = 1;
        if (n < r.want && r.offset + n < eof_at) eof_at = r.offset + n;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

uint32_t RequestSource::pending() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < ranges.count(); ++i) n += ranges[i].ready ? 0u : 1u;
    return n;
}

void RequestSource::remove(uint32_t i)
{
    ranges[i].data.release();
    ranges[i] = ranges[ranges.count() - 1];
    ranges.b.size -= sizeof(Range);
}

void RequestSource::drop_used(uint64_t from, uint64_t to)
{
    for (uint32_t i = ranges.count(); i-- > 0;) {
        const Range& r = ranges[i];
        if (r.ready && r.used && r.offset >= from && r.offset + r.got <= to) remove(i);
    }
}

void RequestSource::forget_end()
{
    for (uint32_t i = ranges.count(); i-- > 0;) {
        const Range& r = ranges[i];
        if (r.ready && r.got < r.want) remove(i);
    }
    eof_at = ~0ull;
    size_hint = 0;
}

void RequestSource::release()
{
    for (uint32_t i = 0; i < ranges.count(); ++i) ranges[i].data.release();
    ranges.release();
    eof_at = ~0ull;
}

// ---------------------------------------------------------------------------
// Chunks
// ---------------------------------------------------------------------------

int32_t Player::cached(uint32_t seq) const
{
    for (uint32_t i = 0; i < cache.count(); ++i)
        if (cache[i].seq == seq) return (int32_t)i;
    return -1;
}

void Player::drop_cache()
{
    for (uint32_t i = 0; i < cache.count(); ++i) cache[i].data.release();
    cache.b.clear();
    cache_bytes = 0;
}

uint64_t Player::chunk_cost(uint32_t i) const
{
    const ChunkInfo& c = reader.chunks[i];
    if (c.mem_size) return c.mem_size;
    // Listed by the index only: guess from the space it takes in the file.
    const uint64_t end = i + 1 < reader.chunks.count() ? reader.chunks[i + 1].offset : c.offset;
    return end > c.offset ? (end - c.offset) * 4 : 0;
}

// A chunk, decompressed, through an LRU cache of at most half the budget. The pointer is
// valid until the next call.
ages_result Player::chunk(uint32_t i, uint32_t priority, const uint8_t** data, uint64_t* size)
{
    const uint32_t seq = reader.chunks[i].seq;
    int32_t at = cached(seq);
    if (at < 0) {
        const uint64_t cap = budget.cap / 2;
        while (cache.count() != 0 && cache_bytes + chunk_cost(i) > cap) {
            uint32_t lru = 0;
            for (uint32_t j = 1; j < cache.count(); ++j)
                if (cache[j].used_at < cache[lru].used_at) lru = j;
            cache_bytes -= cache[lru].data.size;
            cache[lru].data.release();
            cache[lru] = cache[cache.count() - 1];
            cache.b.size -= sizeof(CacheEntry);
        }
        CacheEntry e{};
        e.seq = seq;
        e.data.host = &budget.api;
        reader.priority = priority;
        ages_result r = reader.load_chunk(i, e.data);
        if (r == AGES_ERR_OUT_OF_MEMORY && cache.count() != 0) {
            e.data.release();
            drop_cache();
            r = reader.load_chunk(i, e.data);
        }
        if (r != AGES_OK || !cache.push(e)) {
            e.data.release();
            return r != AGES_OK ? r : AGES_ERR_OUT_OF_MEMORY;
        }
        cache_bytes += e.data.size;
        at = (int32_t)cache.count() - 1;
        if (src == &req) {
            const ChunkInfo& info = reader.chunks[i];
            req.drop_used(info.offset, info.offset + sizeof(ages_replay_chunk_header) + info.disk_size + 8);
        }
    }
    cache[(uint32_t)at].used_at = ++cache_clock;
    *data = cache[(uint32_t)at].data.data;
    *size = cache[(uint32_t)at].data.size;
    return AGES_OK;
}

// Index into reader.data_chunks of the first chunk with seq >= `seq` (or the count).
uint32_t Player::data_ordinal(uint32_t seq) const
{
    uint32_t lo = 0, hi = reader.data_chunks.count();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (reader.chunks[reader.data_chunks[mid]].seq < seq) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

// The frames the attached recorder has committed but not yet closed into a chunk.
bool Player::open_chunk(const uint8_t** data, uint64_t* size, uint64_t* t0, uint64_t* t1) const
{
    if (desc.source != AGES_REPLAY_SOURCE_RECORDER) return false;
    const Recorder* rec = find_recorder(ctx, desc.recorder);
    if (!rec) return false;
    *size = 0;
    recorder_open_chunk(rec, data, size, t0, t1);
    return *size != 0;
}

// The next unapplied frame of a lane. *consumed is how far the cursor moves past it.
ages_result Player::peek(int lane, FrameHeaderView* out, uint64_t* consumed, uint64_t* t_lower)
{
    Cursor& c = cursor[lane];
    for (;;) {
        const uint32_t ord = data_ordinal(c.seq);
        const bool closed = ord < reader.data_chunks.count();
        const uint8_t* data = nullptr;
        uint64_t size = 0, t0 = 0, t1 = 0;
        if (closed) {
            const uint32_t ci = reader.data_chunks[ord];
            const ChunkInfo info = reader.chunks[ci];
            if (c.in_open && info.time_start_us == c.open_t0) c.seq = info.seq; // it closed: same bytes
            if (info.seq != c.seq) {
                c.seq = info.seq;
                c.off = 0;
            }
            c.in_open = false;
            t0 = info.time_start_us;
            t1 = info.time_end_us;
            const ages_result r = chunk(ci, 0, &data, &size);
            if (r != AGES_OK) {
                if (r == AGES_REPLAY_PENDING && t_lower) *t_lower = t0 > c.last_time ? t0 : c.last_time;
                // The reader listed this chunk, so running out of bytes means it is broken.
                return r == kPastEnd ? AGES_ERR_CORRUPT_DATA : r;
            }
        } else {
            if (!open_chunk(&data, &size, &t0, &t1)) return AGES_ERR_NOT_FOUND;
            if (!c.in_open || c.open_t0 != t0) {
                c.in_open = true;
                c.open_t0 = t0;
                c.off = 0;
            }
        }
        if (c.off < size) {
            FrameIterator it(data + c.off, size - c.off, t0, t1);
            if (c.last_time > it.last_time) it.last_time = c.last_time;
            it.last_segment = segment[lane];
            const ages_result r = it.next(out);
            if (r == AGES_OK) {
                if (out->h.time_us < c.last_time) return AGES_ERR_CORRUPT_DATA;
                *consumed = (uint64_t)(it.r.p - (data + c.off));
                return AGES_OK;
            }
            if (r != AGES_ERR_NOT_FOUND) return r;
        }
        if (!closed) return AGES_ERR_NOT_FOUND;
        c.seq += 1;
        c.off = 0;
    }
}

ages_result Player::next_frame_time(int lane, uint64_t* t_us)
{
    FrameHeaderView f;
    uint64_t consumed = 0;
    const ages_result r = peek(lane, &f, &consumed, t_us);
    if (r == AGES_OK) *t_us = f.h.time_us;
    return r;
}

ages_result Player::apply_frame(int lane, int events_mode)
{
    FrameHeaderView f;
    uint64_t consumed = 0;
    ages_result r = peek(lane, &f, &consumed, nullptr);
    if (r != AGES_OK) return r < 0 ? r : AGES_ERR_INTERNAL;
    Image& image = img[lane == AGES_REPLAY_LANE_PLAY ? cur : 1 - cur];
    apply_lane = lane;
    apply_events = events_mode;
    apply_time = f.h.time_us;
    apply_failed = false;
    RecordIterator records(f);
    RecordView rec;
    while ((r = records.next(&rec)) == AGES_OK) {
        r = apply_record(image, rec, this);
        if (r != AGES_OK) return r;
        if (apply_failed) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_ERR_NOT_FOUND) return r;
    cursor[lane].off += consumed;
    cursor[lane].last_time = f.h.time_us;
    tick[lane] = f.h.tick;
    segment[lane] = f.h.segment_index;
    note_classes(image);
    return AGES_OK;
}

ages_result Player::frames_ready(uint64_t t_us)
{
    if (src != &req) return AGES_OK;
    for (uint32_t ord = data_ordinal(cursor[0].seq); ord < reader.data_chunks.count(); ++ord) {
        const ChunkInfo& info = reader.chunks[reader.data_chunks[ord]];
        if (info.time_start_us > t_us) break;
        if (cached(info.seq) < 0) return AGES_REPLAY_PENDING;
    }
    return AGES_OK;
}

void Player::note_classes(const Image& image)
{
    for (uint32_t i = seen.count(); i < image.classes.count(); ++i)
        if (!seen.push(image.classes[i])) {
            apply_failed = true;
            return;
        }
}

// ---------------------------------------------------------------------------
// Slots and outputs
// ---------------------------------------------------------------------------

void Player::touch(uint32_t slot)
{
    PSlot& s = pslots[slot];
    if (s.flags & kPsTouched) return;
    s.flags &= ~(kPsWasLive | kPsRevived | kPsSeeked);
    s.flags |= kPsTouched | ((s.flags & kPsLive) ? kPsWasLive : 0u);
    s.mask = 0;
    if (!touched.push(slot)) apply_failed = true;
}

// A key appeared: take back its slot if it left during this call with the same class,
// otherwise give it a new one. Returns kNoSlot when out of memory.
uint32_t Player::spawn_slot(const Slot& s, uint64_t class_key, uint32_t oid)
{
    uint32_t i = 0;
    if (keys.find(s.key, &i)) {
        PSlot& old = pslots[i];
        if (!(old.flags & kPsLive) && old.class_key == class_key && old.class_index == s.class_index) {
            touch(i);
            old.flags |= kPsLive | kPsRevived;
            old.oid = oid;
            old.owner = s.owner;
            old.parent_key = s.parent_key;
            ++live_count;
            return i;
        }
        keys.erase(s.key);
    }
    if (free_pslots.count() != 0) {
        i = free_pslots[free_pslots.count() - 1];
        free_pslots.b.size -= sizeof(uint32_t);
    } else {
        i = pslots.count();
        if (!pslots.push(PSlot{})) return kNoSlot;
    }
    pslots[i] = PSlot{};
    pslots[i].key = s.key;
    pslots[i].parent_key = s.parent_key;
    pslots[i].class_key = class_key;
    pslots[i].class_index = s.class_index;
    pslots[i].owner = s.owner;
    pslots[i].oid = oid;
    pslots[i].flags = kPsUsed;
    touch(i);
    pslots[i].flags |= kPsLive;
    if (!keys.reserve(keys.used + 1) || !keys.insert(s.key, i)) return kNoSlot;
    ++live_count;
    return i;
}

bool Player::map_oid(uint32_t oid, uint32_t slot)
{
    if (oid >= oid_slot.count() && !oid_slot.resize(oid + 1)) return false;
    oid_slot[oid] = slot + 1;
    return true;
}

void Player::on_spawn(uint32_t oid, const ages_replay_spawn& s)
{
    if (apply_lane != AGES_REPLAY_LANE_PLAY) return; // a seek diffs the object sets when done
    const Image& image = img[cur];
    if (s.class_index >= image.classes.count()) return;
    Slot meta{};
    meta.key = s.key;
    meta.parent_key = s.parent_key;
    meta.class_index = s.class_index;
    meta.owner = s.owner;
    const uint32_t i = spawn_slot(meta, image.classes[s.class_index].class_key, oid);
    if (i == kNoSlot || !map_oid(oid, i)) apply_failed = true;
}

void Player::on_despawn(uint32_t oid, uint64_t)
{
    if (apply_lane != AGES_REPLAY_LANE_PLAY || oid >= oid_slot.count() || oid_slot[oid] == 0) return;
    const uint32_t i = oid_slot[oid] - 1;
    touch(i);
    pslots[i].flags &= ~kPsLive;
    oid_slot[oid] = 0;
    --live_count;
}

void Player::on_state(uint32_t oid, uint32_t mask, bool)
{
    if (apply_lane != AGES_REPLAY_LANE_PLAY || oid >= oid_slot.count() || oid_slot[oid] == 0) return;
    const uint32_t i = oid_slot[oid] - 1;
    touch(i);
    pslots[i].mask |= mask;
}

void Player::on_event(uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const uint8_t* data, uint32_t size)
{
    if (apply_events == AGES_REPLAY_APPLY_NO_EVENTS) return;
    const bool kept_only = apply_events == AGES_REPLAY_APPLY_KEPT_EVENTS;
    if (kept_only && !(flags & AGES_REPLAY_EVENTF_KEEP_ON_SEEK)) return;
    const bool play = apply_lane == AGES_REPLAY_LANE_PLAY;
    const Image& image = img[play ? cur : 1 - cur];
    EventRec e{};
    e.time_us = apply_time;
    e.name_id = name_id;
    e.size = size;
    e.flags = kept_only ? AGES_REPLAY_EVOUTF_FAST_FORWARD : 0u;
    e.slot = kNoSlot;
    if (oid_plus1 != 0 && image.is_live(oid_plus1 - 1)) {
        e.key = image.slots[oid_plus1 - 1].key;
        const uint32_t oid = oid_plus1 - 1;
        if (play && oid < oid_slot.count() && oid_slot[oid] != 0) e.slot = oid_slot[oid] - 1;
    }
    Buf& bytes = play ? event_data : seek_event_data;
    Array<EventRec>& list = play ? events : seek_events;
    e.off = bytes.size;
    if (!bytes.append(data, size) || !list.push(e)) apply_failed = true;
}

void Player::on_segment(uint32_t index, const char* name, uint32_t len)
{
    segment[apply_lane] = index;
    if (index >= AGES_REPLAY_MAX_SEGMENTS) return;
    if (index >= segments.count() && !segments.resize(index + 1)) {
        apply_failed = true;
        return;
    }
    SegmentName& s = segments[index];
    s.len = len > AGES_REPLAY_MAX_STRING_BYTES ? AGES_REPLAY_MAX_STRING_BYTES : len;
    if (s.len != 0) memcpy(s.text, name, s.len);
    s.text[s.len] = 0;
}

// Forgets the previous call's outputs; slots despawned then become free now.
void Player::begin_call()
{
    for (uint32_t i = 0; i < touched.count(); ++i) {
        PSlot& s = pslots[touched[i]];
        s.flags &= ~(kPsTouched | kPsWasLive | kPsRevived | kPsSeeked);
        s.mask = 0;
        if (!(s.flags & kPsLive)) {
            uint32_t mapped = 0;
            if (keys.find(s.key, &mapped) && mapped == touched[i]) keys.erase(s.key);
            s.flags = 0;
            free_pslots.push(touched[i]);
        }
    }
    touched.b.clear();
    changes.b.clear();
    events.b.clear();
    event_data.clear();
}

// Coalesces what happened into one change per object: DESPAWN, then SPAWN, then STATE.
void Player::end_call()
{
    const Image& image = img[cur];
    static const uint32_t kOrder[] = {AGES_REPLAY_CHANGE_DESPAWN, AGES_REPLAY_CHANGE_SPAWN, AGES_REPLAY_CHANGE_STATE};
    for (const uint32_t kind : kOrder) {
        for (uint32_t i = 0; i < touched.count(); ++i) {
            const PSlot& s = pslots[touched[i]];
            const bool was = (s.flags & kPsWasLive) != 0, is = (s.flags & kPsLive) != 0;
            ages_replay_change c{};
            c.key = s.key;
            c.parent_key = s.parent_key;
            c.slot = touched[i];
            c.class_index = s.class_index;
            c.owner = s.owner;
            c.kind = kind;
            if (kind == AGES_REPLAY_CHANGE_DESPAWN) {
                if (!was || is) continue;
            } else {
                if (!is || was != (kind == AGES_REPLAY_CHANGE_STATE)) continue;
                const uint32_t written = image.is_live(s.oid) ? image.slots[s.oid].written_mask : 0u;
                if (kind == AGES_REPLAY_CHANGE_SPAWN) {
                    c.channel_mask = written;
                } else {
                    const bool all = (s.flags & (kPsRevived | kPsSeeked)) != 0;
                    c.channel_mask = all ? (written | s.mask) : s.mask;
                    if (c.channel_mask == 0 && !all) continue;
                }
            }
            if (!changes.push(c)) apply_failed = true;
        }
    }
}

// ---------------------------------------------------------------------------
// Seek
// ---------------------------------------------------------------------------

ages_result Player::seek_begin(int32_t keyframe)
{
    if (keyframe < 0 || (uint32_t)keyframe >= reader.keyframes.count()) return AGES_ERR_CORRUPT_DATA;
    const ages_replay_keyframe_prefix target = reader.keyframes[(uint32_t)keyframe].prefix;
    // The chain: the FULL keyframe this one builds on, then every DELTA up to it.
    uint32_t base = (uint32_t)keyframe;
    while (reader.keyframes[base].prefix.keyframe_index != target.base_full_index) {
        if (base == 0 || (uint32_t)keyframe - base + 1 >= kMaxChain) return AGES_ERR_CORRUPT_DATA;
        --base;
    }
    for (uint32_t k = base; k <= (uint32_t)keyframe; ++k) {
        const ages_replay_keyframe_prefix& p = reader.keyframes[k].prefix;
        const uint32_t want = k == base ? AGES_REPLAY_KEYF_FULL : AGES_REPLAY_KEYF_DELTA;
        if (p.kind != want || p.base_full_index != target.base_full_index) return AGES_ERR_CORRUPT_DATA;
    }
    Image& staging = img[1 - cur];
    staging.release();
    staging = Image();
    const ages_result r = staging.init(&budget.api, desc.max_objects, budget.cap);
    if (r != AGES_OK) return r;
    chain_next = base;
    chain_end = (uint32_t)keyframe + 1;
    cursor[AGES_REPLAY_LANE_SEEK] = Cursor();
    cursor[AGES_REPLAY_LANE_SEEK].seq = target.data_chunk_seq;
    cursor[AGES_REPLAY_LANE_SEEK].last_time = target.time_us;
    // The recording's keyframe 0 is the state after its first frame. While that frame is
    // still held, rebuild from it instead, so that its events are not lost.
    if (target.keyframe_index == 0 && reader.data_chunks.count() != 0) {
        const ChunkInfo& first = reader.chunks[reader.data_chunks[0]];
        if (first.seq < target.data_chunk_seq && first.time_start_us == target.time_us) {
            chain_next = chain_end;
            cursor[AGES_REPLAY_LANE_SEEK].seq = first.seq;
        }
    }
    tick[AGES_REPLAY_LANE_SEEK] = 0xFFFFFFFFu;
    segment[AGES_REPLAY_LANE_SEEK] = 0;
    seek_events.b.clear();
    seek_event_data.clear();
    return AGES_OK;
}

ages_result Player::seek_load_step()
{
    if (chain_next == chain_end) return AGES_OK; // rebuilding from the first frame
    if (chain_next > chain_end || chain_end > reader.keyframes.count()) return AGES_ERR_INTERNAL;
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    ages_result r = chunk(reader.keyframes[chain_next].chunk, 0, &data, &size);
    if (r != AGES_OK) return r == kPastEnd ? AGES_ERR_CORRUPT_DATA : r;
    apply_lane = AGES_REPLAY_LANE_SEEK;
    apply_events = AGES_REPLAY_APPLY_NO_EVENTS;
    apply_failed = false;
    ages_replay_keyframe_prefix prefix;
    r = apply_keyframe(img[1 - cur], data, size, &prefix, this);
    if (r != AGES_OK) return r;
    note_classes(img[1 - cur]);
    if (apply_failed) return AGES_ERR_OUT_OF_MEMORY;
    return ++chain_next < chain_end ? AGES_REPLAY_STEP_MORE : AGES_OK;
}

// The new state replaces the old one: report the difference between the two object sets,
// keeping the player slot of every object that is in both.
ages_result Player::seek_commit(bool silent)
{
    const Image& next = img[1 - cur];
    apply_failed = false;
    const uint32_t before = pslots.count();
    for (uint32_t i = 0; i < before; ++i) {
        if (!(pslots[i].flags & kPsLive)) continue;
        uint32_t oid = 0;
        const bool survives = next.find_key(pslots[i].key, &oid) &&
                              next.slots[oid].class_index == pslots[i].class_index &&
                              next.classes[next.slots[oid].class_index].class_key == pslots[i].class_key;
        if (survives) {
            if (!silent) {
                touch(i);
                pslots[i].flags |= kPsSeeked;
            }
            pslots[i].oid = oid;
            pslots[i].owner = next.slots[oid].owner;
            pslots[i].parent_key = next.slots[oid].parent_key;
        } else {
            touch(i);
            pslots[i].flags &= ~kPsLive;
            --live_count;
        }
    }
    if (oid_slot.count() != 0) memset(oid_slot.data(), 0, oid_slot.b.size);
    for (uint32_t i = 0; i < pslots.count(); ++i)
        if ((pslots[i].flags & kPsLive) && !map_oid(pslots[i].oid, i)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t oid = 0; oid < next.slots.count(); ++oid) {
        if (!next.is_live(oid) || (oid < oid_slot.count() && oid_slot[oid] != 0)) continue;
        const Slot& s = next.slots[oid];
        const uint32_t i = spawn_slot(s, next.classes[s.class_index].class_key, oid);
        if (i == kNoSlot || !map_oid(oid, i)) return AGES_ERR_OUT_OF_MEMORY;
    }

    cur = 1 - cur;
    img[1 - cur].release();
    img[1 - cur] = Image();
    cursor[AGES_REPLAY_LANE_PLAY] = cursor[AGES_REPLAY_LANE_SEEK];
    if (!silent || tick[1] != 0xFFFFFFFFu) { // a rebuild at a keyframe has no tick of its own
        tick[0] = tick[1];
        segment[0] = segment[1];
    }

    for (uint32_t i = 0; i < seek_events.count(); ++i) {
        EventRec e = seek_events[i];
        uint32_t slot = 0;
        if (e.key != 0 && keys.find(e.key, &slot) && (pslots[slot].flags & kPsLive)) e.slot = slot;
        const uint64_t from = e.off;
        e.off = event_data.size;
        if (!event_data.append(seek_event_data.data + from, e.size) || !events.push(e))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    seek_events.b.clear();
    seek_event_data.clear();
    return apply_failed ? AGES_ERR_OUT_OF_MEMORY : AGES_OK;
}

void Player::seek_abort()
{
    img[1 - cur].release();
    img[1 - cur] = Image();
    seek_events.b.clear();
    seek_event_data.clear();
}

void Player::skip_commit()
{
    for (uint32_t i = 0; i < pslots.count(); ++i) {
        if (!(pslots[i].flags & kPsLive)) continue;
        touch(i);
        pslots[i].flags |= kPsSeeked;
    }
}

uint64_t Player::now_ns() const { return budget.real->time_ns(budget.real->user); }

// ---------------------------------------------------------------------------
// Opening, timeline, live sources
// ---------------------------------------------------------------------------

namespace {

bool near_f(float a, float b) { const float d = a - b; return d < 1e-4f && d > -1e-4f; }
bool near_v(const ages_vec3& a, const ages_vec3& b) { return near_f(a.x, b.x) && near_f(a.y, b.y) && near_f(a.z, b.z); }

bool same_space(const ages_space& a, const ages_space& b)
{
    return near_v(a.up, b.up) && near_v(a.forward, b.forward) && near_v(a.right, b.right) &&
           a.handedness == b.handedness && near_f(a.meters_per_unit, b.meters_per_unit);
}

} // namespace

// MARK payload strings, kept so that READ calls never have to load anything.
ages_result Player::load_marker_texts()
{
    if (markers.count() > reader.markers.count() && !markers.resize(reader.markers.count()))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < reader.markers.count(); ++i) {
        const uint32_t ci = reader.markers[i].chunk;
        const uint32_t seq = reader.chunks[ci].seq;
        if (i < markers.count() && markers[i].seq == seq) continue;
        Buf payload;
        payload.host = &budget.api;
        reader.priority = 0;
        ages_result r = reader.load_chunk(ci, payload);
        if (r == AGES_OK) {
            ages_replay_marker_prefix pre;
            MarkerText t{};
            t.seq = seq;
            if (payload.size < sizeof(pre)) r = AGES_ERR_CORRUPT_DATA;
            if (r == AGES_OK) {
                memcpy(&pre, payload.data, sizeof(pre));
                const uint32_t max = AGES_REPLAY_MAX_STRING_BYTES;
                const uint64_t need = (uint64_t)pre.name_len + pre.group_len + pre.meta_len;
                if (pre.name_len > max || pre.group_len > max || pre.meta_len > max ||
                    need > payload.size - sizeof(pre))
                    r = AGES_ERR_CORRUPT_DATA;
            }
            if (r == AGES_OK) {
                const uint8_t* at = payload.data + sizeof(pre);
                t.name_off = (uint32_t)marker_text.size;
                t.name_len = pre.name_len;
                t.group_off = t.name_off + pre.name_len;
                t.group_len = pre.group_len;
                t.meta_off = t.group_off + pre.group_len;
                t.meta_len = pre.meta_len;
                if (!marker_text.append(at, (uint64_t)pre.name_len + pre.group_len + pre.meta_len) ||
                    (i >= markers.count() && !markers.resize(i + 1)))
                    r = AGES_ERR_OUT_OF_MEMORY;
                else
                    markers[i] = t;
            }
        }
        payload.release();
        if (r != AGES_OK) return r == kPastEnd ? AGES_ERR_CORRUPT_DATA : r;
    }
    return AGES_OK;
}

ages_result Player::ready()
{
    if (!src) return AGES_ERR_STATE;
    if (!opened) {
        ages_result r;
        if (desc.source == AGES_REPLAY_SOURCE_RECORDER) {
            Recorder* rec = find_recorder(ctx, desc.recorder);
            MemoryStore* store = rec ? recorder_store(rec) : nullptr;
            if (!store) return AGES_ERR_STATE;
            r = reader.open_store(&budget.api, store);
            if (r == AGES_ERR_STATE) return AGES_REPLAY_PENDING; // nothing recorded yet
        } else {
            reader.priority = 0;
            r = reader.open(&budget.api, src);
        }
        if (r != AGES_OK) return r == kPastEnd ? AGES_ERR_CORRUPT_DATA : r;
        const ages_replay_head_fixed& head = reader.head.fixed;
        if (budget.real->space && !same_space(head.space, *budget.real->space)) {
            log(&budget.api, AGES_LOG_ERROR, "replay was recorded in a different coordinate space");
            return AGES_ERR_UNSUPPORTED;
        }
        if ((desc.flags & AGES_REPLAY_PLAYF_STRICT_VERSION) && head.game_protocol != desc.game_protocol) {
            log(&budget.api, AGES_LOG_ERROR, "replay game protocol %u, expected %u", head.game_protocol,
                desc.game_protocol);
            return AGES_ERR_VERSION;
        }
        opened = true;
    }
    if (reader.keyframes.count() == 0) { // a file that has only just started
        if (!live()) return AGES_ERR_CORRUPT_DATA;
        const ages_result r = refresh();
        if (r < 0) return r;
        if (reader.keyframes.count() == 0) return AGES_REPLAY_PENDING;
    }
    const ages_result r = load_marker_texts();
    if (r != AGES_OK) return r;
    if (src == &req && !settled) req.drop_used(0, ~0ull);
    settled = true;
    return AGES_OK;
}

uint64_t Player::first_time_us() const { return opened ? reader.start_us() : 0; }

uint64_t Player::last_time_us() const
{
    if (!opened) return 0;
    const uint64_t last = reader.end_us();
    return open_t1 > last ? open_t1 : last;
}

bool Player::live() const
{
    if (!opened || reader.finalized) return false;
    return desc.source == AGES_REPLAY_SOURCE_RECORDER || (reader.summary.flags & AGES_REPLAY_FILEF_LIVE) != 0;
}

uint64_t Player::follow_lag_us() const
{
    if (desc.source == AGES_REPLAY_SOURCE_RECORDER) return 0;
    const double s = reader.head.fixed.chunk_interval_s;
    return s > 0.0 && s < 3600.0 ? playback_us(s) : 1000000;
}

ages_result Player::refresh()
{
    if (!opened) return AGES_REPLAY_PENDING;
    if (desc.source == AGES_REPLAY_SOURCE_RECORDER) return AGES_OK; // sync_recorder() keeps it current
    if (src == &req && !refresh_busy) req.forget_end();
    reader.priority = 1;
    ages_result r = reader.refresh();
    if (r == kPastEnd) r = AGES_OK;
    refresh_busy = r == AGES_REPLAY_PENDING;
    if (r == AGES_OK) {
        const ages_result m = load_marker_texts();
        if (m < 0) return m;
        if (src == &req && m == AGES_OK) req.drop_used(0, ~0ull); // the scan is done with them
    }
    return r;
}

int32_t Player::keyframe_at_or_before(uint64_t t_us) const { return reader.keyframe_at_or_before(t_us); }
int32_t Player::newest_keyframe() const { return (int32_t)reader.keyframes.count() - 1; }
uint64_t Player::keyframe_time_us(int32_t k) const
{
    return k >= 0 && (uint32_t)k < reader.keyframes.count() ? reader.keyframes[(uint32_t)k].prefix.time_us : 0;
}

// An attached player reads the recorder's retained chunks: re-read its tables when they change.
bool Player::sync_recorder()
{
    Recorder* rec = find_recorder(ctx, desc.recorder);
    MemoryStore* store = rec ? recorder_store(rec) : nullptr;
    if (!store) return false;
    src = store->as_source();
    const uint8_t* open_data = nullptr;
    uint64_t open_size = 0, t0 = 0, t1 = 0;
    open_t1 = open_chunk(&open_data, &open_size, &t0, &t1) ? t1 : 0;
    if (store->base_offset == store_base && store->end_offset() == store_size &&
        store->chunks.count() == store_chunks)
        return true;
    const bool trimmed = store->base_offset != store_base;
    store_base = store->base_offset;
    store_size = store->end_offset();
    store_chunks = store->chunks.count();
    if (!opened) return true;
    if (reader.refresh() != AGES_OK || load_marker_texts() != AGES_OK) return false;
    if (trimmed && pb.seek.active && pb.seek.phase >= AGES_REPLAY_SEEK_CHAIN) {
        seek_abort(); // its keyframes may be gone: choose again
        pb.seek.phase = AGES_REPLAY_SEEK_PICK;
    }
    return true;
}

// ---------------------------------------------------------------------------
// The next-frame overlay and read-ahead
// ---------------------------------------------------------------------------

void Player::clear_overlay()
{
    for (uint32_t i = 0; i < ov_dirty.count(); ++i) ov_head[ov_dirty[i]] = 0;
    ov_dirty.b.clear();
    ov_items.b.clear();
    ov_values.clear();
    ov_t1 = 0;
}

namespace {

// Steps over one encoded VARBYTES value: enc, new_len, then the bytes or XOR pairs.
bool skip_var(Reader& r, uint32_t max_len)
{
    const uint8_t enc = r.u8();
    const uint32_t len = r.uleb32(max_len);
    if (enc == AGES_REPLAY_ENC_RAW) return r.skip(len);
    if (enc != AGES_REPLAY_ENC_XOR_RLE) return false;
    uint64_t covered = 0;
    while (r.ok && covered < len) {
        const uint64_t zeros = r.uleb32(len);
        const uint64_t literal = r.uleb32(len);
        covered += zeros + literal;
        r.skip(literal);
        if (zeros + literal == 0) return false;
    }
    return r.ok && covered == len;
}

} // namespace

// Decodes the interpolated values the first frame after the playhead changes. Anything it
// cannot decode is simply not interpolated: that frame is validated when it is applied.
void Player::build_overlay()
{
    clear_overlay();
    if (desc.flags & AGES_REPLAY_PLAYF_NO_INTERP) return;
    Image& image = img[cur];
    FrameHeaderView f;
    uint64_t consumed = 0, lower = 0;
    if (peek(AGES_REPLAY_LANE_PLAY, &f, &consumed, &lower) != AGES_OK) return;
    if (f.h.time_us <= pb.applied_us) return;
    if (ov_head.count() < image.slots.count() && !ov_head.resize(image.slots.count())) return;
    ov_t1 = f.h.time_us;
    RecordIterator records(f);
    RecordView rec;
    uint8_t scratch[AGES_REPLAY_MAX_FIXED_BYTES];
    while (records.next(&rec) == AGES_OK) {
        if (rec.kind != AGES_REPLAY_REC_SPAWN && rec.kind != AGES_REPLAY_REC_DESPAWN &&
            rec.kind != AGES_REPLAY_REC_STATE)
            continue;
        Reader r(rec.payload, rec.size);
        const uint32_t oid = r.uleb32(AGES_REPLAY_MAX_OBJECTS_HARD);
        if (!r.ok || oid >= ov_head.count() || ov_head[oid] == kBlocked) continue;
        if (ov_head[oid] == 0 && !ov_dirty.push(oid)) return;
        if (rec.kind != AGES_REPLAY_REC_STATE) { // another object from here on
            ov_head[oid] = kBlocked;
            continue;
        }
        const uint8_t flags = r.u8();
        const uint32_t mask = r.uleb32(0xFFFFFFFFu);
        if (!r.ok || (flags & 1u) || !image.is_live(oid)) {
            ov_head[oid] = kBlocked;
            continue;
        }
        const ClassDef& def = image.classes[image.slots[oid].class_index];
        for (uint32_t c = 0; c < def.channel_count; ++c) {
            if (!(mask & (1u << c))) continue;
            const ages_replay_channel_desc& ch = def.channels[c];
            if (ch.kind == AGES_REPLAY_CHANNEL_VARBYTES) {
                if (!skip_var(r, ch.size)) break;
                continue;
            }
            if (ch.size > sizeof(scratch)) break;
            memcpy(scratch, image.value(oid, c), ch.size);
            if (decode_value(r, scratch, ch.size) != AGES_OK) break;
            if (ch.interp == AGES_REPLAY_INTERP_STEP) continue;
            const OverlayItem item = {c, (uint32_t)ov_values.size, ov_head[oid]};
            if (!ov_values.append(scratch, ch.size) || !ov_items.push(item)) return;
            ov_head[oid] = ov_items.count();
        }
    }
}

// Pull sources: ask for what the play lane, and a seek in progress, will need.
void Player::pump()
{
    if (src != &req || !opened || reader.keyframes.count() == 0 || pb.failure != AGES_OK) return;
    const uint8_t* data = nullptr;
    uint64_t size = 0, total = 0;
    const uint64_t cap = budget.cap / 4;
    const bool seeking = pb.seek.active && pb.seek.phase >= AGES_REPLAY_SEEK_CHAIN;
    const int lane = seeking ? AGES_REPLAY_LANE_SEEK : AGES_REPLAY_LANE_PLAY;
    if (seeking) {
        for (uint32_t k = chain_next; k < chain_end && k < reader.keyframes.count(); ++k) {
            total += chunk_cost(reader.keyframes[k].chunk);
            if (total > cap) return;
            chunk(reader.keyframes[k].chunk, 0, &data, &size);
        }
    }
    const uint64_t until = seeking ? pb.seek.target_us
                                   : playback_us(pb.playhead_s) + pb.buffer_ahead_us;
    uint32_t n = 0;
    for (uint32_t ord = data_ordinal(cursor[lane].seq); ord < reader.data_chunks.count() && n < 64; ++ord, ++n) {
        const uint32_t ci = reader.data_chunks[ord];
        if (n >= 2 && reader.chunks[ci].time_start_us > until) break;
        total += chunk_cost(ci);
        if (total > cap && n > 0) break;
        chunk(ci, seeking || n == 0 ? 0u : 1u, &data, &size);
    }
}

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------

namespace {

template <class T> void set_host(Array<T>& a, const ages_host_api* h) { a.b.host = h; }

} // namespace

void Player::drop_source()
{
    seek_abort();
    drop_cache();
    clear_overlay();
    reader.release();
    reader = ContainerReader();
    opened = false;
    refresh_busy = false;
    settled = false;
    open_t1 = 0;
    req.release();
    if (copy) mem_free(budget.real, copy);
    copy = nullptr;
    mem.data = nullptr;
    mem.size = 0;
    src = nullptr;
    seen.b.clear();
    segments.b.clear();
    markers.b.clear();
    marker_text.clear();
}

bool player_desc_ok(ages_replay_player_desc& d)
{
    if (d.size < sizeof(d) || d.version != AGES_REPLAY_PLAYER_DESC_VERSION) return false;
    d.size = sizeof(d);
    if (d.source < AGES_REPLAY_SOURCE_MEMORY || d.source > AGES_REPLAY_SOURCE_RECORDER) return false;
    if (d.memory_budget_bytes == 0) d.memory_budget_bytes = kDefaultBudget;
    if (d.max_objects == 0) d.max_objects = kDefaultObjects;
    if (d.max_objects > AGES_REPLAY_MAX_OBJECTS_HARD) return false;
    if (!(d.buffer_ahead_s >= 0.0) || d.buffer_ahead_s > 3600.0 || !(d.max_fast_forward_ms >= 0.0) ||
        d.max_fast_forward_ms > 1e9)
        return false;
    if (d.buffer_ahead_s == 0.0) d.buffer_ahead_s = kDefaultBufferAhead;
    return true;
}

Player* player_new(Ctx* ctx, const ages_replay_player_desc& desc)
{
    void* memory = mem_alloc(ctx->host, sizeof(Player), AGES_MEM_GENERAL);
    if (!memory) return nullptr;
    Player* p = new (memory) Player();
    p->ctx = ctx;
    p->desc = desc;
    budget_init(p->budget, ctx->host, desc.memory_budget_bytes);
    const ages_host_api* h = &p->budget.api;
    p->req.host = h;
    p->req.size_hint = desc.source_size;
    set_host(p->req.ranges, h);
    set_host(p->cache, h);
    set_host(p->pslots, h);
    set_host(p->free_pslots, h);
    set_host(p->touched, h);
    set_host(p->oid_slot, h);
    set_host(p->keys.keys, h);
    set_host(p->keys.slots, h);
    set_host(p->changes, h);
    set_host(p->events, h);
    set_host(p->seek_events, h);
    p->event_data.host = h;
    p->seek_event_data.host = h;
    set_host(p->ov_head, h);
    set_host(p->ov_dirty, h);
    set_host(p->ov_items, h);
    p->ov_values.host = h;
    set_host(p->seen, h);
    set_host(p->segments, h);
    set_host(p->markers, h);
    p->marker_text.host = h;
    p->pb.loop = (desc.flags & AGES_REPLAY_PLAYF_LOOP) != 0;
    p->pb.max_ff_ns = desc.max_fast_forward_ms > 0.0 ? (uint64_t)(desc.max_fast_forward_ms * 1e6) : 0;
    if (desc.max_fast_forward_ms > 0.0 && p->pb.max_ff_ns == 0) p->pb.max_ff_ns = 1;
    p->pb.buffer_ahead_us = playback_us(desc.buffer_ahead_s);
    return p;
}

void player_delete(Player* p)
{
    if (!p) return;
    p->drop_source();
    p->img[0].release();
    p->img[1].release();
    p->cache.release();
    p->pslots.release();
    p->free_pslots.release();
    p->touched.release();
    p->oid_slot.release();
    p->keys.release();
    p->changes.release();
    p->events.release();
    p->seek_events.release();
    p->event_data.release();
    p->seek_event_data.release();
    p->ov_head.release();
    p->ov_dirty.release();
    p->ov_items.release();
    p->ov_values.release();
    p->seen.release();
    p->segments.release();
    p->markers.release();
    p->marker_text.release();
    const ages_host_api* host = p->budget.real;
    p->~Player();
    mem_free(host, p);
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------

namespace {

Ctx* context(ages_plugin_ctx* ctx) { return reinterpret_cast<Ctx*>(ctx); }

Player* find_player(ages_plugin_ctx* ctx, ages_replay_player h)
{
    return ctx ? static_cast<Player*>(context(ctx)->players.get(h.id)) : nullptr;
}

#define FIND(p, ctx, h) \
    Player* p = find_player(ctx, h); \
    if (!p) return AGES_ERR_INVALID_HANDLE

ages_result AGES_CALL create_player(ages_plugin_ctx* ctx, const ages_replay_player_desc* desc, ages_replay_player* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size >= sizeof(*desc) && desc->version != AGES_REPLAY_PLAYER_DESC_VERSION) return AGES_ERR_VERSION;
    ages_replay_player_desc d = *desc;
    if (!player_desc_ok(d)) return AGES_ERR_INVALID_ARG;

    Ctx* c = context(ctx);
    uint32_t count = 0;
    for (uint32_t i = 0; i < c->players.items.count(); ++i) count += c->players.items[i] ? 1u : 0u;
    if (count >= AGES_REPLAY_MAX_PLAYERS) return AGES_ERR_STATE;
    if (d.source == AGES_REPLAY_SOURCE_RECORDER) {
        Recorder* rec = find_recorder(c, d.recorder);
        if (!rec) return AGES_ERR_INVALID_HANDLE;
        if (!recorder_store(rec)) return AGES_ERR_STATE; // it keeps nothing in memory
    }

    Player* p = player_new(c, d);
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    uint64_t id = 0;
    if (!c->players.alloc(p, &id)) {
        player_delete(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (d.source == AGES_REPLAY_SOURCE_REQUESTS) {
        p->src = &p->req;
        playback_start(p->pb);
    } else if (d.source == AGES_REPLAY_SOURCE_RECORDER) {
        playback_start(p->pb);
        if (!p->sync_recorder()) {
            c->players.release(id);
            player_delete(p);
            return AGES_ERR_STATE;
        }
    }
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL destroy_player(ages_plugin_ctx* ctx, ages_replay_player h)
{
    FIND(p, ctx, h);
    context(ctx)->players.release(h.id);
    player_delete(p);
    return AGES_OK;
}

ages_result AGES_CALL set_source_memory(ages_plugin_ctx* ctx, ages_replay_player h, const void* data, uint64_t size,
                                        uint32_t flags)
{
    FIND(p, ctx, h);
    if (!data || size == 0 || (flags & ~AGES_REPLAY_MEMF_COPY)) return AGES_ERR_INVALID_ARG;
    if (p->desc.source != AGES_REPLAY_SOURCE_MEMORY) return AGES_ERR_STATE;
    uint8_t* copy = nullptr;
    if (flags & AGES_REPLAY_MEMF_COPY) {
        copy = (uint8_t*)mem_alloc(p->budget.real, size, AGES_MEM_FILE);
        if (!copy) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(copy, data, size);
    }
    p->begin_call();
    p->drop_source();
    p->copy = copy;
    p->mem.data = copy ? copy : (const uint8_t*)data;
    p->mem.size = size;
    p->src = &p->mem;
    if (p->resume) {
        playback_restore(p->pb);
    } else {
        playback_start(p->pb);
    }
    p->resume = false;
    const ages_result r = p->ready();
    if (r < 0) {
        playback_fail(p->pb, *p, r);
        return r;
    }
    return AGES_OK;
}

ages_result AGES_CALL get_requests(ages_plugin_ctx* ctx, ages_replay_player h, ages_replay_read_request* out,
                                   uint32_t capacity, uint32_t* out_count)
{
    FIND(p, ctx, h);
    if (!out_count || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    if (p->desc.source != AGES_REPLAY_SOURCE_REQUESTS) {
        *out_count = 0;
        return AGES_OK;
    }
    if (p->pb.failure == AGES_OK) {
        if (!p->opened) {
            const ages_result r = p->ready();
            if (r < 0) playback_fail(p->pb, *p, r);
        } else {
            if (p->refresh_busy) p->refresh();
            p->pump();
        }
    }
    const uint32_t n = p->pb.failure == AGES_OK ? p->req.pending() : 0;
    if (capacity < n) {
        *out_count = n;
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    *out_count = n;
    if (n == 0) return AGES_OK;
    uint32_t used = 0;
    for (uint32_t i = 0; i < p->req.ranges.count(); ++i) {
        const Range& r = p->req.ranges[i];
        if (r.ready) continue;
        const ages_replay_read_request q = {r.offset, r.want, r.id, r.priority};
        uint32_t at = used++; // insertion sort by (priority, offset)
        while (at > 0 && (out[at - 1].priority > q.priority ||
                          (out[at - 1].priority == q.priority && out[at - 1].offset > q.offset))) {
            out[at] = out[at - 1];
            --at;
        }
        out[at] = q;
    }
    return AGES_OK;
}

ages_result AGES_CALL provide(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t id, const void* data, uint64_t size)
{
    FIND(p, ctx, h);
    if (p->desc.source != AGES_REPLAY_SOURCE_REQUESTS) return AGES_ERR_STATE;
    return p->req.provide(id, data, size);
}

// advance (0), seek (1), jump_to_live (2) and the rebuild after a hot-swap (3) share the bracketing of one call's outputs.
ages_result drive(Player* p, int what, double arg)
{
    if (p->pb.failure != AGES_OK) return p->pb.failure;
    if (!p->pb.has_source) return AGES_ERR_STATE;
    p->begin_call();
    if (p->desc.source == AGES_REPLAY_SOURCE_RECORDER && !p->sync_recorder()) {
        playback_fail(p->pb, *p, AGES_ERR_CORRUPT_DATA);
        return AGES_ERR_CORRUPT_DATA;
    }
    p->apply_failed = false;
    ages_result r = what == 0   ? playback_advance(p->pb, *p, arg)
                    : what == 1 ? playback_seek(p->pb, *p, arg)
                    : what == 2 ? playback_jump_to_live(p->pb, *p)
                                : playback_rebuild(p->pb, *p);
    if (r >= 0) {
        p->end_call();
        if (p->apply_failed) {
            playback_fail(p->pb, *p, AGES_ERR_OUT_OF_MEMORY);
            r = AGES_ERR_OUT_OF_MEMORY;
        }
    }
    if (r < 0) {
        log(&p->budget.api, AGES_LOG_ERROR, "playback failed (%d)%s", (int)r,
            r == AGES_ERR_OUT_OF_MEMORY ? ": over memory_budget_bytes" : "");
        p->clear_overlay();
        return r;
    }
    if (p->pb.loaded && (what == 3 || !p->pb.seek.active)) p->build_overlay();
    p->pump();
    return r;
}

} // namespace

void player_finish_restore(Player& p)
{
    // Sources whose data is at hand rebuild at once, so the host can sample straight away.
    const bool at_hand = p.src == &p.mem || p.desc.source == AGES_REPLAY_SOURCE_RECORDER;
    if (p.pb.has_source && at_hand && p.pb.seek.silent) drive(&p, 3, 0.0);
}

namespace {

ages_result AGES_CALL advance(ages_plugin_ctx* ctx, ages_replay_player h, double dt_s)
{
    FIND(p, ctx, h);
    if (!(dt_s >= 0.0) || dt_s > 1e12) return AGES_ERR_INVALID_ARG;
    return drive(p, 0, dt_s);
}

ages_result AGES_CALL seek(ages_plugin_ctx* ctx, ages_replay_player h, double time_s)
{
    FIND(p, ctx, h);
    if (time_s != time_s) return AGES_ERR_INVALID_ARG;
    return drive(p, 1, time_s);
}

ages_result AGES_CALL jump_to_live(ages_plugin_ctx* ctx, ages_replay_player h)
{
    FIND(p, ctx, h);
    return drive(p, 2, 0.0);
}

ages_result readable(const Player* p)
{
    if (!p->pb.has_source) return AGES_ERR_STATE;
    if (p->pb.failure != AGES_OK) return p->pb.failure;
    return p->opened ? AGES_OK : AGES_REPLAY_PENDING;
}

// Fills only as many bytes as the caller's struct has.
template <class T> ages_result put_sized(T* out, T value)
{
    const uint32_t size = out->size;
    if (size < 8) return AGES_ERR_INVALID_ARG;
    value.size = size;
    memcpy(out, &value, size < sizeof(T) ? size : sizeof(T));
    return AGES_OK;
}

ages_result AGES_CALL get_info(ages_plugin_ctx* ctx, ages_replay_player h, ages_replay_info* out)
{
    FIND(p, ctx, h);
    if (!out) return AGES_ERR_INVALID_ARG;
    const ages_result r = readable(p);
    if (r != AGES_OK) return r;
    const ages_replay_head_fixed& head = p->reader.head.fixed;
    const ages_replay_file_summary& sum = p->reader.summary;
    ages_replay_info info{};
    info.version = AGES_REPLAY_INFO_VERSION;
    info.format_version = sum.format_version;
    info.codec_version = head.codec_version;
    info.file_flags = sum.flags;
    info.tick_rate = head.tick_rate;
    info.game_protocol = head.game_protocol;
    info.class_count = p->seen.count();
    info.keyframe_count = p->reader.keyframes.count();
    info.marker_count = p->reader.markers.count();
    info.segment_count = p->segments.count();
    info.string_count = p->reader.head.strings.count();
    info.start_s = seconds_of(p->first_time_us());
    info.duration_s = seconds_of(p->last_time_us() - p->first_time_us());
    info.keyframe_interval_s = head.keyframe_interval_s;
    info.created_unix_ms = sum.created_unix_ms;
    info.file_size = p->src->known_size();
    memcpy(info.guid, sum.guid, sizeof(info.guid));
    info.space = head.space;
    return put_sized(out, info);
}

ages_result AGES_CALL get_class(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t index, ages_replay_class_info* out,
                                ages_replay_channel_desc* channels, uint32_t capacity)
{
    FIND(p, ctx, h);
    if (!out || (!channels && capacity != 0)) return AGES_ERR_INVALID_ARG;
    if (index >= p->seen.count()) return AGES_ERR_NOT_FOUND;
    const ClassDef& def = p->seen[index];
    out->class_key = def.class_key;
    out->channel_count = def.channel_count;
    out->flags = 0;
    if (!channels) return AGES_OK;
    if (capacity < def.channel_count) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(channels, def.channels, def.channel_count * sizeof(*channels));
    return AGES_OK;
}

ages_result AGES_CALL get_text(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t what, uint32_t index, char* buf,
                               uint32_t capacity, uint32_t* out_len)
{
    FIND(p, ctx, h);
    if (!out_len || (!buf && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const char* s = nullptr;
    uint32_t len = 0;
    if (what == AGES_REPLAY_TEXT_CLASS_NAME) {
        if (index >= p->seen.count()) return AGES_ERR_NOT_FOUND;
        s = p->seen[index].name;
        len = (uint32_t)strnlen(s, AGES_REPLAY_MAX_STRING_BYTES);
    } else if (what == AGES_REPLAY_TEXT_SEGMENT_NAME) {
        if (index >= p->segments.count()) return AGES_ERR_NOT_FOUND;
        s = p->segments[index].text;
        len = p->segments[index].len;
    } else {
        const ages_result r = readable(p);
        if (r != AGES_OK) return r;
        if (what == AGES_REPLAY_TEXT_HEADER_STRING) {
            if (index >= p->reader.head.strings.count()) return AGES_ERR_NOT_FOUND;
            s = p->reader.head.strings[index];
            len = p->reader.head.string_lens[index];
        } else if (what >= AGES_REPLAY_TEXT_MARKER_NAME && what <= AGES_REPLAY_TEXT_MARKER_META) {
            if (index >= p->markers.count()) return AGES_ERR_NOT_FOUND;
            const MarkerText& m = p->markers[index];
            const uint32_t off = what == AGES_REPLAY_TEXT_MARKER_NAME    ? m.name_off
                                 : what == AGES_REPLAY_TEXT_MARKER_GROUP ? m.group_off
                                                                         : m.meta_off;
            len = what == AGES_REPLAY_TEXT_MARKER_NAME    ? m.name_len
                  : what == AGES_REPLAY_TEXT_MARKER_GROUP ? m.group_len
                                                          : m.meta_len;
            s = len != 0 ? (const char*)p->marker_text.data + off : "";
        } else {
            return AGES_ERR_INVALID_ARG;
        }
    }
    *out_len = len;
    if (capacity < len + 1) return AGES_ERR_BUFFER_TOO_SMALL;
    if (len != 0) memcpy(buf, s, len);
    buf[len] = 0;
    return AGES_OK;
}

ages_result AGES_CALL get_keyframe_times(ages_plugin_ctx* ctx, ages_replay_player h, double* out, uint32_t capacity,
                                         uint32_t* out_count)
{
    FIND(p, ctx, h);
    if (!out_count || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const ages_result r = readable(p);
    if (r != AGES_OK) return r;
    const uint32_t n = p->reader.keyframes.count();
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) out[i] = seconds_of(p->reader.keyframes[i].prefix.time_us);
    return AGES_OK;
}

ages_result AGES_CALL get_markers(ages_plugin_ctx* ctx, ages_replay_player h, const char* group,
                                  ages_replay_marker_info* out, uint32_t capacity, uint32_t* out_count)
{
    FIND(p, ctx, h);
    if (!out_count || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const ages_result r = readable(p);
    if (r != AGES_OK) return r;
    const size_t group_len = group ? strnlen(group, AGES_REPLAY_MAX_STRING_BYTES + 1) : 0;
    auto matches = [&](uint32_t i) {
        if (!group) return true;
        if (i >= p->markers.count() || p->markers[i].group_len != group_len) return false;
        return group_len == 0 || memcmp(p->marker_text.data + p->markers[i].group_off, group, group_len) == 0;
    };
    uint32_t n = 0;
    for (uint32_t i = 0; i < p->reader.markers.count(); ++i) n += matches(i) ? 1u : 0u;
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    uint32_t at = 0;
    for (uint32_t i = 0; i < p->reader.markers.count(); ++i) {
        if (!matches(i)) continue;
        const MarkerInfo& m = p->reader.markers[i];
        ages_replay_marker_info info{};
        info.time_start_s = seconds_of(m.prefix.time_start_us);
        info.time_end_s = seconds_of(m.prefix.time_end_us);
        info.data_size = m.prefix.data_size;
        info.index = i;
        info.group_id = m.group_id;
        out[at++] = info;
    }
    return AGES_OK;
}

ages_result AGES_CALL read_marker_data(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t index, void* out,
                                       uint64_t capacity, uint64_t* out_size)
{
    FIND(p, ctx, h);
    if (!out_size || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    ages_result r = readable(p);
    if (r != AGES_OK) return r;
    if (index >= p->reader.markers.count()) return AGES_ERR_NOT_FOUND;
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    r = p->chunk(p->reader.markers[index].chunk, 0, &data, &size);
    if (r != AGES_OK) return r == kPastEnd ? AGES_ERR_CORRUPT_DATA : r;
    ages_replay_marker_prefix pre;
    if (size < sizeof(pre)) return AGES_ERR_CORRUPT_DATA;
    memcpy(&pre, data, sizeof(pre));
    const uint64_t skip = sizeof(pre) + (uint64_t)pre.name_len + pre.group_len + pre.meta_len;
    if (skip > size || pre.data_size > AGES_REPLAY_MAX_MARKER_BYTES || pre.data_size > size - skip)
        return AGES_ERR_CORRUPT_DATA;
    *out_size = pre.data_size;
    if (capacity < pre.data_size) return AGES_ERR_BUFFER_TOO_SMALL;
    if (pre.data_size != 0) memcpy(out, data + skip, pre.data_size);
    return AGES_OK;
}

ages_result AGES_CALL get_state(ages_plugin_ctx* ctx, ages_replay_player h, ages_replay_player_state* out)
{
    FIND(p, ctx, h);
    if (!out) return AGES_ERR_INVALID_ARG;
    const Playback& pb = p->pb;
    ages_replay_player_state s{};
    s.version = AGES_REPLAY_PLAYER_STATE_VERSION;
    s.state = playback_state(pb);
    s.flags = (p->live() ? AGES_REPLAY_PSTATEF_LIVE : 0u) | (pb.looped ? AGES_REPLAY_PSTATEF_LOOPED : 0u);
    s.time_s = pb.playhead_s;
    s.start_s = seconds_of(p->first_time_us());
    s.duration_s = seconds_of(p->last_time_us() - p->first_time_us());
    uint64_t buffered = p->last_time_us();
    if (p->src == &p->req && p->opened) {
        buffered = playback_us(pb.playhead_s);
        for (uint32_t ord = p->data_ordinal(p->cursor[0].seq); ord < p->reader.data_chunks.count(); ++ord) {
            const ChunkInfo& info = p->reader.chunks[p->reader.data_chunks[ord]];
            if (p->cached(info.seq) < 0) break;
            if (info.time_end_us > buffered) buffered = info.time_end_us;
        }
    }
    s.buffered_until_s = seconds_of(buffered);
    if (!pb.has_source) {
        s.seek_target_s = pb.seek.active ? pb.seek.target_s : pb.playhead_s;
    } else if (pb.seek.active) {
        if (pb.seek.silent) s.seek_target_s = pb.seek.then_active ? pb.seek.then_target_s : pb.playhead_s;
        else s.seek_target_s = pb.seek.to_live ? seconds_of(p->last_time_us()) : pb.seek.target_s;
    }
    s.tick = p->tick[0];
    s.segment_index = p->segment[0];
    s.live_objects = p->live_count;
    s.pending_requests = p->desc.source == AGES_REPLAY_SOURCE_REQUESTS ? p->req.pending() : 0;
    return put_sized(out, s);
}

ages_result AGES_CALL get_changes(ages_plugin_ctx* ctx, ages_replay_player h, ages_replay_change* out,
                                  uint32_t capacity, uint32_t* out_count)
{
    FIND(p, ctx, h);
    if (!out_count || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = p->changes.count();
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (n != 0) memcpy(out, p->changes.data(), n * sizeof(*out));
    return AGES_OK;
}

ages_result AGES_CALL get_events(ages_plugin_ctx* ctx, ages_replay_player h, ages_replay_event_out* out,
                                 uint32_t capacity, uint32_t* out_count)
{
    FIND(p, ctx, h);
    if (!out_count || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = p->events.count();
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) {
        const EventRec& e = p->events[i];
        ages_replay_event_out o{};
        o.key = e.key;
        o.data = e.size != 0 ? p->event_data.data + e.off : nullptr;
        o.time_s = seconds_of(e.time_us);
        o.name_id = e.name_id;
        o.size = e.size;
        o.flags = e.flags;
        o.slot = e.slot;
        out[i] = o;
    }
    return AGES_OK;
}

const PSlot* live_slot(const Player* p, uint32_t slot)
{
    if (slot >= p->pslots.count() || !(p->pslots[slot].flags & kPsLive)) return nullptr;
    const PSlot& s = p->pslots[slot];
    return p->img[p->cur].is_live(s.oid) ? &s : nullptr;
}

ages_result AGES_CALL sample_channel(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t class_index,
                                     uint32_t channel_index, const uint32_t* slots, uint32_t count, const ages_view* out)
{
    FIND(p, ctx, h);
    if (count == 0) return AGES_OK;
    if (!slots || !out || !out->data || out->count < count) return AGES_ERR_INVALID_ARG;
    if (class_index >= p->seen.count() || channel_index >= p->seen[class_index].channel_count)
        return AGES_ERR_INVALID_ARG;
    const ages_replay_channel_desc ch = p->seen[class_index].channels[channel_index];
    if (ch.kind == AGES_REPLAY_CHANNEL_VARBYTES || out->stride < ch.size) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const PSlot* s = live_slot(p, slots[i]);
        if (!s || s->class_index != class_index) return AGES_ERR_INVALID_ARG;
    }
    Image& image = const_cast<Image&>(p->img[p->cur]); // value() only reads
    const float alpha = p->ov_t1 != 0 ? interp_alpha(p->pb.applied_us, p->ov_t1, playback_us(p->pb.playhead_s)) : 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t oid = p->pslots[slots[i]].oid;
        const uint8_t* next = nullptr;
        if (oid < p->ov_head.count() && p->ov_head[oid] != kBlocked) {
            for (uint32_t at = p->ov_head[oid]; at != 0; at = p->ov_items[at - 1].next)
                if (p->ov_items[at - 1].channel == channel_index) {
                    next = p->ov_values.data + p->ov_items[at - 1].offset;
                    break;
                }
        }
        interp_value(ch.interp, image.value(oid, channel_index), next, alpha,
                     (uint8_t*)out->data + (uint64_t)i * out->stride, ch.size);
    }
    return AGES_OK;
}

ages_result AGES_CALL read_value(ages_plugin_ctx* ctx, ages_replay_player h, uint32_t slot, uint32_t channel_index,
                                 void* out, uint32_t capacity, uint32_t* out_size)
{
    FIND(p, ctx, h);
    if (!out_size || (!out && capacity != 0)) return AGES_ERR_INVALID_ARG;
    const PSlot* s = live_slot(p, slot);
    if (!s) return AGES_ERR_NOT_FOUND;
    Image& image = const_cast<Image&>(p->img[p->cur]);
    const ClassDef& def = image.classes[image.slots[s->oid].class_index];
    if (channel_index >= def.channel_count) return AGES_ERR_INVALID_ARG;
    const uint8_t* value = nullptr;
    uint32_t size = def.channels[channel_index].size;
    if (def.channels[channel_index].kind == AGES_REPLAY_CHANNEL_VARBYTES)
        value = image.get_var(s->oid, channel_index, &size);
    else
        value = image.value(s->oid, channel_index);
    *out_size = size;
    if (capacity < size) return AGES_ERR_BUFFER_TOO_SMALL;
    if (size != 0) memcpy(out, value, size);
    return AGES_OK;
}

ages_result AGES_CALL find_slot(ages_plugin_ctx* ctx, ages_replay_player h, uint64_t key, uint32_t* out_slot)
{
    FIND(p, ctx, h);
    if (!out_slot) return AGES_ERR_INVALID_ARG;
    uint32_t slot = 0;
    if (key == 0 || !p->keys.find(key, &slot) || !(p->pslots[slot].flags & kPsLive)) return AGES_ERR_NOT_FOUND;
    *out_slot = slot;
    return AGES_OK;
}

#undef FIND

} // namespace

void fill_player_api(ages_replay_api* api)
{
    api->create_player = create_player;
    api->destroy_player = destroy_player;
    api->set_source_memory = set_source_memory;
    api->get_requests = get_requests;
    api->provide = provide;
    api->get_info = get_info;
    api->get_class = get_class;
    api->get_text = get_text;
    api->get_keyframe_times = get_keyframe_times;
    api->get_markers = get_markers;
    api->read_marker_data = read_marker_data;
    api->advance = advance;
    api->seek = seek;
    api->jump_to_live = jump_to_live;
    api->get_state = get_state;
    api->get_changes = get_changes;
    api->get_events = get_events;
    api->sample_channel = sample_channel;
    api->read_value = read_value;
    api->find_slot = find_slot;
}

void destroy_all_players(Ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->players.items.count(); ++i) {
        Player* p = static_cast<Player*>(ctx->players.items[i]);
        if (!p) continue;
        ctx->players.release(((uint64_t)ctx->players.generation[i] << 32) | (i + 1u));
        player_delete(p);
    }
}

void on_recorder_destroyed(Ctx* ctx, ages_replay_recorder h)
{
    for (uint32_t i = 0; i < ctx->players.items.count(); ++i) {
        Player* p = static_cast<Player*>(ctx->players.items[i]);
        if (!p || p->desc.source != AGES_REPLAY_SOURCE_RECORDER || p->desc.recorder.id != h.id) continue;
        log(&p->budget.api, AGES_LOG_WARN, "attached recorder destroyed");
        playback_fail(p->pb, *p, AGES_ERR_STATE);
        p->clear_overlay();
        p->reader.release(); // it points into the recorder's store
        p->reader = ContainerReader();
        p->opened = false;
        p->src = nullptr;
    }
}

} // namespace replay
} // namespace ages
