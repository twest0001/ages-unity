// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_internal.hpp - internal seams between the replay tracks (AGES own code).
//
// Written by the replay lead so tracks R1 (container), R2 (recorder/codec) and R3 (player)
// can build in parallel. After this commit R2 owns the file. Exception: a track may change
// the members inside the blocks marked "implementation-defined members (Rn)" of its own
// structs (disjoint blocks, so merges stay clean). Any other change: ask R2 via the lead.
// Never crosses the C ABI.
// Spec: docs/systems/replay/DESIGN.md. C++17, no exceptions/RTTI/STL containers/threads.
#ifndef AGES_REPLAY_INTERNAL_HPP
#define AGES_REPLAY_INTERNAL_HPP

#include "ages/ages_replay.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace ages {
namespace replay {

// ---------------------------------------------------------------------------
// Utilities (R1: src/replay_util.cpp). Until Track A's ages_core lands, replay uses these;
// the lead swaps them for ages_core later.
// ---------------------------------------------------------------------------

void* mem_alloc(const ages_host_api* host, uint64_t size, uint32_t tag);
void  mem_free(const ages_host_api* host, void* ptr);
void  log(const ages_host_api* host, int32_t level, const char* fmt, ...);
uint32_t crc32(const void* data, uint64_t size, uint32_t seed = 0);

// Growable byte buffer on host memory. Grows by doubling; reserve() fails cleanly.
struct Buf {
    const ages_host_api* host = nullptr;
    uint8_t* data = nullptr;
    uint64_t size = 0;
    uint64_t cap = 0;
    uint32_t tag = AGES_MEM_GENERAL;

    bool reserve(uint64_t n);
    bool append(const void* p, uint64_t n);
    bool resize(uint64_t n);          // new bytes zeroed
    void clear() { size = 0; }
    void release();                   // frees memory
};

// Typed growable array of trivially copyable T on host memory.
template <class T> struct Array {
    Buf b;
    T* data() const { return reinterpret_cast<T*>(b.data); }
    uint32_t count() const { return (uint32_t)(b.size / sizeof(T)); }
    bool push(const T& v) { return b.append(&v, sizeof(T)); }
    bool resize(uint32_t n) { return b.resize((uint64_t)n * sizeof(T)); }
    T& operator[](uint32_t i) const { return data()[i]; }
    void release() { b.release(); }
};

// Generational handle pool: id = (generation << 32) | (index + 1). 0 is null.
struct HandlePool {
    Array<uint32_t> generation;   // per index, >= 1
    Array<uint32_t> free_list;
    Array<void*>    items;
    bool alloc(void* item, uint64_t* out_id);
    void* get(uint64_t id) const; // null if stale/out of range
    bool release(uint64_t id);
};

// LEB128 and bounded reading. Every read checks the remaining bytes; once `ok` is false
// all later reads return zero and keep it false (sticky error, check once at the end).
bool put_uleb(Buf& out, uint64_t v);
bool put_str(Buf& out, const char* s, uint32_t len);   // LEB length + bytes

struct Reader {
    const uint8_t* p = nullptr;
    const uint8_t* end = nullptr;
    bool ok = true;

    Reader() = default;
    Reader(const void* data, uint64_t size) : p((const uint8_t*)data), end((const uint8_t*)data + size) {}
    uint64_t remaining() const { return ok ? (uint64_t)(end - p) : 0; }
    uint8_t  u8();
    uint32_t u32();
    uint64_t u64();
    double   f64();
    uint64_t uleb();                            // <= 10 bytes, no overflow
    uint32_t uleb32(uint32_t max_inclusive);    // fails if larger
    const uint8_t* bytes(uint64_t n);           // pointer into the input or null
    bool str(const char** out, uint32_t* out_len, uint32_t max_len);
    bool skip(uint64_t n);
};

// ---------------------------------------------------------------------------
// Compression (R1: src/replay_compress.cpp, zstd on host memory)
// ---------------------------------------------------------------------------

// Appends one zstd frame (content size set) to out. level clamped to [1, 19].
ages_result zcompress(const ages_host_api* host, int32_t level, const void* src, uint64_t size, Buf& out);
// Decompresses exactly mem_size bytes (frame content size must equal mem_size; ratio and
// window limits enforced). out is resized to mem_size.
ages_result zdecompress(const ages_host_api* host, const void* src, uint64_t disk_size, uint64_t mem_size, Buf& out);

// ---------------------------------------------------------------------------
// Container (R1: epic/replay_container.*, epic/replay_memory_store.*, epic/replay_header.*)
// ---------------------------------------------------------------------------

struct ChunkInfo {
    uint32_t type, flags, disk_size, mem_size;
    uint64_t offset;               // of the chunk header
    uint64_t time_start_us, time_end_us;
    uint32_t seq, crc32;
};

struct HeadInfo {                  // parsed HEAD
    ages_replay_head_fixed fixed;
    Array<const char*> strings;    // point into `storage`
    Array<uint32_t> string_lens;
    Buf storage;
};

struct KeyframeInfo {              // from KEYF prefix (+ index entry)
    ages_replay_keyframe_prefix prefix;
    uint32_t chunk;                // index into the reader's chunk table
};

struct MarkerInfo {
    ages_replay_marker_prefix prefix;
    uint32_t chunk;
    uint32_t name_id, group_id;
};

// Where a writer's bytes go. FILE_OPS = op queue drained by the host; ring = memory store.
struct ByteSink {
    virtual ages_result append(uint64_t offset, const void* data, uint64_t size) = 0;
    virtual ages_result patch(uint64_t offset, const void* data, uint64_t size) = 0;
protected:
    ~ByteSink() = default;
};

// Op queue for AGES_REPLAY_STORAGE_FILE_OPS (R1). Owns copies of the bytes.
struct OpQueue final : ByteSink {
    ages_result append(uint64_t offset, const void* data, uint64_t size) override;
    ages_result patch(uint64_t offset, const void* data, uint64_t size) override;
    // Hands out ops (pointers valid until the next drain/clear); BUFFER_TOO_SMALL rule.
    ages_result drain(ages_replay_write_op* out, uint32_t capacity, uint32_t* out_count);
    uint64_t pending_bytes() const;
    void release();
    // Call once before any other member (sets the allocator of every buffer).
    void init(const ages_host_api* host);
    // Hot-swap state (DESIGN 10): every undrained op and its bytes, so a loaded queue
    // drains byte-identically. load_state runs on an init()ed, empty queue; the input is
    // untrusted (AGES_ERR_CORRUPT_DATA, never a crash).
    ages_result save_state(Buf& out) const;
    ages_result load_state(Reader& r);
    // implementation-defined members (R1)
    Buf ops;      // ages_replay_write_op records with offsets into `bytes`
    Buf bytes;
    Buf handed;   // the batch handed out by the last drain, freed on the next one
};

// Writes the container: summary, HEAD, chunks, markers, index. Port of the local-file
// streamer's write side (R1).
struct ContainerWriter {
    ages_result begin(const ages_host_api* host, ByteSink* sink, const ages_replay_file_summary& summary,
                      const ages_replay_head_fixed& head, const char* const* strings, const uint32_t* lens,
                      uint32_t string_count);
    // Compresses unless no_compress; returns the chunk's seq.
    ages_result write_chunk(uint32_t type, const void* payload, uint64_t size, uint64_t t0_us, uint64_t t1_us,
                            int32_t level, bool no_compress, uint32_t* out_seq);
    ages_result set_marker(const ages_replay_marker_prefix& prefix, const char* name, const char* group,
                           const char* meta, const void* data, int32_t level);   // replace in place or VOID+append
    ages_result update_summary(uint64_t duration_us, uint64_t stream_bytes);    // PATCH op
    ages_result finalize(uint64_t duration_us);                                  // INDX + summary
    void release();
    // Adds an entry to the INDX segment table (the writer never decodes DATA payloads).
    ages_result add_segment(uint64_t time_us, const char* name);
    // Hot-swap state: everything needed to continue byte-identically (summary, offsets,
    // seq, index, markers, segments). load_state runs on a default-constructed writer and
    // attaches it to `sink` without writing anything. Untrusted input.
    ages_result save_state(Buf& out) const;
    ages_result load_state(const ages_host_api* host, ByteSink* sink, Reader& r);
    // implementation-defined members (R1)
    const ages_host_api* host = nullptr;
    ByteSink* sink = nullptr;
    ages_replay_file_summary summary{};
    uint64_t end_offset = 0;
    uint32_t next_seq = 0;
    Array<ages_replay_index_entry> index;
    Array<MarkerInfo> markers;     // name lookup for replacement
    Buf scratch;
    struct Segment { uint64_t time_us; uint32_t name_off, name_len; };
    struct MarkerSlot { uint32_t disk_size, name_off, name_len; };  // parallel to `markers`
    Array<MarkerSlot> marker_slots;
    Array<Segment> segments;
    Buf names;                     // marker and segment names
    uint64_t last_data_end_us = 0;
    uint64_t data_bytes = 0;       // uncompressed DATA payload bytes written
    bool open = false;             // between begin() and finalize()
};

// Byte source for readers. MEMORY: everything present. REQUESTS: missing ranges become
// requests and `get` returns AGES_REPLAY_PENDING. RECORDER: R3 adapts the recorder's store.
struct ByteSource {
    // On AGES_OK *out points at `size` bytes valid until the next call on this source.
    virtual ages_result get(uint64_t offset, uint64_t size, uint32_t priority, const uint8_t** out) = 0;
    virtual uint64_t known_size() const = 0;    // 0 = unknown
protected:
    ~ByteSource() = default;
};

// Reads and validates the container (R1). Port of the local-file streamer's read side.
struct ContainerReader {
    // Loads summary + index (or scans when not finalized) + HEAD. May return PENDING.
    ages_result open(const ages_host_api* host, ByteSource* src);
    // Re-scans past the known end for new chunks (live files). May return PENDING.
    ages_result refresh();
    // Loads, CRC-checks and decompresses chunk `i` into out. May return PENDING.
    ages_result load_chunk(uint32_t i, Buf& out);
    // Last keyframe with time <= t_us (UE GotoTimeInMS); -1 if none.
    int32_t keyframe_at_or_before(uint64_t t_us) const;
    // DATA chunk index containing t_us or the first one after it; -1 if none.
    int32_t data_chunk_for(uint64_t t_us) const;
    void release();
    // implementation-defined members (R1)
    const ages_host_api* host = nullptr;
    ByteSource* src = nullptr;
    ages_replay_file_summary summary{};
    HeadInfo head;
    Array<ChunkInfo> chunks;       // non-VOID chunks in file order
    Array<KeyframeInfo> keyframes;
    Array<MarkerInfo> markers;
    Array<uint32_t> data_chunks;   // indices into `chunks`, time-sorted
    uint64_t scan_offset = 0;      // next unscanned offset (live files)
    bool finalized = false;
    // Attached players: reads the store's tables directly (a trimmed store has an offset gap
    // that a scan cannot cross). refresh() then re-syncs with the store, and chunk, keyframe
    // and marker indices change when it has trimmed. Never PENDING.
    ages_result open_store(const ages_host_api* host, struct MemoryStore* store);
    uint64_t start_us() const;     // time of the first keyframe
    uint64_t end_us() const;       // newest DATA end or keyframe time
    uint32_t priority = 0;         // passed to ByteSource::get; set it for read-ahead loads
    Array<ContainerWriter::Segment> segments;  // from the INDX of a finalized file
    Buf segment_names;
    // internal state
    ages_result advance_open();
    ages_result scan();
    ages_result read_prefixes();
    ages_result add_chunk(const ChunkInfo& c);
    ages_result sync_store();
    MemoryStore* store = nullptr;
    Array<uint32_t> marker_name_offs;  // parallel to `markers`
    Buf marker_names;                  // u8 length + bytes
    Buf scratch;
    ages_replay_chunk_header index_header{};
    uint32_t phase = 0;
    uint32_t next_seq = 0;
    uint32_t prefix_next = 0;
    bool refreshing = false;
};

// Rolling in-memory store (R1). Port of the in-memory streamer: chunks + keyframes, trimmed
// so at least one FULL keyframe remains; snapshot() writes a standalone finalized file.
struct MemoryStore final : ByteSink {
    ages_result append(uint64_t offset, const void* data, uint64_t size) override;
    ages_result patch(uint64_t offset, const void* data, uint64_t size) override;
    ages_result trim(uint64_t keep_from_us);
    ages_result snapshot(uint64_t from_us, uint64_t to_us, const ages_writer* out);
    ByteSource* as_source();       // for attached players (R3)
    uint64_t memory_bytes() const;
    void release();
    void init(const ages_host_api* host);                          // call once before use
    ages_result add_segment(uint64_t time_us, const char* name);   // for snapshot()'s INDX
    ages_result save_state(Buf& out) const;                        // retained chunks + tables
    ages_result load_state(Reader& r);                             // init()ed, empty; untrusted
    // implementation-defined members (R1)
    const ages_host_api* host = nullptr;
    Buf file;                      // summary + HEAD + retained chunks, offsets rebased internally
    Array<ChunkInfo> chunks;
    uint64_t base_offset = 0;      // file offset of the first retained chunk
    Array<ContainerWriter::Segment> segments;   // for snapshot()'s INDX and attached players
    Buf segment_names;
    // Offsets are the original file offsets; trimmed ranges return AGES_ERR_NOT_FOUND.
    struct Source final : ByteSource {
        const MemoryStore* owner = nullptr;
        ages_result get(uint64_t offset, uint64_t size, uint32_t priority, const uint8_t** out) override;
        uint64_t known_size() const override;
    };
    Source source;
    uint64_t head_end = 0;         // `file` = [summary][HEAD] up to here, then retained chunks
    uint64_t end_offset() const;   // file offset one past the last retained byte
    const uint8_t* at(uint64_t offset, uint64_t size) const; // null if not retained
};

// inspect / recover (R1: src/replay_inspect.cpp)
ages_result inspect_file(const ages_host_api* host, const void* data, uint64_t size, ages_replay_info* out);
ages_result recover_file(const ages_host_api* host, const void* data, uint64_t size, const ages_writer* out);

// ---------------------------------------------------------------------------
// Classes, image and codec (R2: src/replay_codec.*; epic/replay_frame.*)
// Shared by recorder (R2) and player (R3).
// ---------------------------------------------------------------------------

struct ClassDef {
    uint64_t class_key;
    char name[AGES_REPLAY_MAX_STRING_BYTES + 1];
    uint32_t channel_count;
    ages_replay_channel_desc channels[AGES_REPLAY_MAX_CHANNELS];
    uint32_t value_offset[AGES_REPLAY_MAX_CHANNELS];   // offset of channel c inside a row
    uint32_t row_size;                                 // fixed part (VARBYTES: 8-byte ref)
};

// Slot.flags
static const uint32_t kSlotLive = 1u;
static const uint32_t kSlotTeleport = 2u;      // recorder: teleport staged this frame
static const uint32_t kSlotInKeyframe = 4u;    // recorder: was live in the last keyframe
static const uint32_t kSlotPendingSpawn = 8u;  // recorder: SPAWN record not committed yet

struct Slot {
    uint64_t key, parent_key;
    uint32_t class_index, owner;
    uint32_t row;                  // row in the class's value pages
    uint32_t written_mask;         // channels ever written
    uint32_t staged_mask;          // written this frame (recorder) / changed this advance (player)
    uint32_t dirty_since_keyframe; // recorder: delta keyframe bookkeeping
    uint32_t flags;                // kSlot*
    uint32_t _pad;
};

// VARBYTES value: header followed by `cap` bytes. A row holds a VarBlock* (null = empty).
struct VarBlock { uint32_t size, cap; };

// Rows of one class, in pages so that rows never move. With staging, a row is
// [image values | staged values], each ClassDef::row_size bytes.
struct ClassStore {
    Array<uint8_t*> pages;
    Array<uint32_t> free_rows;
    uint32_t rows_used, stride, rows_per_page, _pad;
};

// Open-addressing key -> slot map (keys are nonzero). Never iterated for output.
struct KeyMap {
    Array<uint64_t> keys;
    Array<uint32_t> slots;
    uint32_t used = 0;
    bool reserve(uint32_t n);                     // room for n keys without growing
    bool insert(uint64_t key, uint32_t slot);     // key must be nonzero and absent
    bool find(uint64_t key, uint32_t* out_slot) const;
    void erase(uint64_t key);
    void clear();
    void release();
};

// Latest value of every channel of every live object, per class SoA rows. The recorder
// stages writes next to it; the player applies decoded records into it.
struct Image {
    ages_result init(const ages_host_api* host, uint32_t max_objects, uint64_t memory_budget);
    ages_result add_class(const ClassDef& def, uint32_t* out_index);
    ages_result spawn(uint32_t slot, const ages_replay_spawn& s);    // slot chosen by caller
    ages_result despawn(uint32_t slot);
    uint8_t* value(uint32_t slot, uint32_t channel);                // fixed channels
    ages_result set_var(uint32_t slot, uint32_t channel, const void* data, uint32_t size);
    const uint8_t* get_var(uint32_t slot, uint32_t channel, uint32_t* out_size) const;
    void reset();                                                    // drop objects, keep classes
    void release();
    // implementation-defined members (R2)
    const ages_host_api* host = nullptr;
    Array<ClassDef> classes;
    Array<Slot> slots;             // indexed by oid; count() == highest slot used + 1
    uint32_t live_count = 0;
    uint64_t memory_budget = 0;
    uint32_t max_objects = 0;
    bool staging = false;          // recorder: set after init(), before the first add_class
    Array<ClassStore> stores;      // one per class
    Array<uint64_t> live_bits;     // one bit per slot
    KeyMap keys;                   // live keys
    uint64_t bytes_used = 0;       // counted against memory_budget
    Array<uint32_t> kf_despawned;  // recorder: oids in the last keyframe, despawned since

    bool is_live(uint32_t slot) const { return slot < slots.count() && (slots[slot].flags & kSlotLive); }
    bool find_key(uint64_t key, uint32_t* out_slot) const { return keys.find(key, out_slot); }
    uint32_t lowest_free() const;                                   // may be >= max_objects
    uint8_t* staged(uint32_t slot, uint32_t channel);               // staging rows, fixed channels
    VarBlock* staged_var(uint32_t slot, uint32_t channel);          // staging rows, VARBYTES
    ages_result reserve_var(uint32_t slot, uint32_t channel, uint32_t cap);  // image value
};

struct FrameHeaderView {
    ages_replay_frame_header h;
    const uint8_t* records;
    uint64_t records_size;
};

// Splits a DATA payload into frames, validating sizes, counts and time order (R2, port of
// ReadDemoFrame's envelope with the bounds fixes of DESIGN 11.3).
struct FrameIterator {
    FrameIterator(const void* data, uint64_t size, uint64_t chunk_t0_us, uint64_t chunk_t1_us);
    ages_result next(FrameHeaderView* out);    // AGES_OK, AGES_ERR_NOT_FOUND at the end, or CORRUPT
    Reader r;
    uint64_t t0, t1, last_time;
    uint32_t last_segment = 0;                 // segment_index never decreases
};

struct RecordView { uint8_t kind; const uint8_t* payload; uint32_t size; };

// Iterates the records of one frame.
struct RecordIterator {
    explicit RecordIterator(const FrameHeaderView& f);
    ages_result next(RecordView* out);         // AGES_OK, AGES_ERR_NOT_FOUND at the end, or CORRUPT
    Reader r;
    uint32_t left;
};

// Callbacks while applying records to an image (player outputs, fast-forward suppression).
struct ApplySink {
    virtual void on_spawn(uint32_t oid, const ages_replay_spawn& s) = 0;
    virtual void on_despawn(uint32_t oid, uint64_t key) = 0;
    virtual void on_state(uint32_t oid, uint32_t mask, bool teleport) = 0;
    virtual void on_event(uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const uint8_t* data, uint32_t size) = 0;
    virtual void on_segment(uint32_t index, const char* name, uint32_t len) = 0;
protected:
    ~ApplySink() = default;
};

// Decodes one record and applies it to the image (oid = stream slot). Validates everything
// in DESIGN 11.2. Unknown kinds are skipped. sink may be null.
ages_result apply_record(Image& img, const RecordView& rec, ApplySink* sink);

// Keyframe image (DESIGN 4.5): write from the recorder image, apply into a player image.
ages_result write_keyframe(const Image& img, uint32_t kind, const ages_replay_keyframe_prefix& prefix,
                           uint32_t segment_index, const char* segment_name, Buf& out);
ages_result apply_keyframe(Image& img, const void* payload, uint64_t size,
                           ages_replay_keyframe_prefix* out_prefix, ApplySink* sink);

// Class layout and payload writers (R2: src/replay_codec.cpp; also used by epic/).
// make_class_def validates a channel table (DESIGN 11.2) and lays out the row.
bool make_class_def(ClassDef* out, uint64_t class_key, const char* name, uint32_t name_len,
                    const ages_replay_channel_desc* channels, uint32_t channel_count);
bool same_class(const ClassDef& a, const ClassDef& b);                // key + channels
bool put_class_payload(Buf& out, uint32_t class_index, const ClassDef& def);
bool put_spawn_payload(Buf& out, uint32_t oid, const Slot& s);
// LEB mask + one RAW value per set bit, from the image values of a live slot.
bool put_raw_state(Buf& out, const Image& img, uint32_t slot, uint32_t mask);

// Value encoders used by the recorder's encode_range (R2) and by tests.
bool encode_value(Buf& out, const uint8_t* prev, const uint8_t* cur, uint32_t size);  // RAW or XOR_RLE
ages_result decode_value(Reader& r, uint8_t* inout, uint32_t size);                   // applies onto prev

// ---------------------------------------------------------------------------
// Plugin context and the split API table (R2: src/replay_plugin.cpp)
// ---------------------------------------------------------------------------

struct Recorder;   // R2
struct Player;     // R3

struct Ctx {
    const ages_host_api* host;
    HandlePool recorders;
    HandlePool players;
};

Recorder* find_recorder(Ctx* ctx, ages_replay_recorder h);    // R2
// For SOURCE_RECORDER players (R3): the recorder's retained store, or null.
MemoryStore* recorder_store(Recorder* rec);                    // R2
const Image* recorder_image(const Recorder* rec);              // R2
// The committed frames of the DATA chunk not closed yet, exactly as they will appear at the
// start of that chunk (uncompressed): t0 is the chunk's time_start_us, t1 the newest frame
// time. *out_size = 0 (data null) if there are none. Valid until the next MAIN call on the
// recorder.
void recorder_open_chunk(const Recorder* rec, const uint8_t** out_data, uint64_t* out_size,   // R2
                         uint64_t* out_t0_us, uint64_t* out_t1_us);

// R3 fills the player entries of the table; R2's stub (src/replay_player_stub.cpp, built
// only while src/replay_player.cpp does not exist) fills them with AGES_ERR_UNSUPPORTED.
void fill_player_api(ages_replay_api* api);
void destroy_all_players(Ctx* ctx);                                       // shutdown
// save_players writes complete chunks (ages_state_chunk "RPLY" + payload + zero padding to 8
// bytes) and adds their number to *io_chunk_count. On load, both pools' generations and free
// lists are already restored (RCTX): load_player_chunk gets one chunk's payload and sets
// ctx->players.items[(uint32_t)id - 1] after checking the id against the generation.
ages_result save_players(Ctx* ctx, const ages_writer* out, uint32_t* io_chunk_count);  // RPLY chunks
ages_result load_player_chunk(Ctx* ctx, uint32_t version, const void* payload, uint64_t size);
// Called by destroy_recorder so attached players move to PSTATE_FAILED.
void on_recorder_destroyed(Ctx* ctx, ages_replay_recorder h);

} // namespace replay
} // namespace ages

#endif // AGES_REPLAY_INTERNAL_HPP
