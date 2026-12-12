// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_recorder.hpp - recorder state, shared by replay_recorder.cpp, replay_plugin.cpp and
// replay_state_rec.cpp (AGES own code, MIT). Spec: DESIGN.md 4.4, 4.5, 6, 10.
#ifndef AGES_REPLAY_RECORDER_HPP
#define AGES_REPLAY_RECORDER_HPP

#include "replay_codec.hpp"
#include "replay_keyframe_policy.hpp"

namespace ages {
namespace replay {

static const uint32_t kBlockSlots = 256u;                       // slots per encode job
static const uint64_t kChunkCloseBytes = 4ull << 20;            // DATA chunk size target
static const uint64_t kDefaultBudget = 256ull << 20;
static const uint32_t kDefaultMaxObjects = 65536u;
static const uint32_t kGlobalEvent = 0xFFFFFFFFu;

enum : uint32_t { kPhaseIdle = 0, kPhaseOpen = 1, kPhaseEncoding = 2 };

// Numeric configuration (no padding: saved as bytes with the hot-swap state).
struct RecorderConfig {
    uint32_t storage, flags;
    double keyframe_interval_s, chunk_interval_s, ring_seconds;
    uint32_t full_every, tick_rate, game_protocol, max_objects;
    uint64_t memory_budget, created_unix_ms;
    int32_t compression_level;
    uint32_t _pad0;
    uint8_t guid[16];
};
static_assert(sizeof(RecorderConfig) == 88, "RecorderConfig has padding");

struct RecorderCounters {
    uint64_t first_us, last_us;   // first and newest committed frame
    uint64_t chunk_t0_us, chunk_t1_us;
    uint64_t stream_bytes;        // uncompressed DATA bytes in closed chunks
    uint32_t frame_count, keyframe_count, dropped_frames, last_tick;
    uint32_t segment_index, finalized, has_frame, _pad0;
};
static_assert(sizeof(RecorderCounters) == 72, "RecorderCounters has padding");

struct PendingEvent {
    uint32_t slot;                // kGlobalEvent = none
    uint32_t name_id, flags, size;
    uint32_t data_at;             // into event_data
    uint32_t consumed;            // already encoded with a despawn
};

struct SlotKey {
    uint64_t key;
    uint32_t slot, _pad;
};

struct PendingSegment {
    char name[AGES_REPLAY_MAX_STRING_BYTES + 1];
};

struct Block {
    Buf out;
    uint32_t records;
    uint32_t done;                // set once by the encode_range call that owns it
    uint32_t failed;
};

// FILE_OPS with a retained window: the op queue and the store receive the same bytes.
struct TeeSink final : ByteSink {
    ByteSink* a = nullptr;
    ByteSink* b = nullptr;
    ages_result append(uint64_t offset, const void* data, uint64_t size) override {
        const ages_result rc = a->append(offset, data, size);
        return rc == AGES_OK ? b->append(offset, data, size) : rc;
    }
    ages_result patch(uint64_t offset, const void* data, uint64_t size) override {
        const ages_result rc = a->patch(offset, data, size);
        return rc == AGES_OK ? b->patch(offset, data, size) : rc;
    }
};

struct Recorder {
    const ages_host_api* host = nullptr;
    uint64_t id = 0;
    RecorderConfig cfg = {};
    RecorderCounters n = {};
    uint64_t chunk_interval_us = 0, ring_us = 0;
    uint32_t phase = kPhaseIdle;

    Image img;
    ContainerWriter writer;
    OpQueue ops;
    MemoryStore store;
    TeeSink tee;
    ByteSink* sink = nullptr;
    bool has_ops = false, has_store = false;
    KeyframePolicy policy = {};

    // the frame being built; kept for the next frame if this one is dropped
    uint64_t frame_us = 0;
    uint32_t frame_tick = 0;
    char segment_name[AGES_REPLAY_MAX_STRING_BYTES + 1] = {};
    Buf class_records, segment_records, early_events, ephemerals, event_data;
    uint32_t class_record_count = 0, segment_record_count = 0, early_event_count = 0, ephemeral_count = 0;
    Array<PendingSegment> segments;     // names for the INDX segment table
    Array<uint32_t> spawns;             // slots in call order (may repeat after slot reuse)
    Array<uint32_t> despawns;           // committed slots
    Array<SlotKey> despawned_keys;      // so that later events can still name them
    Array<PendingEvent> events;
    KeyMap batch_keys;                  // duplicate check inside one spawn batch

    Array<Block> blocks;                // grows only; block_count of them are in use
    uint32_t block_count = 0;

    Buf chunk;                          // frames of the open DATA chunk
    Buf scratch;
    Array<uint64_t> keyframe_times;     // of retained keyframes (ring) or all
};

// ---- replay_recorder.cpp ----
// Allocates a recorder with every buffer attached to the host (no config, no writer yet).
Recorder* recorder_new(const ages_host_api* host);
void recorder_delete(Recorder* rec);
// Derives interval fields and sinks from cfg. Returns false if cfg is out of range.
bool recorder_config_valid(const RecorderConfig& cfg);
void recorder_apply_config(Recorder* rec);
void fill_recorder_api(ages_replay_api* api);

// ---- replay_state_rec.cpp ----
ages_result replay_state_save(Ctx* ctx, const ages_writer* out);
ages_result replay_state_load(Ctx* ctx, const void* blob, uint64_t blob_size);

// ---- replay_plugin.cpp ----
void destroy_recorders(Ctx* ctx);

} // namespace replay
} // namespace ages

#endif
