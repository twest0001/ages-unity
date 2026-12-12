// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_player.hpp - the player's data, shared by replay_player.cpp and replay_state_play.cpp
// (AGES own code, track R3).
#ifndef AGES_REPLAY_PLAYER_HPP
#define AGES_REPLAY_PLAYER_HPP

#include "replay_internal.hpp"
#include "replay_playback.hpp"

namespace ages {
namespace replay {

constexpr uint32_t kNoSlot = 0xFFFFFFFFu;
constexpr uint32_t kMaxChain = 64;
// What a source answers for bytes past its end (a torn tail, or nothing new yet).
constexpr ages_result kPastEnd = AGES_ERR_NOT_FOUND;

// The host, wrapped so that everything the player allocates counts against one cap.
struct Budget {
    ages_host_api api;
    const ages_host_api* real;
    uint64_t used, cap;
};

struct MemorySource final : ByteSource {
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    ages_result get(uint64_t offset, uint64_t n, uint32_t priority, const uint8_t** out) override;
    uint64_t known_size() const override { return size; }
};

struct Range {
    uint64_t offset, want, got;
    Buf data;
    uint32_t id, priority, ready, used; // used: the answer has been read
};

struct RequestSource final : ByteSource {
    const ages_host_api* host = nullptr;
    Array<Range> ranges;
    uint64_t size_hint = 0;
    uint64_t eof_at = ~0ull;
    uint32_t next_id = 1;
    ages_result get(uint64_t offset, uint64_t n, uint32_t priority, const uint8_t** out) override;
    uint64_t known_size() const override { return size_hint; }
    ages_result provide(uint32_t id, const void* data, uint64_t size);
    uint32_t pending() const;
    // Answers must stay until they are read; this frees the read ones inside [from, to).
    void drop_used(uint64_t from, uint64_t to);
    void forget_end();                           // ask again past the old end
    void remove(uint32_t i);
    void release();
};

// Player slot flags.
constexpr uint32_t kPsUsed = 1u;     // not on the free list
constexpr uint32_t kPsLive = 2u;
constexpr uint32_t kPsWasLive = 4u;  // live when this call started (valid with kPsTouched)
constexpr uint32_t kPsTouched = 8u;  // in `touched`
constexpr uint32_t kPsRevived = 16u; // despawned and spawned again within this call
constexpr uint32_t kPsSeeked = 32u;  // survived a seek or skip: report every written channel

struct PSlot {
    uint64_t key, parent_key, class_key;
    uint32_t class_index, owner;
    uint32_t oid; // slot in the current image
    uint32_t flags, mask, _pad;
};

struct CacheEntry {
    Buf data;
    uint32_t seq, _pad;
    uint64_t used_at;
};

struct Cursor {
    uint64_t off = 0;       // in the chunk `seq`
    uint64_t last_time = 0; // of the last frame passed
    uint32_t seq = 0;       // the first DATA chunk with seq >= this
    bool in_open = false;   // `off` is in the recorder's open chunk (attached players)
    uint64_t open_t0 = 0;   // which open chunk that was
};

struct EventRec {
    uint64_t key, time_us, off;
    uint32_t name_id, size, flags, slot;
};

struct OverlayItem { uint32_t channel, offset, next; };

struct SegmentName {
    uint32_t len;
    char text[AGES_REPLAY_MAX_STRING_BYTES + 1];
};

struct MarkerText {
    uint32_t seq; // of the MARK chunk the strings came from
    uint32_t name_off, name_len, group_off, group_len, meta_off, meta_len;
};

struct Player final : PlaybackSource, ApplySink {
    Ctx* ctx = nullptr;
    ages_replay_player_desc desc{};
    Budget budget{};

    // source
    ByteSource* src = nullptr;
    MemorySource mem;
    RequestSource req;
    uint8_t* copy = nullptr; // MEMF_COPY bytes (not part of the budget)
    uint64_t store_base = 0, store_size = 0;
    uint32_t store_chunks = 0;
    uint64_t open_t1 = 0; // newest frame of the recorder's open chunk, as of this call
    bool refresh_busy = false;
    bool settled = false; // the answers used while opening have been freed

    ContainerReader reader;
    bool opened = false;
    bool resume = false; // restored without its bytes: set_source_memory resumes

    Array<CacheEntry> cache;
    uint64_t cache_bytes = 0, cache_clock = 0;

    // state
    Playback pb;
    Image img[2];
    uint32_t cur = 0; // img[cur] is played; img[1 - cur] is a seek in progress
    Cursor cursor[2];
    uint32_t chain_next = 0, chain_end = 0; // keyframes still to load, [next, end)
    uint32_t tick[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t segment[2] = {0, 0};

    // slots
    Array<PSlot> pslots;
    Array<uint32_t> free_pslots;
    Array<uint32_t> touched;
    Array<uint32_t> oid_slot; // current image slot -> player slot + 1
    KeyMap keys;              // key -> newest player slot
    uint32_t live_count = 0;

    // outputs of the last advance/seek
    Array<ages_replay_change> changes;
    Array<EventRec> events, seek_events;
    Buf event_data, seek_event_data;

    // next-frame overlay
    Array<uint32_t> ov_head; // per image slot: item + 1, 0 none, ~0 blocked
    Array<uint32_t> ov_dirty;
    Array<OverlayItem> ov_items;
    Buf ov_values;
    uint64_t ov_t1 = 0;

    // things seen in the stream
    Array<ClassDef> seen;
    Array<SegmentName> segments;
    Array<MarkerText> markers;
    Buf marker_text;

    // set while a frame or keyframe is applied
    int apply_lane = AGES_REPLAY_LANE_PLAY;
    int apply_events = AGES_REPLAY_APPLY_ALL_EVENTS;
    uint64_t apply_time = 0;
    bool apply_failed = false;

    // PlaybackSource
    ages_result ready() override;
    uint64_t first_time_us() const override;
    uint64_t last_time_us() const override;
    bool live() const override;
    uint64_t follow_lag_us() const override;
    ages_result refresh() override;
    int32_t keyframe_at_or_before(uint64_t t_us) const override;
    int32_t newest_keyframe() const override;
    uint64_t keyframe_time_us(int32_t k) const override;
    ages_result next_frame_time(int lane, uint64_t* t_us) override;
    ages_result apply_frame(int lane, int events_mode) override;
    ages_result frames_ready(uint64_t t_us) override;
    ages_result seek_begin(int32_t keyframe) override;
    ages_result seek_load_step() override;
    ages_result seek_commit(bool silent) override;
    void seek_abort() override;
    void skip_commit() override;
    uint64_t now_ns() const override;

    // ApplySink
    void on_spawn(uint32_t oid, const ages_replay_spawn& s) override;
    void on_despawn(uint32_t oid, uint64_t key) override;
    void on_state(uint32_t oid, uint32_t mask, bool teleport) override;
    void on_event(uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const uint8_t* data, uint32_t size) override;
    void on_segment(uint32_t index, const char* name, uint32_t len) override;

    // helpers
    ages_result chunk(uint32_t i, uint32_t priority, const uint8_t** data, uint64_t* size);
    uint64_t chunk_cost(uint32_t i) const; // decompressed bytes, estimated before the first load
    int32_t cached(uint32_t seq) const;
    void drop_cache();
    uint32_t data_ordinal(uint32_t seq) const;
    bool open_chunk(const uint8_t** data, uint64_t* size, uint64_t* t0, uint64_t* t1) const;
    ages_result peek(int lane, FrameHeaderView* out, uint64_t* consumed, uint64_t* t_lower);
    void note_classes(const Image& image);
    ages_result load_marker_texts();
    void drop_source();
    bool sync_recorder();
    void begin_call();
    void end_call();
    void build_overlay();
    void clear_overlay();
    void pump();
    void touch(uint32_t slot);
    uint32_t spawn_slot(const Slot& s, uint64_t class_key, uint32_t oid);
    bool map_oid(uint32_t oid, uint32_t slot);
};

// Creates a player with a validated desc (defaults filled in), or null on OOM.
Player* player_new(Ctx* ctx, const ages_replay_player_desc& desc);
void player_delete(Player* p);
// Fills in the defaults of a validated desc; false if a field is out of range.
bool player_desc_ok(ages_replay_player_desc& desc);
// After a state load: rebuild at once when the bytes are already here.
void player_finish_restore(Player& p);

} // namespace replay
} // namespace ages

#endif // AGES_REPLAY_PLAYER_HPP
