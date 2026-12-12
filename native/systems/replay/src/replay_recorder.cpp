// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_recorder.cpp - the recorder half of the API (AGES own code, MIT).
// Spec: docs/systems/replay/DESIGN.md 4.4, 4.5, 6. Threading classes: ages_replay.h.
//
// Frame records, in order: CLASS, SEGMENT, events of objects despawned this frame, DESPAWN,
// short-lived objects (spawned and despawned this frame, written only when they have
// events), SPAWN + STATE of new objects, STATE blocks in slot order, EVENT.
//
// Staging: every VARBYTES channel of an object gets a buffer of the channel's maximum size
// at spawn, so write_channel never allocates.
//
// A frame can only be refused in end_frame, before the image changes: its writes stay
// staged and its spawns, despawns and events go into the next frame.
#include "replay_recorder.hpp"

#include "replay_frame.hpp"

#include <math.h>
#include <new>

namespace ages {
namespace replay {

static const uint32_t kRecorderFlags =
    AGES_REPLAY_RECF_DELTA_KEYFRAMES | AGES_REPLAY_RECF_CLIENT_RECORDED | AGES_REPLAY_RECF_NO_COMPRESSION;

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------

Recorder* recorder_new(const ages_host_api* host) {
    void* mem = mem_alloc(host, sizeof(Recorder), AGES_MEM_GENERAL);
    if (!mem) return nullptr;
    Recorder* r = new (mem) Recorder();
    r->host = host;
    Buf* bufs[] = { &r->class_records, &r->segment_records, &r->early_events, &r->ephemerals, &r->event_data,
                    &r->segments.b, &r->spawns.b, &r->despawns.b, &r->despawned_keys.b, &r->events.b,
                    &r->batch_keys.keys.b, &r->batch_keys.slots.b, &r->blocks.b, &r->chunk, &r->scratch,
                    &r->keyframe_times.b };
    for (Buf* b : bufs) b->host = host;
    return r;
}

void recorder_delete(Recorder* r) {
    if (!r) return;
    const ages_host_api* host = r->host;
    r->writer.release();
    r->ops.release();
    r->store.release();
    r->img.release();
    for (uint32_t i = 0; i < r->blocks.count(); ++i) r->blocks[i].out.release();
    Buf* bufs[] = { &r->class_records, &r->segment_records, &r->early_events, &r->ephemerals, &r->event_data,
                    &r->segments.b, &r->spawns.b, &r->despawns.b, &r->despawned_keys.b, &r->events.b,
                    &r->blocks.b, &r->chunk, &r->scratch, &r->keyframe_times.b };
    for (Buf* b : bufs) b->release();
    r->batch_keys.release();
    r->~Recorder();
    mem_free(host, r);
}

static bool in_range(double v, double lo, double hi) { return v >= lo && v <= hi; } // false for NaN

bool recorder_config_valid(const RecorderConfig& c) {
    if (c.storage != AGES_REPLAY_STORAGE_FILE_OPS && c.storage != AGES_REPLAY_STORAGE_MEMORY_RING) return false;
    if (c.flags & ~kRecorderFlags) return false;
    if (!in_range(c.keyframe_interval_s, 0.5, 1e9) || !in_range(c.chunk_interval_s, 0.001, 1e9) ||
        !in_range(c.ring_seconds, 0.0, 1e9))
        return false;
    if (c.storage == AGES_REPLAY_STORAGE_MEMORY_RING && c.ring_seconds < c.keyframe_interval_s) return false;
    return c.full_every >= 1 && c.full_every <= kKeyframeMaxFullEvery && c.max_objects >= 1 &&
           c.max_objects <= AGES_REPLAY_MAX_OBJECTS_HARD && c.memory_budget >= 1 &&
           c.compression_level >= 1 && c.compression_level <= 19 && !c._pad0;
}

void recorder_apply_config(Recorder* r) {
    const RecorderConfig& c = r->cfg;
    r->chunk_interval_us = (uint64_t)(c.chunk_interval_s * 1e6 + 0.5);
    r->ring_us = (uint64_t)(c.ring_seconds * 1e6 + 0.5);
    r->has_ops = c.storage == AGES_REPLAY_STORAGE_FILE_OPS;
    r->has_store = c.storage == AGES_REPLAY_STORAGE_MEMORY_RING || c.ring_seconds > 0;
    if (r->has_ops) r->ops.init(r->host);
    if (r->has_store) r->store.init(r->host);
    if (r->has_ops && r->has_store) {
        r->tee.a = &r->ops;
        r->tee.b = &r->store;
        r->sink = &r->tee;
    } else if (r->has_ops) {
        r->sink = &r->ops;
    } else {
        r->sink = &r->store;
    }
}

static Recorder* get(ages_plugin_ctx* ctx, ages_replay_recorder h) {
    return ctx ? find_recorder(reinterpret_cast<Ctx*>(ctx), h) : nullptr;
}

Recorder* find_recorder(Ctx* ctx, ages_replay_recorder h) {
    return ctx ? static_cast<Recorder*>(ctx->recorders.get(h.id)) : nullptr;
}
MemoryStore* recorder_store(Recorder* rec) { return rec && rec->has_store ? &rec->store : nullptr; }
const Image* recorder_image(const Recorder* rec) { return rec ? &rec->img : nullptr; }

void recorder_open_chunk(const Recorder* rec, const uint8_t** out_data, uint64_t* out_size,
                         uint64_t* out_t0_us, uint64_t* out_t1_us) {
    const bool any = rec && rec->chunk.size;
    if (out_data) *out_data = any ? rec->chunk.data : nullptr;
    if (out_size) *out_size = any ? rec->chunk.size : 0;
    if (out_t0_us) *out_t0_us = any ? rec->n.chunk_t0_us : 0;
    if (out_t1_us) *out_t1_us = any ? rec->n.chunk_t1_us : 0;
}

// Length of a string, or `max + 1` if longer (or null).
static uint32_t str_len(const char* s, uint32_t max) {
    if (!s) return max + 1;
    uint32_t n = 0;
    while (n <= max && s[n]) ++n;
    return n;
}

static ages_result AGES_CALL create_recorder(ages_plugin_ctx* pctx, const ages_replay_recorder_desc* d,
                                             ages_replay_recorder* out) {
    Ctx* ctx = reinterpret_cast<Ctx*>(pctx);
    if (!ctx || !d || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (d->size < sizeof *d || d->version != AGES_REPLAY_RECORDER_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    const ages_host_api* host = ctx->host;

    RecorderConfig c = {};
    c.storage = d->storage;
    c.flags = d->flags;
    c.keyframe_interval_s = d->keyframe_interval_s == 0 ? 10.0 : d->keyframe_interval_s;
    c.chunk_interval_s = d->chunk_interval_s == 0 ? 1.0 : d->chunk_interval_s;
    c.ring_seconds = d->ring_seconds;
    c.full_every = d->full_keyframe_every ? d->full_keyframe_every : kKeyframeDefaultFullEvery;
    if (c.full_every > kKeyframeMaxFullEvery) c.full_every = kKeyframeMaxFullEvery;
    c.tick_rate = d->tick_rate;
    c.game_protocol = d->game_protocol;
    c.max_objects = d->max_objects ? d->max_objects : kDefaultMaxObjects;
    c.memory_budget = d->memory_budget_bytes ? d->memory_budget_bytes : kDefaultBudget;
    c.created_unix_ms = d->created_unix_ms;
    c.compression_level = !d->compression_level ? 3 : d->compression_level < 1 ? 1
                          : d->compression_level > 19 ? 19 : d->compression_level;
    memcpy(c.guid, d->guid, sizeof c.guid);
    if (!recorder_config_valid(c) || !host->space) return AGES_ERR_INVALID_ARG;

    const char* friendly = d->friendly_name ? d->friendly_name : "";
    const char* game = d->game_version ? d->game_version : "";
    if (str_len(friendly, 127) > 127 || str_len(game, 255) > 255 || d->metadata_count > 256 ||
        (d->metadata_count && !d->metadata))
        return AGES_ERR_INVALID_ARG;
    const char* strings[2 + 2 * 256];
    uint32_t lens[2 + 2 * 256];
    uint32_t count = 0;
    strings[count++] = friendly;
    strings[count++] = game;
    for (uint32_t i = 0; i < d->metadata_count; ++i) {
        strings[count++] = d->metadata[i].key;
        strings[count++] = d->metadata[i].value;
    }
    for (uint32_t i = 0; i < count; ++i) {
        lens[i] = str_len(strings[i], AGES_REPLAY_MAX_STRING_BYTES);
        if (lens[i] > AGES_REPLAY_MAX_STRING_BYTES) return AGES_ERR_INVALID_ARG;
    }

    uint32_t live = 0;
    for (uint32_t i = 0; i < ctx->recorders.items.count(); ++i) live += ctx->recorders.items[i] != nullptr;
    if (live >= AGES_REPLAY_MAX_RECORDERS) return AGES_ERR_STATE;

    Recorder* r = recorder_new(host);
    if (!r) return AGES_ERR_OUT_OF_MEMORY;
    r->cfg = c;
    recorder_apply_config(r);
    r->policy.init((uint64_t)(c.keyframe_interval_s * 1e6 + 0.5), c.full_every,
                   c.storage == AGES_REPLAY_STORAGE_FILE_OPS && (c.flags & AGES_REPLAY_RECF_DELTA_KEYFRAMES));
    ages_result rc = r->img.init(host, c.max_objects, c.memory_budget);
    r->img.staging = true;

    ages_replay_file_summary sum = {};
    sum.magic = AGES_REPLAY_FILE_MAGIC;
    sum.format_version = AGES_REPLAY_FORMAT_VERSION;
    sum.summary_size = sizeof sum;
    sum.flags = AGES_REPLAY_FILEF_LIVE;
    if (r->policy.full_every > 1) sum.flags |= AGES_REPLAY_FILEF_DELTA_KEYFRAMES;
    if (c.flags & AGES_REPLAY_RECF_CLIENT_RECORDED) sum.flags |= AGES_REPLAY_FILEF_CLIENT_RECORDED;
    sum.created_unix_ms = c.created_unix_ms;
    sum.game_protocol = c.game_protocol;
    memcpy(sum.guid, c.guid, sizeof sum.guid);
    memcpy(sum.friendly_name, friendly, lens[0]);

    ages_replay_head_fixed head = {};
    head.codec_version = AGES_REPLAY_CODEC_VERSION;
    head.flags = sum.flags & ~AGES_REPLAY_FILEF_LIVE;
    head.tick_rate = c.tick_rate;
    head.game_protocol = c.game_protocol;
    head.keyframe_interval_s = c.keyframe_interval_s;
    head.chunk_interval_s = c.chunk_interval_s;
    head.created_unix_ms = c.created_unix_ms;
    head.space = *host->space;
    head.space._pad0 = 0;
    head.string_count = count;

    if (rc == AGES_OK) rc = r->writer.begin(host, r->sink, sum, head, strings, lens, count);
    if (rc == AGES_OK && !ctx->recorders.alloc(r, &r->id)) rc = AGES_ERR_OUT_OF_MEMORY;
    if (rc != AGES_OK) {
        recorder_delete(r);
        return rc;
    }
    out->id = r->id;
    return AGES_OK;
}

static ages_result AGES_CALL destroy_recorder(ages_plugin_ctx* pctx, ages_replay_recorder h) {
    Recorder* r = get(pctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    Ctx* ctx = reinterpret_cast<Ctx*>(pctx);
    on_recorder_destroyed(ctx, h);
    ctx->recorders.release(h.id);
    recorder_delete(r);
    return AGES_OK;
}

static ages_result AGES_CALL register_class(ages_plugin_ctx* ctx, ages_replay_recorder h,
                                            const ages_replay_class_desc* d, uint32_t* out_index) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->n.finalized || r->phase == kPhaseEncoding) return AGES_ERR_STATE;
    if (!d || !out_index || d->size < sizeof *d || d->version != AGES_REPLAY_CLASS_DESC_VERSION || d->flags)
        return AGES_ERR_INVALID_ARG;
    const uint32_t len = str_len(d->name, kMaxNameLen);
    ClassDef def;
    if (len > kMaxNameLen || !make_class_def(&def, d->class_key, d->name, len, d->channels, d->channel_count))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < r->img.classes.count(); ++i) {
        if (r->img.classes[i].class_key != def.class_key) continue;
        if (!same_class(r->img.classes[i], def)) return AGES_ERR_INVALID_ARG;
        *out_index = i;
        return AGES_OK;
    }
    // The record is at most a name plus 32 channels: reserve it first so that the image and
    // the stream cannot disagree.
    if (!r->class_records.reserve(r->class_records.size + 1024)) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result rc = r->img.add_class(def, out_index);
    if (rc != AGES_OK) return rc;
    write_class_record(r->class_records, *out_index, def);
    ++r->class_record_count;
    return AGES_OK;
}

// ---------------------------------------------------------------------------
// Frame building
// ---------------------------------------------------------------------------

static ages_result AGES_CALL begin_frame(ages_plugin_ctx* ctx, ages_replay_recorder h, double time_s, uint32_t tick) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->n.finalized || r->phase != kPhaseIdle) return AGES_ERR_STATE;
    if (!in_range(time_s, 0.0, 1e12)) return AGES_ERR_INVALID_ARG;
    const uint64_t us = (uint64_t)(time_s * 1e6 + 0.5);
    if (r->n.has_frame && us < r->n.last_us) return AGES_ERR_INVALID_ARG;
    r->frame_us = us;
    r->frame_tick = tick;
    r->phase = kPhaseOpen;
    return AGES_OK;
}

static ages_result AGES_CALL spawn(ages_plugin_ctx* ctx, ages_replay_recorder h, const ages_replay_spawn* items,
                                   uint32_t count, uint32_t* out_slots) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    if (!count) return AGES_OK;
    if (!items || !out_slots) return AGES_ERR_INVALID_ARG;
    if (count > r->cfg.max_objects - r->img.live_count) return AGES_ERR_INVALID_ARG;
    r->batch_keys.clear();
    if (!r->batch_keys.reserve(count) || !r->spawns.b.reserve(r->spawns.b.size + (uint64_t)count * 4))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t key = items[i].key;
        if (!key || items[i].class_index >= r->img.classes.count() || r->img.find_key(key, nullptr) ||
            r->batch_keys.find(key, nullptr))
            return AGES_ERR_INVALID_ARG;
        r->batch_keys.insert(key, i);
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t slot = r->img.lowest_free();
        const ages_result rc = r->img.spawn(slot, items[i]);
        if (rc != AGES_OK) {
            while (i--) {
                r->img.despawn(out_slots[i]);
                r->spawns.b.size -= 4;
            }
            return rc;
        }
        r->img.slots[slot].flags |= kSlotPendingSpawn;
        r->spawns.push(slot);
        out_slots[i] = slot;
    }
    return AGES_OK;
}

// Moves the not yet encoded events of `slot` into `out` as records.
static void take_events(Recorder* r, uint32_t slot, Buf& out, uint32_t* io_records) {
    for (uint32_t i = 0; i < r->events.count(); ++i) {
        PendingEvent& e = r->events[i];
        if (e.consumed || e.slot != slot) continue;
        write_event_record(out, slot + 1, e.name_id, e.flags, r->event_data.data + e.data_at, e.size);
        e.consumed = 1;
        ++*io_records;
    }
}

static ages_result AGES_CALL despawn(ages_plugin_ctx* ctx, ages_replay_recorder h, const uint64_t* keys, uint32_t count) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    if (!count) return AGES_OK;
    if (!keys) return AGES_ERR_INVALID_ARG;
    if (count > r->img.live_count) return AGES_ERR_NOT_FOUND;
    r->batch_keys.clear();
    if (!r->batch_keys.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        if (!r->img.find_key(keys[i], nullptr) || r->batch_keys.find(keys[i], nullptr)) return AGES_ERR_NOT_FOUND;
        r->batch_keys.insert(keys[i], i);
    }
    // Reserve everything first: a despawn batch applies completely or not at all.
    const uint64_t events = r->event_data.size + (uint64_t)r->events.count() * 48;
    if (!r->despawns.b.reserve(r->despawns.b.size + (uint64_t)count * 4) ||
        !r->despawned_keys.b.reserve(r->despawned_keys.b.size + (uint64_t)count * sizeof(SlotKey)) ||
        !r->early_events.reserve(r->early_events.size + events) ||
        !r->ephemerals.reserve(r->ephemerals.size + events + (uint64_t)count * 80) ||
        !r->img.kf_despawned.b.reserve(r->img.kf_despawned.b.size + (uint64_t)count * 4))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t slot = 0;
        r->img.find_key(keys[i], &slot);
        if (r->img.slots[slot].flags & kSlotPendingSpawn) {
            // Never reached the stream: it matters only to the events that name it.
            bool has_event = false;
            for (uint32_t e = 0; e < r->events.count() && !has_event; ++e)
                has_event = !r->events[e].consumed && r->events[e].slot == slot;
            if (has_event) {
                write_spawn_record(r->ephemerals, slot, r->img.slots[slot]);
                take_events(r, slot, r->ephemerals, &r->ephemeral_count);
                write_despawn_record(r->ephemerals, slot);
                r->ephemeral_count += 2;
            }
        } else {
            take_events(r, slot, r->early_events, &r->early_event_count);
            note_despawn(r->img, slot);
            r->despawns.push(slot);
            const SlotKey sk = { keys[i], slot, 0 };
            r->despawned_keys.push(sk);
        }
        r->img.despawn(slot);
    }
    return AGES_OK;
}

static ages_result AGES_CALL write_channel(ages_plugin_ctx* ctx, ages_replay_recorder h,
                                           const ages_replay_channel_write* w) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    if (!w || w->class_index >= r->img.classes.count() || (w->flags & ~AGES_REPLAY_WRITEF_TELEPORT))
        return AGES_ERR_INVALID_ARG;
    const ClassDef& def = r->img.classes[w->class_index];
    if (w->channel_index >= def.channel_count) return AGES_ERR_INVALID_ARG;
    const ages_replay_channel_desc& ch = def.channels[w->channel_index];
    const bool var = ch.kind == AGES_REPLAY_CHANNEL_VARBYTES;
    const uint64_t count = w->values.count;
    if (!count) return AGES_OK;
    if (!w->slots || !w->values.data || (var && !w->sizes) || (!var && w->values.stride < ch.size) ||
        count > r->cfg.max_objects)
        return AGES_ERR_INVALID_ARG;
    const uint32_t bit = 1u << w->channel_index;
    const uint8_t* values = static_cast<const uint8_t*>(w->values.data);
    for (uint64_t i = 0; i < count; ++i) {
        const uint32_t slot = w->slots[i];
        if (slot >= r->img.slots.count()) return AGES_ERR_INVALID_ARG;
        Slot& s = r->img.slots[slot];
        // Atomic: another job may be setting bits of the same slot for another channel.
        if (!(__atomic_load_n(&s.flags, __ATOMIC_RELAXED) & kSlotLive) || s.class_index != w->class_index)
            return AGES_ERR_INVALID_ARG;
        const uint8_t* src = values + i * w->values.stride;
        if (var) {
            const uint32_t size = w->sizes[i];
            if (size > ch.size || (size > w->values.stride && count > 1)) return AGES_ERR_INVALID_ARG;
            VarBlock* v = r->img.staged_var(slot, w->channel_index);
            if (size) memcpy(v + 1, src, size);
            v->size = size;
        } else {
            uint8_t* dst = r->img.staged(slot, w->channel_index);
            memcpy(dst, src, ch.size);
            if (ch.kind == AGES_REPLAY_CHANNEL_TRANSFORM) {
                // The host's padding must not reach the file.
                memset(dst + offsetof(ages_transform, _pad0), 0, 4);
                memset(dst + offsetof(ages_transform, _pad1), 0, 4);
            }
        }
        __atomic_fetch_or(&s.staged_mask, bit, __ATOMIC_RELAXED);
        if (w->flags & AGES_REPLAY_WRITEF_TELEPORT) __atomic_fetch_or(&s.flags, kSlotTeleport, __ATOMIC_RELAXED);
    }
    return AGES_OK;
}

static ages_result AGES_CALL add_events(ages_plugin_ctx* ctx, ages_replay_recorder h, const ages_replay_event* ev,
                                        uint32_t count) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    if (!count) return AGES_OK;
    if (!ev || count > AGES_REPLAY_MAX_RECORDS) return AGES_ERR_INVALID_ARG;
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (ev[i].size > AGES_REPLAY_MAX_EVENT_BYTES || (ev[i].size && !ev[i].data) ||
            (ev[i].flags & ~AGES_REPLAY_EVENTF_KEEP_ON_SEEK))
            return AGES_ERR_INVALID_ARG;
        total += ev[i].size;
        if (!ev[i].key || r->img.find_key(ev[i].key, nullptr)) continue;
        bool gone = false;
        for (uint32_t k = 0; k < r->despawned_keys.count() && !gone; ++k) gone = r->despawned_keys[k].key == ev[i].key;
        if (!gone) return AGES_ERR_NOT_FOUND;
    }
    if (r->event_data.size + r->early_events.size + total > AGES_REPLAY_MAX_CHUNK_BYTES ||
        !r->events.b.reserve(r->events.b.size + (uint64_t)count * sizeof(PendingEvent)) ||
        !r->event_data.reserve(r->event_data.size + total) ||
        !r->early_events.reserve(r->early_events.size + total + (uint64_t)count * 48))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_replay_event& e = ev[i];
        uint32_t slot = kGlobalEvent;
        if (e.key && !r->img.find_key(e.key, &slot)) {
            // Despawned this frame: the record goes in front of its DESPAWN.
            for (uint32_t k = r->despawned_keys.count(); k--;) {
                if (r->despawned_keys[k].key != e.key) continue;
                write_event_record(r->early_events, r->despawned_keys[k].slot + 1, e.name_id, e.flags, e.data, e.size);
                ++r->early_event_count;
                break;
            }
            continue;
        }
        const PendingEvent p = { slot, e.name_id, e.flags, e.size, (uint32_t)r->event_data.size, 0 };
        r->event_data.append(e.data, e.size);
        r->events.push(p);
    }
    return AGES_OK;
}

static ages_result AGES_CALL begin_segment(ages_plugin_ctx* ctx, ages_replay_recorder h, const char* name) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    const uint32_t len = str_len(name, kMaxNameLen);
    if (len > kMaxNameLen || r->n.segment_index + 1 >= AGES_REPLAY_MAX_SEGMENTS) return AGES_ERR_INVALID_ARG;
    if (!r->segments.b.reserve(r->segments.b.size + sizeof(PendingSegment)) ||
        !r->segment_records.reserve(r->segment_records.size + 512))
        return AGES_ERR_OUT_OF_MEMORY;
    PendingSegment s = {};
    memcpy(s.name, name, len);
    r->segments.push(s);
    ++r->n.segment_index;
    memcpy(r->segment_name, s.name, sizeof s.name);
    write_segment_record(r->segment_records, r->n.segment_index, name, len);
    ++r->segment_record_count;
    r->policy.request(true);
    return AGES_OK;
}

// ---------------------------------------------------------------------------
// Chunks and keyframes
// ---------------------------------------------------------------------------

static uint64_t duration_us(const Recorder* r) { return r->n.has_frame ? r->n.last_us - r->n.first_us : 0; }

static ages_result close_chunk(Recorder* r) {
    if (!r->chunk.size) return AGES_OK;
    uint32_t seq = 0;
    const ages_result rc = r->writer.write_chunk(AGES_REPLAY_CHUNK_DATA, r->chunk.data, r->chunk.size, r->n.chunk_t0_us,
                                                 r->n.chunk_t1_us, r->cfg.compression_level,
                                                 (r->cfg.flags & AGES_REPLAY_RECF_NO_COMPRESSION) != 0, &seq);
    if (rc != AGES_OK) return rc;
    r->n.stream_bytes += r->chunk.size;
    r->chunk.clear();
    return r->writer.update_summary(duration_us(r), r->n.stream_bytes);
}

// Written right after the DATA chunk that ends at `time_us` was closed.
static ages_result write_keyframe_chunk(Recorder* r, uint64_t time_us) {
    const uint32_t kind = r->policy.next_kind();
    ages_replay_keyframe_prefix prefix = {};
    prefix.keyframe_index = r->policy.next_index;
    prefix.kind = kind;
    prefix.base_full_index = kind == AGES_REPLAY_KEYF_FULL ? r->policy.next_index : r->policy.base_full_index;
    prefix.data_chunk_seq = r->writer.next_seq + 1; // the first DATA chunk at or after this
    prefix.time_us = time_us;
    prefix.stream_offset = r->n.stream_bytes;
    r->scratch.clear();
    ages_result rc = write_keyframe(r->img, kind, prefix, r->n.segment_index, r->segment_name, r->scratch);
    if (rc != AGES_OK) return rc;
    if (r->scratch.size > AGES_REPLAY_MAX_CHUNK_BYTES) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t seq = 0;
    rc = r->writer.write_chunk(AGES_REPLAY_CHUNK_KEYF, r->scratch.data, r->scratch.size, time_us, time_us,
                               r->cfg.compression_level, (r->cfg.flags & AGES_REPLAY_RECF_NO_COMPRESSION) != 0, &seq);
    if (rc != AGES_OK) return rc;
    r->policy.written(time_us, kind);
    reset_keyframe_tracking(r->img);
    ++r->n.keyframe_count;
    if (r->has_store) r->keyframe_times.push(time_us);
    return r->writer.update_summary(duration_us(r), r->n.stream_bytes);
}

static void trim_ring(Recorder* r) {
    if (!r->has_store || !r->ring_us) return;
    const uint64_t keep = r->n.last_us > r->ring_us ? r->n.last_us - r->ring_us : 0;
    r->store.trim(keep);
    // Mirror the retention rule: the newest keyframe at or before `keep` stays.
    uint32_t first = 0;
    while (first + 1 < r->keyframe_times.count() && r->keyframe_times[first + 1] <= keep) ++first;
    if (first) {
        const uint32_t left = r->keyframe_times.count() - first;
        memmove(r->keyframe_times.data(), r->keyframe_times.data() + first, (size_t)left * 8);
        r->keyframe_times.b.size = (uint64_t)left * 8;
    }
}

// ---------------------------------------------------------------------------
// end_frame / encode_range / commit_frame
// ---------------------------------------------------------------------------

static uint64_t memory_in_use(const Recorder* r) {
    return r->img.bytes_used + (r->has_ops ? r->ops.pending_bytes() : 0) +
           (r->has_store ? r->store.memory_bytes() : 0) + r->chunk.size;
}

// Allocates everything the frame needs, so that nothing can fail once encoding starts.
static ages_result prepare_frame(Recorder* r) {
    if (memory_in_use(r) > r->cfg.memory_budget) {
        log(r->host, AGES_LOG_WARN, "recorder %llu over its memory budget (undrained ops?): frame delayed",
            (unsigned long long)r->id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t blocks = (r->img.slots.count() + kBlockSlots - 1) / kBlockSlots;
    const uint32_t had = r->blocks.count();
    if (blocks > had) {
        if (!r->blocks.resize(blocks)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t b = had; b < blocks; ++b) r->blocks[b].out.host = r->host;
    }
    r->block_count = blocks;

    uint64_t frame = r->class_records.size + r->segment_records.size + r->early_events.size + r->ephemerals.size +
                     (uint64_t)r->despawns.count() * 16 + r->event_data.size + (uint64_t)r->events.count() * 48 + 64;
    uint64_t records = (uint64_t)r->class_record_count + r->segment_record_count + r->early_event_count +
                       r->ephemeral_count + r->despawns.count() + r->events.count();
    for (uint32_t b = 0; b < blocks; ++b) {
        Block& blk = r->blocks[b];
        blk.records = blk.done = blk.failed = 0;
        blk.out.clear();
        uint64_t bound = 0;
        const uint32_t end = r->img.slots.count() < (b + 1) * kBlockSlots ? r->img.slots.count() : (b + 1) * kBlockSlots;
        for (uint32_t i = b * kBlockSlots; i < end; ++i) {
            const Slot& s = r->img.slots[i];
            if (!(s.flags & kSlotLive)) continue;
            const bool fresh = (s.flags & kSlotPendingSpawn) != 0;
            if (s.staged_mask) {
                const ClassDef& d = r->img.classes[s.class_index];
                for (uint32_t m = s.staged_mask; m; m &= m - 1) {
                    const uint32_t c = (uint32_t)__builtin_ctz(m);
                    if (d.channels[c].kind != AGES_REPLAY_CHANNEL_VARBYTES) continue;
                    const ages_result rc = r->img.reserve_var(i, c, r->img.staged_var(i, c)->size);
                    if (rc != AGES_OK) return rc;
                }
            }
            if (fresh) {
                frame += 64 + state_bound(r->img, i);
                records += 2;
            } else if (s.staged_mask) {
                bound += state_bound(r->img, i);
                ++records;
            }
        }
        if (!blk.out.reserve(bound)) return AGES_ERR_OUT_OF_MEMORY;
        frame += bound;
    }
    const uint64_t need = frame + sizeof(ages_replay_frame_header);
    if (need > AGES_REPLAY_MAX_CHUNK_BYTES || records > AGES_REPLAY_MAX_RECORDS) {
        log(r->host, AGES_LOG_ERROR, "frame too large for one chunk (%llu bytes)", (unsigned long long)need);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (r->chunk.size + need > AGES_REPLAY_MAX_CHUNK_BYTES) {
        const ages_result rc = close_chunk(r);
        if (rc != AGES_OK) return rc;
    }
    return r->chunk.reserve(r->chunk.size + need) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

static ages_result encode_blocks(Recorder* r, uint32_t begin, uint32_t end) {
    ages_result rc = AGES_OK;
    for (uint32_t b = begin; b < end; ++b) {
        Block& blk = r->blocks[b];
        if (__atomic_exchange_n(&blk.done, 1u, __ATOMIC_ACQ_REL)) continue; // already encoded
        const uint32_t n = r->img.slots.count();
        for (uint32_t i = b * kBlockSlots; i < n && i < (b + 1) * kBlockSlots; ++i) {
            const Slot& s = r->img.slots[i];
            if (!(s.flags & kSlotLive) || (s.flags & kSlotPendingSpawn) || !s.staged_mask) continue;
            if (!encode_slot_update(r->img, i, blk.out, &blk.records)) {
                blk.failed = 1;
                rc = AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return rc;
}

static ages_result commit(Recorder* r) {
    for (uint32_t b = 0; b < r->block_count; ++b)
        if (!__atomic_load_n(&r->blocks[b].done, __ATOMIC_ACQUIRE)) return AGES_ERR_STATE; // a range was not encoded

    if (!r->chunk.size) r->n.chunk_t0_us = r->frame_us;
    FrameEnvelope env;
    bool ok = begin_frame_envelope(r->chunk, &env, r->n.segment_index, r->frame_us, r->frame_tick);
    uint32_t records = r->class_record_count + r->segment_record_count + r->early_event_count;
    ok = ok && r->chunk.append(r->class_records.data, r->class_records.size) &&
         r->chunk.append(r->segment_records.data, r->segment_records.size) &&
         r->chunk.append(r->early_events.data, r->early_events.size);
    for (uint32_t i = 0; ok && i < r->despawns.count(); ++i, ++records)
        ok = write_despawn_record(r->chunk, r->despawns[i]);
    ok = ok && r->chunk.append(r->ephemerals.data, r->ephemerals.size);
    records += r->ephemeral_count;
    for (uint32_t i = 0; ok && i < r->spawns.count(); ++i) {
        const uint32_t slot = r->spawns[i];
        if (!r->img.is_live(slot) || !(r->img.slots[slot].flags & kSlotPendingSpawn)) continue;
        r->img.slots[slot].flags &= ~kSlotPendingSpawn;
        r->img.slots[slot].dirty_since_keyframe = 1;
        ok = write_spawn_record(r->chunk, slot, r->img.slots[slot]) && encode_slot_spawn(r->img, slot, r->chunk, &records);
        ++records;
    }
    for (uint32_t b = 0; ok && b < r->block_count; ++b) {
        Block& blk = r->blocks[b];
        ok = !blk.failed && r->chunk.append(blk.out.data, blk.out.size);
        records += blk.records;
    }
    for (uint32_t i = 0; ok && i < r->events.count(); ++i) {
        const PendingEvent& e = r->events[i];
        if (e.consumed) continue;
        ok = write_event_record(r->chunk, e.slot == kGlobalEvent ? 0 : e.slot + 1, e.name_id, e.flags,
                                r->event_data.data + e.data_at, e.size);
        ++records;
    }
    ok = ok && end_frame_envelope(r->chunk, env, records);
    if (!ok) {
        // Cannot happen after prepare_frame; if it does, drop the torn frame.
        log(r->host, AGES_LOG_ERROR, "frame encoding failed");
        r->chunk.size = env.at;
        r->policy.request(true);
    }

    for (uint32_t i = 0; i < r->segments.count(); ++i) {
        r->writer.add_segment(r->frame_us, r->segments[i].name);
        if (r->has_store) r->store.add_segment(r->frame_us, r->segments[i].name);
    }
    Buf* pending[] = { &r->class_records, &r->segment_records, &r->early_events, &r->ephemerals, &r->event_data,
                       &r->segments.b, &r->spawns.b, &r->despawns.b, &r->despawned_keys.b, &r->events.b };
    for (Buf* b : pending) b->clear();
    r->class_record_count = r->segment_record_count = r->early_event_count = r->ephemeral_count = 0;
    r->block_count = 0;
    r->phase = kPhaseIdle;
    if (!ok) return AGES_ERR_INTERNAL;

    if (!r->n.has_frame) r->n.first_us = r->frame_us;
    r->n.has_frame = 1;
    r->n.last_us = r->n.chunk_t1_us = r->frame_us;
    r->n.last_tick = r->frame_tick;
    ++r->n.frame_count;

    const bool keyframe = r->policy.due(r->frame_us);
    ages_result rc = AGES_OK;
    if (keyframe || r->frame_us - r->n.chunk_t0_us >= r->chunk_interval_us || r->chunk.size >= kChunkCloseBytes) {
        rc = close_chunk(r);
        if (rc == AGES_OK && keyframe) rc = write_keyframe_chunk(r, r->frame_us);
        trim_ring(r);
    }
    return rc;
}

static ages_result AGES_CALL end_frame(ages_plugin_ctx* ctx, ages_replay_recorder h, uint32_t flags,
                                       uint32_t* out_job_count) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseOpen) return AGES_ERR_STATE;
    if (!out_job_count || (flags & ~AGES_REPLAY_ENDF_INLINE)) return AGES_ERR_INVALID_ARG;
    *out_job_count = 0;
    const ages_result rc = prepare_frame(r);
    if (rc != AGES_OK) {
        ++r->n.dropped_frames;
        r->block_count = 0;
        r->phase = kPhaseIdle;
        return rc;
    }
    r->phase = kPhaseEncoding;
    if (flags & AGES_REPLAY_ENDF_INLINE) {
        encode_blocks(r, 0, r->block_count);
        return commit(r);
    }
    *out_job_count = r->block_count;
    return AGES_OK;
}

static ages_result AGES_CALL encode_range(ages_plugin_ctx* ctx, ages_replay_recorder h, uint32_t begin, uint32_t end,
                                          uint32_t worker_index) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseEncoding) return AGES_ERR_STATE;
    if (begin > end || end > r->block_count || worker_index >= r->host->worker_count(r->host->user))
        return AGES_ERR_INVALID_ARG;
    return encode_blocks(r, begin, end);
}

static ages_result AGES_CALL commit_frame(ages_plugin_ctx* ctx, ages_replay_recorder h) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->phase != kPhaseEncoding) return AGES_ERR_STATE;
    return commit(r);
}

// ---------------------------------------------------------------------------
// Keyframe requests, markers, output
// ---------------------------------------------------------------------------

static ages_result AGES_CALL request_keyframe(ages_plugin_ctx* ctx, ages_replay_recorder h, uint32_t full) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->n.finalized) return AGES_ERR_STATE;
    r->policy.request(full != 0);
    return AGES_OK;
}

static ages_result AGES_CALL set_marker(ages_plugin_ctx* ctx, ages_replay_recorder h, const ages_replay_marker_desc* m) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->n.finalized) return AGES_ERR_STATE;
    if (!m || m->size < sizeof *m || m->version != AGES_REPLAY_MARKER_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    const char* group = m->group ? m->group : "";
    const char* meta = m->meta ? m->meta : "";
    const uint32_t name_len = str_len(m->name, kMaxNameLen), group_len = str_len(group, kMaxNameLen),
                   meta_len = str_len(meta, kMaxNameLen);
    if (!name_len || name_len > kMaxNameLen || group_len > kMaxNameLen || meta_len > kMaxNameLen ||
        m->data_size > AGES_REPLAY_MAX_MARKER_BYTES || (m->data_size && !m->data) ||
        !(m->time_start_s <= 1e12) || !(m->time_end_s <= 1e12))
        return AGES_ERR_INVALID_ARG;
    ages_replay_marker_prefix p = {};
    p.name_len = name_len;
    p.group_len = group_len;
    p.meta_len = meta_len;
    p.time_start_us = m->time_start_s >= 0 ? (uint64_t)(m->time_start_s * 1e6 + 0.5)
                                           : r->phase != kPhaseIdle ? r->frame_us : r->n.last_us;
    p.time_end_us = m->time_end_s >= 0 ? (uint64_t)(m->time_end_s * 1e6 + 0.5) : 0;
    if (p.time_end_us < p.time_start_us) p.time_end_us = p.time_start_us;
    p.data_size = m->data_size;
    return r->writer.set_marker(p, m->name, group, meta, m->data, r->cfg.compression_level);
}

static ages_result AGES_CALL drain_ops(ages_plugin_ctx* ctx, ages_replay_recorder h, ages_replay_write_op* out,
                                       uint32_t capacity, uint32_t* out_count) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    if (!r->has_ops) return AGES_ERR_STATE;
    return r->ops.drain(out, capacity, out_count);
}

static ages_result AGES_CALL finalize(ages_plugin_ctx* ctx, ages_replay_recorder h) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (r->n.finalized || r->phase != kPhaseIdle) return AGES_ERR_STATE;
    ages_result rc = close_chunk(r);
    if (rc == AGES_OK) rc = r->writer.finalize(duration_us(r));
    if (rc == AGES_OK) r->n.finalized = 1;
    return rc;
}

static uint64_t to_us(double s) { return s <= 0 ? 0 : s >= 1e13 ? UINT64_MAX : (uint64_t)(s * 1e6 + 0.5); }

static ages_result AGES_CALL snapshot(ages_plugin_ctx* ctx, ages_replay_recorder h, double from_s, double to_s,
                                      const ages_writer* out) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (!out || !out->write || !(from_s <= to_s)) return AGES_ERR_INVALID_ARG;
    if (!r->has_store) return AGES_ERR_STATE;
    const ages_result rc = close_chunk(r); // the newest frames belong in the snapshot
    return rc == AGES_OK ? r->store.snapshot(to_us(from_s), to_us(to_s), out) : rc;
}

static ages_result AGES_CALL get_recorder_stats(ages_plugin_ctx* ctx, ages_replay_recorder h,
                                                ages_replay_recorder_stats* out) {
    Recorder* r = get(ctx, h);
    if (!r) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < 8) return AGES_ERR_INVALID_ARG;
    ages_replay_recorder_stats s = {};
    s.size = out->size < sizeof s ? out->size : (uint32_t)sizeof s;
    s.version = AGES_REPLAY_RECORDER_STATS_VERSION;
    s.time_s = (double)r->n.last_us / 1e6;
    uint64_t start = r->n.first_us;
    if (r->cfg.storage == AGES_REPLAY_STORAGE_MEMORY_RING && r->keyframe_times.count()) start = r->keyframe_times[0];
    s.duration_s = r->n.has_frame ? (double)(r->n.last_us - start) / 1e6 : 0;
    s.file_bytes = r->writer.end_offset;
    s.pending_op_bytes = r->has_ops ? r->ops.pending_bytes() : 0;
    s.memory_bytes = memory_in_use(r) + r->scratch.cap;
    for (uint32_t b = 0; b < r->blocks.count(); ++b) s.memory_bytes += r->blocks[b].out.cap;
    s.live_objects = r->img.live_count;
    s.class_count = r->img.classes.count();
    s.keyframe_count = r->n.keyframe_count;
    s.chunk_count = r->writer.next_seq;
    s.frame_count = r->n.frame_count;
    memcpy(out, &s, s.size);
    return AGES_OK;
}

void fill_recorder_api(ages_replay_api* api) {
    api->create_recorder = create_recorder;
    api->destroy_recorder = destroy_recorder;
    api->register_class = register_class;
    api->begin_frame = begin_frame;
    api->spawn = spawn;
    api->despawn = despawn;
    api->write_channel = write_channel;
    api->add_events = add_events;
    api->end_frame = end_frame;
    api->encode_range = encode_range;
    api->commit_frame = commit_frame;
    api->request_keyframe = request_keyframe;
    api->begin_segment = begin_segment;
    api->set_marker = set_marker;
    api->drain_ops = drain_ops;
    api->finalize = finalize;
    api->snapshot = snapshot;
    api->get_recorder_stats = get_recorder_stats;
}

} // namespace replay
} // namespace ages
