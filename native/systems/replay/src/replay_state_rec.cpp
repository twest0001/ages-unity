// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_state_rec.cpp - hot-swap state: the AGST container, RCTX and RREC chunks (AGES own
// code, MIT). Spec: DESIGN.md 10, 11.2. The blob is untrusted.
//
// Chunk order: RCTX (both handle pools), one RREC per recorder, then the player chunks that
// save_players() writes (complete chunks: header, payload, padding to 8).
#include "replay_recorder.hpp"

#include "replay_frame.hpp"

namespace ages {
namespace replay {

static const uint32_t kTagContext = AGES_FOURCC('R', 'C', 'T', 'X');
static const uint32_t kTagRecorder = AGES_FOURCC('R', 'R', 'E', 'C');
static const uint32_t kTagPlayer = AGES_FOURCC('R', 'P', 'L', 'Y');
static const uint32_t kChunkVersion = 1u;
static const uint32_t kMaxKeyframeTimes = 1u << 20;

// ---------------------------------------------------------------------------
// Save
// ---------------------------------------------------------------------------

// Sticky-error writer over a Buf.
struct Out {
    Buf b;
    bool ok = true;
    void raw(const void* p, uint64_t n) { ok = ok && b.append(p, n); }
    void u8(uint8_t v) { raw(&v, 1); }
    void u32(uint32_t v) { raw(&v, 4); }
    void u64(uint64_t v) { raw(&v, 8); }
    void blob(const void* p, uint64_t n) { u64(n); raw(p, n); }
    void blob(const Buf& x) { blob(x.data, x.size); }
};

static void save_pool(Out& o, const HandlePool& p) {
    o.u32(p.generation.count());
    o.raw(p.generation.b.data, p.generation.b.size);
    o.u32(p.free_list.count());
    o.raw(p.free_list.b.data, p.free_list.b.size);
}

static void save_value(Out& o, Recorder* r, uint32_t slot, uint32_t c, bool staged) {
    const ages_replay_channel_desc& d = r->img.classes[r->img.slots[slot].class_index].channels[c];
    if (d.kind != AGES_REPLAY_CHANNEL_VARBYTES) {
        o.raw(staged ? r->img.staged(slot, c) : r->img.value(slot, c), d.size);
        return;
    }
    uint32_t len = 0;
    const uint8_t* p;
    if (staged) {
        const VarBlock* v = r->img.staged_var(slot, c);
        len = v->size;
        p = reinterpret_cast<const uint8_t*>(v + 1);
    } else {
        p = r->img.get_var(slot, c, &len);
    }
    o.u32(len);
    o.raw(p, len);
}

static ages_result save_recorder(Recorder* r, Out& o) {
    o.u64(r->id);
    o.raw(&r->cfg, sizeof r->cfg);
    o.raw(&r->n, sizeof r->n);
    o.raw(&r->policy, sizeof r->policy);
    o.raw(r->segment_name, sizeof r->segment_name);

    o.u32(r->img.classes.count());
    Buf tmp;
    tmp.host = r->host;
    for (uint32_t i = 0; o.ok && i < r->img.classes.count(); ++i) {
        tmp.clear();
        o.ok = put_class_payload(tmp, i, r->img.classes[i]);
        o.blob(tmp);
    }
    o.u32(r->img.slots.count());
    for (uint32_t i = 0; o.ok && i < r->img.slots.count(); ++i) {
        const Slot& s = r->img.slots[i];
        o.u8(r->img.is_live(i) ? 1 : 0);
        if (!r->img.is_live(i)) continue;
        o.u64(s.key);
        o.u64(s.parent_key);
        o.u32(s.class_index);
        o.u32(s.owner);
        o.u32(s.written_mask);
        o.u32(s.staged_mask);
        o.u32(s.flags);
        o.u32(s.dirty_since_keyframe);
        const uint32_t channels = r->img.classes[s.class_index].channel_count;
        for (uint32_t c = 0; c < channels; ++c) {
            if (s.written_mask & (1u << c)) save_value(o, r, i, c, false);
            if (s.staged_mask & (1u << c)) save_value(o, r, i, c, true);
        }
    }
    tmp.release();
    o.blob(r->img.kf_despawned.b);
    o.blob(r->keyframe_times.b);

    // The next frame's pending content (not empty after a delayed frame or register_class).
    o.u32(r->class_record_count);
    o.blob(r->class_records);
    o.u32(r->segment_record_count);
    o.blob(r->segment_records);
    o.u32(r->early_event_count);
    o.blob(r->early_events);
    o.u32(r->ephemeral_count);
    o.blob(r->ephemerals);
    o.blob(r->segments.b);
    o.blob(r->spawns.b);
    o.blob(r->despawns.b);
    o.blob(r->despawned_keys.b);
    o.blob(r->events.b);
    o.blob(r->event_data);
    o.blob(r->chunk);

    // The container's own state, each length-prefixed.
    Buf part;
    part.host = r->host;
    ages_result rc = r->writer.save_state(part);
    o.blob(part);
    if (rc == AGES_OK && r->has_ops) {
        part.clear();
        rc = r->ops.save_state(part);
        o.blob(part);
    }
    if (rc == AGES_OK && r->has_store) {
        part.clear();
        rc = r->store.save_state(part);
        o.blob(part);
    }
    part.release();
    if (rc != AGES_OK) return rc;
    return o.ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

static bool append_chunk(Out& body, uint32_t tag, const Buf& payload) {
    ages_state_chunk c = {};
    c.tag = tag;
    c.version = kChunkVersion;
    c.flags = AGES_CHUNK_REQUIRED;
    c.size = payload.size;
    body.raw(&c, sizeof c);
    body.raw(payload.data, payload.size);
    static const uint8_t zero[8] = { 0 };
    body.raw(zero, (8 - (payload.size & 7)) & 7);
    return body.ok;
}

static ages_result AGES_CALL buf_write(void* user, const void* data, uint64_t size) {
    return static_cast<Buf*>(user)->append(data, size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result replay_state_save(Ctx* ctx, const ages_writer* out) {
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->recorders.items.count(); ++i) {
        const Recorder* r = static_cast<const Recorder*>(ctx->recorders.items[i]);
        if (r && r->phase != kPhaseIdle) return AGES_ERR_STATE; // swap only between frames
    }
    Out body, part;
    body.b.host = part.b.host = ctx->host;
    uint32_t chunks = 0;
    ages_result rc = AGES_OK;
    save_pool(part, ctx->recorders);
    save_pool(part, ctx->players);
    if (!part.ok || !append_chunk(body, kTagContext, part.b)) rc = AGES_ERR_OUT_OF_MEMORY;
    ++chunks;
    for (uint32_t i = 0; rc == AGES_OK && i < ctx->recorders.items.count(); ++i) {
        Recorder* r = static_cast<Recorder*>(ctx->recorders.items[i]);
        if (!r) continue;
        part.b.clear();
        rc = save_recorder(r, part);
        if (rc == AGES_OK && !append_chunk(body, kTagRecorder, part.b)) rc = AGES_ERR_OUT_OF_MEMORY;
        ++chunks;
    }
    if (rc == AGES_OK) {
        const ages_writer into = { &body.b, buf_write };
        rc = save_players(ctx, &into, &chunks);
    }
    if (rc == AGES_OK) {
        ages_state_header h = {};
        h.magic = AGES_STATE_MAGIC;
        h.format = AGES_STATE_FORMAT;
        h.schema = AGES_REPLAY_STATE_SCHEMA;
        h.chunk_count = chunks;
        h.total_size = sizeof h + body.b.size;
        memcpy(h.system, AGES_REPLAY_SYSTEM_NAME, sizeof AGES_REPLAY_SYSTEM_NAME);
        h.crc32 = crc32(body.b.data, body.b.size);
        rc = out->write(out->user, &h, sizeof h);
        if (rc == AGES_OK) rc = out->write(out->user, body.b.data, body.b.size);
    }
    body.b.release();
    part.b.release();
    return rc;
}

// ---------------------------------------------------------------------------
// Load
// ---------------------------------------------------------------------------

static bool load_pool(Reader& r, HandlePool& p, uint32_t cap) {
    const uint32_t n = r.u32();
    if (!r.ok || n > cap || !p.generation.resize(n) || !p.items.resize(n) || !p.free_list.b.reserve((uint64_t)n * 4))
        return false;
    p.free_list.b.clear();
    for (uint32_t i = 0; i < n; ++i) {
        p.generation[i] = r.u32();
        p.items[i] = nullptr;
        if (!p.generation[i]) return false;
    }
    const uint32_t free_n = r.u32();
    if (!r.ok || free_n > n) return false;
    for (uint32_t i = 0; i < free_n; ++i) {
        const uint32_t index = r.u32();
        if (!r.ok || index >= n) return false;
        for (uint32_t k = 0; k < i; ++k)
            if (p.free_list[k] == index) return false;
        p.free_list.push(index);
    }
    return r.ok;
}

// A length-prefixed byte run of at most `max` bytes that is a multiple of `unit`.
static bool load_blob(Reader& r, Buf& out, uint64_t max, uint32_t unit) {
    const uint64_t n = r.u64();
    if (!r.ok || n > max || n % unit) return false;
    const uint8_t* p = r.bytes(n);
    if (!p) return false;
    out.clear();
    return out.append(p, n);
}

// The records of a pending buffer must parse and match their count.
static bool records_ok(const Buf& b, uint32_t count) {
    FrameHeaderView f = {};
    f.h.record_count = count;
    f.records = b.data;
    f.records_size = b.size;
    RecordIterator it(f);
    RecordView v;
    ages_result rc;
    while ((rc = it.next(&v)) == AGES_OK) {}
    return rc == AGES_ERR_NOT_FOUND;
}

static bool load_value(Reader& r, Recorder* rec, uint32_t slot, uint32_t c, bool staged) {
    const ages_replay_channel_desc& d = rec->img.classes[rec->img.slots[slot].class_index].channels[c];
    const bool var = d.kind == AGES_REPLAY_CHANNEL_VARBYTES;
    const uint32_t len = var ? r.u32() : d.size;
    if (!r.ok || len > d.size) return false;
    const uint8_t* p = r.bytes(len);
    if (!p) return false;
    if (!var) {
        memcpy(staged ? rec->img.staged(slot, c) : rec->img.value(slot, c), p, len);
    } else if (staged) {
        VarBlock* v = rec->img.staged_var(slot, c);
        if (len) memcpy(v + 1, p, len);
        v->size = len;
    } else {
        return rec->img.set_var(slot, c, p, len) == AGES_OK;
    }
    return true;
}

static ages_result load_image(Reader& r, Recorder* rec) {
    const ages_result bad = AGES_ERR_CORRUPT_DATA;
    const uint32_t classes = r.u32();
    if (!r.ok || classes > AGES_REPLAY_MAX_CLASSES) return bad;
    for (uint32_t i = 0; i < classes; ++i) {
        const uint64_t len = r.u64();
        const uint8_t* p = r.bytes(len);
        if (!p || len > 4096) return bad;
        const RecordView v = { AGES_REPLAY_REC_CLASS, p, (uint32_t)len };
        const ages_result rc = apply_record(rec->img, v, nullptr);
        if (rc != AGES_OK) return rc;
        if (rec->img.classes.count() != i + 1) return bad;
    }
    const uint32_t slots = r.u32();
    if (!r.ok || slots > rec->cfg.max_objects) return bad;
    for (uint32_t i = 0; i < slots; ++i) {
        const uint8_t live = r.u8();
        if (!r.ok || live > 1) return bad;
        if (!live) continue;
        ages_replay_spawn s = {};
        s.key = r.u64();
        s.parent_key = r.u64();
        s.class_index = r.u32();
        s.owner = r.u32();
        const uint32_t written = r.u32(), staged = r.u32(), flags = r.u32(), dirty = r.u32();
        if (!r.ok || s.class_index >= rec->img.classes.count()) return bad;
        const uint32_t channels = rec->img.classes[s.class_index].channel_count;
        const uint32_t valid = channels >= 32 ? 0xFFFFFFFFu : (1u << channels) - 1u;
        if (((written | staged) & ~valid) || !(flags & kSlotLive) ||
            (flags & ~(kSlotLive | kSlotTeleport | kSlotInKeyframe | kSlotPendingSpawn)) || dirty > 1)
            return bad;
        const ages_result rc = rec->img.spawn(i, s);
        if (rc != AGES_OK) return rc == AGES_ERR_OUT_OF_MEMORY ? rc : bad;
        for (uint32_t c = 0; c < channels; ++c) {
            if ((written & (1u << c)) && !load_value(r, rec, i, c, false)) return bad;
            if ((staged & (1u << c)) && !load_value(r, rec, i, c, true)) return bad;
        }
        Slot& sl = rec->img.slots[i];
        sl.written_mask = written;
        sl.staged_mask = staged;
        sl.flags = flags;
        sl.dirty_since_keyframe = dirty;
    }
    return AGES_OK;
}

template <class T> static bool slots_below(const Array<T>& a, uint32_t T::*field, uint32_t max) {
    for (uint32_t i = 0; i < a.count(); ++i)
        if (a[i].*field >= max) return false;
    return true;
}

static bool all_below(const Array<uint32_t>& a, uint32_t max) {
    for (uint32_t i = 0; i < a.count(); ++i)
        if (a[i] >= max) return false;
    return true;
}

static ages_result load_recorder(Ctx* ctx, Reader& r) {
    const ages_result bad = AGES_ERR_CORRUPT_DATA;
    const uint64_t id = r.u64();
    const uint32_t index = (uint32_t)id - 1;
    if (!r.ok || !(uint32_t)id || index >= ctx->recorders.generation.count() ||
        ctx->recorders.generation[index] != (uint32_t)(id >> 32) || ctx->recorders.items[index])
        return bad;
    for (uint32_t i = 0; i < ctx->recorders.free_list.count(); ++i)
        if (ctx->recorders.free_list[i] == index) return bad;

    RecorderConfig cfg;
    RecorderCounters n;
    KeyframePolicy policy;
    const uint8_t* p = r.bytes(sizeof cfg + sizeof n + sizeof policy);
    if (!p) return bad;
    memcpy(&cfg, p, sizeof cfg);
    memcpy(&n, p + sizeof cfg, sizeof n);
    memcpy(&policy, p + sizeof cfg + sizeof n, sizeof policy);
    if (!recorder_config_valid(cfg) || n.finalized > 1 || n.has_frame > 1 || n.last_us < n.first_us ||
        n.segment_index >= AGES_REPLAY_MAX_SEGMENTS || policy.full_every < 1 ||
        policy.full_every > kKeyframeMaxFullEvery || policy.requested > 1 || policy.requested_full > 1)
        return bad;

    Recorder* rec = recorder_new(ctx->host);
    if (!rec) return AGES_ERR_OUT_OF_MEMORY;
    // Owned by the pool from here on: a failed load destroys every recorder.
    ctx->recorders.items[index] = rec;
    rec->id = id;
    rec->cfg = cfg;
    rec->n = n;
    rec->policy = policy;
    recorder_apply_config(rec);
    if (rec->img.init(ctx->host, cfg.max_objects, cfg.memory_budget) != AGES_OK) return bad;
    rec->img.staging = true;

    const uint8_t* name = r.bytes(sizeof rec->segment_name);
    if (!name || name[sizeof rec->segment_name - 1]) return bad;
    memcpy(rec->segment_name, name, sizeof rec->segment_name);
    ages_result rc = load_image(r, rec);
    if (rc != AGES_OK) return rc;

    const uint32_t max = cfg.max_objects;
    const uint64_t big = AGES_REPLAY_MAX_CHUNK_BYTES;
    if (!load_blob(r, rec->img.kf_despawned.b, (uint64_t)max * 4, 4) || !all_below(rec->img.kf_despawned, max) ||
        !load_blob(r, rec->keyframe_times.b, (uint64_t)kMaxKeyframeTimes * 8, 8))
        return bad;
    rec->class_record_count = r.u32();
    if (!load_blob(r, rec->class_records, big, 1) || !records_ok(rec->class_records, rec->class_record_count)) return bad;
    rec->segment_record_count = r.u32();
    if (!load_blob(r, rec->segment_records, big, 1) || !records_ok(rec->segment_records, rec->segment_record_count))
        return bad;
    rec->early_event_count = r.u32();
    if (!load_blob(r, rec->early_events, big, 1) || !records_ok(rec->early_events, rec->early_event_count)) return bad;
    rec->ephemeral_count = r.u32();
    if (!load_blob(r, rec->ephemerals, big, 1) || !records_ok(rec->ephemerals, rec->ephemeral_count)) return bad;
    if (!load_blob(r, rec->segments.b, (uint64_t)AGES_REPLAY_MAX_SEGMENTS * sizeof(PendingSegment), sizeof(PendingSegment)) ||
        !load_blob(r, rec->spawns.b, big, 4) || !all_below(rec->spawns, max) ||
        !load_blob(r, rec->despawns.b, big, 4) || !all_below(rec->despawns, max) ||
        !load_blob(r, rec->despawned_keys.b, big, sizeof(SlotKey)) ||
        !slots_below(rec->despawned_keys, &SlotKey::slot, max) ||
        !load_blob(r, rec->events.b, big, sizeof(PendingEvent)) || !load_blob(r, rec->event_data, big, 1) ||
        !load_blob(r, rec->chunk, big, 1))
        return bad;
    for (uint32_t i = 0; i < rec->segments.count(); ++i)
        if (rec->segments[i].name[AGES_REPLAY_MAX_STRING_BYTES]) return bad;
    for (uint32_t i = 0; i < rec->events.count(); ++i) {
        const PendingEvent& e = rec->events[i];
        if ((e.slot != kGlobalEvent && e.slot >= max) || e.size > AGES_REPLAY_MAX_EVENT_BYTES || e.consumed > 1 ||
            (uint64_t)e.data_at + e.size > rec->event_data.size)
            return bad;
    }

    Buf part;
    part.host = ctx->host;
    auto sub = [&](ages_result (*load)(Recorder*, Reader&)) -> ages_result {
        if (!load_blob(r, part, 1ull << 32, 1)) return bad;
        Reader in(part.data, part.size);
        const ages_result res = load(rec, in);
        return res != AGES_OK ? res : in.ok && !in.remaining() ? AGES_OK : bad;
    };
    rc = sub([](Recorder* x, Reader& in) { return x->writer.load_state(x->host, x->sink, in); });
    if (rc == AGES_OK && rec->has_ops) rc = sub([](Recorder* x, Reader& in) { return x->ops.load_state(in); });
    if (rc == AGES_OK && rec->has_store) rc = sub([](Recorder* x, Reader& in) { return x->store.load_state(in); });
    part.release();
    if (rc != AGES_OK) return rc;
    return r.ok && !r.remaining() ? AGES_OK : bad;
}

static void clear_pool(HandlePool& p) {
    p.generation.b.clear();
    p.free_list.b.clear();
    p.items.b.clear();
}

ages_result replay_state_load(Ctx* ctx, const void* blob, uint64_t blob_size) {
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->recorders.items.count(); ++i)
        if (ctx->recorders.items[i]) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < ctx->players.items.count(); ++i)
        if (ctx->players.items[i]) return AGES_ERR_STATE;

    ages_state_header h;
    if (blob_size < sizeof h) return AGES_ERR_CORRUPT_DATA;
    memcpy(&h, blob, sizeof h);
    char system[sizeof h.system] = {};
    memcpy(system, AGES_REPLAY_SYSTEM_NAME, sizeof AGES_REPLAY_SYSTEM_NAME);
    if (h.magic != AGES_STATE_MAGIC || h.total_size != blob_size || memcmp(h.system, system, sizeof system))
        return AGES_ERR_CORRUPT_DATA;
    if (h.format != AGES_STATE_FORMAT || h.schema != AGES_REPLAY_STATE_SCHEMA) return AGES_ERR_VERSION;
    const uint8_t* body = static_cast<const uint8_t*>(blob) + sizeof h;
    if (h.crc32 != crc32(body, blob_size - sizeof h)) return AGES_ERR_CORRUPT_DATA;

    Reader r(body, blob_size - sizeof h);
    ages_result rc = AGES_OK;
    bool have_context = false;
    for (uint32_t i = 0; rc == AGES_OK && i < h.chunk_count; ++i) {
        const uint8_t* p = r.bytes(sizeof(ages_state_chunk));
        if (!p) { rc = AGES_ERR_CORRUPT_DATA; break; }
        ages_state_chunk c;
        memcpy(&c, p, sizeof c);
        const uint8_t* payload = r.bytes(c.size);
        if (!payload || !r.skip((8 - (c.size & 7)) & 7)) { rc = AGES_ERR_CORRUPT_DATA; break; }
        Reader in(payload, c.size);
        if (c.tag == kTagContext && c.version == kChunkVersion) {
            if (have_context || !load_pool(in, ctx->recorders, AGES_REPLAY_MAX_RECORDERS) ||
                !load_pool(in, ctx->players, AGES_REPLAY_MAX_PLAYERS) || in.remaining())
                rc = AGES_ERR_CORRUPT_DATA;
            have_context = true;
        } else if (c.tag == kTagRecorder && c.version == kChunkVersion) {
            rc = have_context ? load_recorder(ctx, in) : AGES_ERR_CORRUPT_DATA;
        } else if (c.tag == kTagPlayer) {
            rc = have_context ? load_player_chunk(ctx, c.version, payload, c.size) : AGES_ERR_CORRUPT_DATA;
        } else if (c.flags & AGES_CHUNK_REQUIRED) {
            rc = AGES_ERR_VERSION;
        }
    }
    if (rc == AGES_OK && (!have_context || r.remaining())) rc = AGES_ERR_CORRUPT_DATA;
    // Every recorder slot is either free or loaded.
    if (rc == AGES_OK) {
        uint32_t live = 0;
        for (uint32_t i = 0; i < ctx->recorders.items.count(); ++i) live += ctx->recorders.items[i] != nullptr;
        if (live + ctx->recorders.free_list.count() != ctx->recorders.items.count()) rc = AGES_ERR_CORRUPT_DATA;
    }
    if (rc != AGES_OK) {
        log(ctx->host, AGES_LOG_ERROR, "state_load failed (%d)", (int)rc);
        destroy_all_players(ctx);
        destroy_recorders(ctx);
        clear_pool(ctx->recorders);
        clear_pool(ctx->players);
    }
    return rc;
}

} // namespace replay
} // namespace ages
