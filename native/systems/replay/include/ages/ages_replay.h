/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_replay.h - replay / flight recorder: record a networked match, play it back,
 * scrub, spectate. System name "replay". Spec: docs/systems/replay/DESIGN.md.
 *
 * AGES's own contract (Awesome Game Engine Systems), not copied from Unreal Engine.
 * Parts of the implementation behind it are ported from UE 5.9 and live in
 * native/systems/replay/epic/ under the Unreal Engine EULA.
 *
 * Model in one paragraph. The host describes object CLASSES (a stable 64-bit key plus
 * up to 32 typed CHANNELS: a transform, a fixed-size byte block, or a variable-size byte
 * block). Each recorded frame it spawns/despawns OBJECTS (keyed by the host's own
 * nonzero 64-bit network id), writes the channel values that changed, and adds EVENTS.
 * The recorder keeps the latest value of every channel (the "image"), so it writes
 * delta-encoded frames plus periodic KEYFRAMES without asking the host for anything.
 * A PLAYER reads a file (from memory, by pulling byte ranges, or straight from a live
 * recorder for kill-cams), and after every advance()/seek() reports a change list
 * (spawn / despawn / changed) and lets the host sample interpolated channel values.
 * Nothing goes through the live netcode: the host drives proxies.
 *
 * Threading classes (docs/ARCHITECTURE.md section 4):
 *   MAIN  - never concurrent with any other call on the same recorder/player.
 *   RANGE - job-safe; concurrent with other RANGE calls on the same object as long as the
 *           documented disjointness holds. Never calls back into the host except the
 *           allocator and log.
 *   READ  - concurrent with other READ and RANGE calls; no MAIN call may run at the same time.
 * Different recorders/players are independent: MAIN calls on different handles may run
 * on different threads at the same time.
 *
 * Every function takes the plugin context first and returns ages_result. Array outputs
 * follow the BUFFER_TOO_SMALL rule: on AGES_ERR_BUFFER_TOO_SMALL, *out_count holds the
 * required count and nothing else changed. Pointers handed out by the library (event
 * data, write-op data) stay valid until the next MAIN call on the same handle unless the
 * comment says otherwise.
 */
#ifndef AGES_REPLAY_H
#define AGES_REPLAY_H

#include "ages/ages_plugin.h"
#include "ages/ages_replay_format.h"

AGES_BEGIN_C

#define AGES_REPLAY_SYSTEM_NAME  "replay"
#define AGES_REPLAY_API_MAJOR    1u
#define AGES_REPLAY_API_MINOR    0u  /* == ages_replay_api.version */
#define AGES_REPLAY_STATE_SCHEMA 1u

AGES_DEFINE_HANDLE(ages_replay_recorder);
AGES_DEFINE_HANDLE(ages_replay_player);

/* Informational (positive) results. */
#define AGES_REPLAY_PENDING 1  /* needs data that has not arrived yet: serve get_requests() and call again */
#define AGES_REPLAY_ENDED   2  /* the playhead reached the end of a finished replay */

/* Library-wide limits (also answered by query(): "max_recorders", "max_players",
 * "format_version", "codec_version", "max_channels", "max_var_bytes"). */
#define AGES_REPLAY_MAX_RECORDERS 16u
#define AGES_REPLAY_MAX_PLAYERS   64u

/* ======================================================================== */
/* Shared descriptions                                                       */
/* ======================================================================== */

#define AGES_REPLAY_CHANNEL_TRANSFORM 1u /* value is one ages_transform (48 bytes) */
#define AGES_REPLAY_CHANNEL_BYTES     2u /* fixed `size` bytes, size <= AGES_REPLAY_MAX_FIXED_BYTES */
#define AGES_REPLAY_CHANNEL_VARBYTES  3u /* 0..size bytes, size <= AGES_REPLAY_MAX_VAR_BYTES */

#define AGES_REPLAY_INTERP_STEP      0u /* hold the last value */
#define AGES_REPLAY_INTERP_TRANSFORM 1u /* TRANSFORM: lerp position/scale, nlerp rotation (shortest arc) */
#define AGES_REPLAY_INTERP_F32       2u /* BYTES whose size is a multiple of 4: lerp as float32 lanes */

typedef struct ages_replay_channel_desc {
    uint32_t name_id;   /* ages_name_id() of the channel name; unique within the class */
    uint32_t kind;      /* AGES_REPLAY_CHANNEL_* */
    uint32_t size;      /* TRANSFORM: 48; BYTES: exact size; VARBYTES: max size */
    uint32_t interp;    /* AGES_REPLAY_INTERP_* */
    uint32_t flags;     /* reserved, 0 */
    uint32_t _pad0;
} ages_replay_channel_desc;
AGES_ASSERT_SIZE(ages_replay_channel_desc, 24);

typedef struct ages_replay_class_desc {
    uint32_t size; uint32_t version;              /* sizeof, AGES_REPLAY_CLASS_DESC_VERSION */
    uint64_t class_key;                           /* stable host key (prefab hash, ghost type hash); unique */
    const char* name;                             /* UTF-8, <= 255 bytes; proxy lookup and tools */
    const ages_replay_channel_desc* channels;     /* copied */
    uint32_t channel_count;                       /* <= AGES_REPLAY_MAX_CHANNELS */
    uint32_t flags;                               /* reserved, 0 */
} ages_replay_class_desc;
#define AGES_REPLAY_CLASS_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_class_desc, 40);

typedef struct ages_replay_kv {
    const char* key;    /* UTF-8, <= 255 bytes */
    const char* value;  /* UTF-8, <= 255 bytes */
} ages_replay_kv;
AGES_ASSERT_SIZE(ages_replay_kv, 16);

/* ======================================================================== */
/* Recorder                                                                  */
/* ======================================================================== */

#define AGES_REPLAY_STORAGE_FILE_OPS    1u /* the host drains append/patch ops and writes them to a file */
#define AGES_REPLAY_STORAGE_MEMORY_RING 2u /* keeps the last ring_seconds in memory; snapshot() writes a file */

#define AGES_REPLAY_RECF_DELTA_KEYFRAMES 1u /* keyframes between FULL ones hold only changed objects */
#define AGES_REPLAY_RECF_CLIENT_RECORDED 2u /* informational, copied into the file flags */
#define AGES_REPLAY_RECF_NO_COMPRESSION  4u /* write DATA/KEYF chunks uncompressed (debugging) */
/* MEMORY_RING recorders always write FULL keyframes (DELTA_KEYFRAMES is ignored), so any
 * retained keyframe can start a snapshot. Every recording starts with keyframe 0 (FULL)
 * at its first frame. */

typedef struct ages_replay_recorder_desc {
    uint32_t size; uint32_t version;   /* sizeof, AGES_REPLAY_RECORDER_DESC_VERSION */
    uint32_t storage;                  /* AGES_REPLAY_STORAGE_* */
    uint32_t flags;                    /* AGES_REPLAY_RECF_* */
    double   keyframe_interval_s;      /* 0 = default 10 s; minimum 0.5 s */
    double   chunk_interval_s;         /* 0 = default 1 s; a DATA chunk is closed this often */
    double   ring_seconds;             /* MEMORY_RING: window kept (>= one keyframe interval).
                                          FILE_OPS: also keep this much in memory for attached
                                          players and snapshot(); 0 = keep nothing */
    uint32_t full_keyframe_every;      /* DELTA_KEYFRAMES: every Nth keyframe is FULL; 0 = default 6 */
    uint32_t tick_rate;                /* host simulation tick rate (Hz), 0 = unknown */
    uint32_t game_protocol;            /* host protocol number; players can refuse mismatches */
    uint32_t max_objects;              /* live object cap, 0 = default 65536, <= AGES_REPLAY_MAX_OBJECTS_HARD */
    uint64_t memory_budget_bytes;      /* 0 = default 256 MiB; frames beyond it fail with OUT_OF_MEMORY */
    uint64_t created_unix_ms;          /* host wall clock (the library has no clock) */
    uint8_t  guid[16];                 /* host-generated replay id */
    const char* friendly_name;         /* UTF-8, <= 127 bytes, may be null */
    const char* game_version;          /* UTF-8, <= 255 bytes, may be null */
    const ages_replay_kv* metadata;    /* copied into HEAD */
    uint32_t metadata_count;           /* <= 256 */
    int32_t  compression_level;        /* zstd level; 0 = default 3; clamped to [1, 19] */
} ages_replay_recorder_desc;
#define AGES_REPLAY_RECORDER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_recorder_desc, 120);

typedef struct ages_replay_spawn {
    uint64_t key;          /* host network id, nonzero, unique among live objects */
    uint64_t parent_key;   /* 0 = none; informational for proxies (attachment) */
    uint32_t class_index;  /* from register_class */
    uint32_t owner;        /* host owner/client id, informational */
} ages_replay_spawn;
AGES_ASSERT_SIZE(ages_replay_spawn, 24);

#define AGES_REPLAY_WRITEF_TELEPORT 1u /* TRANSFORM: do not interpolate into these values */

/* One batch of values for one channel of one class. values.count items; item i goes to
 * slots[i] (a slot returned by spawn for an object of class_index). For VARBYTES,
 * sizes[i] gives item i's length (<= channel size) and values.stride the item pitch. */
typedef struct ages_replay_channel_write {
    const uint32_t* slots;
    const uint32_t* sizes;     /* VARBYTES only, else null */
    ages_cview values;
    uint32_t class_index;
    uint32_t channel_index;    /* index into the class's channel array */
    uint32_t flags;            /* AGES_REPLAY_WRITEF_* */
    uint32_t _pad0;
} ages_replay_channel_write;
AGES_ASSERT_SIZE(ages_replay_channel_write, 56);

#define AGES_REPLAY_EVENTF_KEEP_ON_SEEK 1u /* still delivered (flagged FAST_FORWARD) when a seek skips past it */

typedef struct ages_replay_event {
    uint64_t key;          /* object key, or 0 for a global (frame) event */
    const void* data;      /* copied */
    uint32_t name_id;      /* ages_name_id() of the event name */
    uint32_t size;         /* <= AGES_REPLAY_MAX_EVENT_BYTES */
    uint32_t flags;        /* AGES_REPLAY_EVENTF_* */
    uint32_t _pad0;
} ages_replay_event;
AGES_ASSERT_SIZE(ages_replay_event, 32);

/* A timeline marker (MARK chunk): highlights, kills, round starts. Setting a marker whose
 * name already exists replaces it (in place if it fits, else the old chunk becomes VOID). */
typedef struct ages_replay_marker_desc {
    uint32_t size; uint32_t version;   /* sizeof, AGES_REPLAY_MARKER_DESC_VERSION */
    const char* name;                  /* unique id, UTF-8, <= 255 bytes */
    const char* group;                 /* e.g. "kill", may be null */
    const char* meta;                  /* free text, may be null */
    const void* data;                  /* copied */
    uint64_t data_size;                /* <= AGES_REPLAY_MAX_MARKER_BYTES */
    double   time_start_s;             /* < 0 = the current frame time */
    double   time_end_s;               /* < time_start_s = same as start */
} ages_replay_marker_desc;
#define AGES_REPLAY_MARKER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_marker_desc, 64);

#define AGES_REPLAY_OP_APPEND 1u /* offset == current file end */
#define AGES_REPLAY_OP_PATCH  2u /* overwrite existing bytes (the summary, a replaced marker) */

typedef struct ages_replay_write_op {
    uint64_t offset;
    const void* data;      /* owned by the recorder; valid until the next MAIN call on it */
    uint64_t size;
    uint32_t kind;         /* AGES_REPLAY_OP_* */
    uint32_t _pad0;
} ages_replay_write_op;
AGES_ASSERT_SIZE(ages_replay_write_op, 32);

#define AGES_REPLAY_ENDF_INLINE 1u /* encode and commit inside end_frame; *out_job_count = 0 */

typedef struct ages_replay_recorder_stats {
    uint32_t size; uint32_t version;   /* caller sets size; AGES_REPLAY_RECORDER_STATS_VERSION */
    double   time_s;                   /* last frame time */
    double   duration_s;               /* recorded (FILE_OPS) or retained (MEMORY_RING) length */
    uint64_t file_bytes;               /* bytes produced so far */
    uint64_t pending_op_bytes;         /* not drained yet */
    uint64_t memory_bytes;             /* library memory used by this recorder */
    uint32_t live_objects; uint32_t class_count;
    uint32_t keyframe_count; uint32_t chunk_count;
    uint32_t frame_count; uint32_t _pad0;
} ages_replay_recorder_stats;
#define AGES_REPLAY_RECORDER_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_recorder_stats, 72);

/* ======================================================================== */
/* Player                                                                    */
/* ======================================================================== */

#define AGES_REPLAY_SOURCE_MEMORY   1u /* set_source_memory(): the whole file in host memory */
#define AGES_REPLAY_SOURCE_REQUESTS 2u /* the library asks for byte ranges: get_requests()/provide() */
#define AGES_REPLAY_SOURCE_RECORDER 3u /* reads a live recorder in the same context (kill-cam, instant
                                           replay) from its retained window. MAIN calls on such a player
                                           must not run concurrently with MAIN calls on that recorder.
                                           Destroying the recorder moves the player to PSTATE_FAILED. */

#define AGES_REPLAY_PLAYF_LOOP           1u /* wrap to the start at the end */
#define AGES_REPLAY_PLAYF_NO_INTERP      2u /* sample_channel returns the last applied values */
#define AGES_REPLAY_PLAYF_STRICT_VERSION 4u /* refuse a file whose game_protocol differs (AGES_ERR_VERSION) */

typedef struct ages_replay_player_desc {
    uint32_t size; uint32_t version;   /* sizeof, AGES_REPLAY_PLAYER_DESC_VERSION */
    uint32_t source;                   /* AGES_REPLAY_SOURCE_* */
    uint32_t flags;                    /* AGES_REPLAY_PLAYF_* */
    ages_replay_recorder recorder;     /* SOURCE_RECORDER only */
    uint64_t source_size;              /* SOURCE_REQUESTS: total file size if known, else 0 */
    uint64_t memory_budget_bytes;      /* 0 = default 128 MiB; caps buffered chunks + image */
    double   buffer_ahead_s;           /* SOURCE_REQUESTS: request data this far ahead; 0 = default 5 s */
    double   max_fast_forward_ms;      /* host-clock budget per advance()/seek() call; 0 = unlimited */
    uint32_t max_objects;              /* 0 = default 65536 */
    uint32_t game_protocol;            /* checked when PLAYF_STRICT_VERSION */
} ages_replay_player_desc;
#define AGES_REPLAY_PLAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_player_desc, 64);

#define AGES_REPLAY_MEMF_COPY 1u /* copy the bytes; otherwise the host keeps them alive and unchanged
                                    until destroy_player, the next set_source_memory, or a hot-swap */

typedef struct ages_replay_read_request {
    uint64_t offset;
    uint64_t size;         /* <= AGES_REPLAY_MAX_CHUNK_BYTES + 40 */
    uint32_t id;           /* pass back to provide() */
    uint32_t priority;     /* 0 = needed now (playhead or seek target), higher = read-ahead */
} ages_replay_read_request;
AGES_ASSERT_SIZE(ages_replay_read_request, 24);

/* File-level information; also returned by inspect() without creating a player. */
typedef struct ages_replay_info {
    uint32_t size; uint32_t version;   /* caller sets size; AGES_REPLAY_INFO_VERSION */
    uint32_t format_version; uint32_t codec_version;
    uint32_t file_flags;               /* AGES_REPLAY_FILEF_* */
    uint32_t tick_rate;
    uint32_t game_protocol;
    uint32_t class_count;
    uint32_t keyframe_count;
    uint32_t marker_count;
    uint32_t segment_count;
    uint32_t string_count;             /* HEAD strings: name, game version, metadata pairs */
    double   start_s;                  /* time of keyframe 0 (times are absolute stream times;
                                          a snapshot keeps the original times) */
    double   duration_s;               /* last frame time - start_s */
    double   keyframe_interval_s;
    uint64_t created_unix_ms;
    uint64_t file_size;                /* 0 if unknown */
    uint8_t  guid[16];
    ages_space space;                  /* recorder's conventions */
} ages_replay_info;
#define AGES_REPLAY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_info, 160);

typedef struct ages_replay_class_info {
    uint64_t class_key;
    uint32_t channel_count;
    uint32_t flags;
} ages_replay_class_info;
AGES_ASSERT_SIZE(ages_replay_class_info, 16);

#define AGES_REPLAY_TEXT_HEADER_STRING 1u /* index into HEAD strings (0 name, 1 game version, 2.. kv) */
#define AGES_REPLAY_TEXT_CLASS_NAME    2u
#define AGES_REPLAY_TEXT_MARKER_NAME   3u
#define AGES_REPLAY_TEXT_MARKER_GROUP  4u
#define AGES_REPLAY_TEXT_MARKER_META   5u
#define AGES_REPLAY_TEXT_SEGMENT_NAME  6u

typedef struct ages_replay_marker_info {
    double   time_start_s;
    double   time_end_s;
    uint64_t data_size;
    uint32_t index;        /* for get_text / read_marker_data */
    uint32_t group_id;     /* ages_name_id(group), 0 if none */
} ages_replay_marker_info;
AGES_ASSERT_SIZE(ages_replay_marker_info, 32);

#define AGES_REPLAY_PSTATE_NO_SOURCE    0u
#define AGES_REPLAY_PSTATE_LOADING      1u /* reading summary, header and index */
#define AGES_REPLAY_PSTATE_PLAYING      2u
#define AGES_REPLAY_PSTATE_WAITING_DATA 3u /* starved; playhead holds */
#define AGES_REPLAY_PSTATE_SEEKING      4u /* keyframe load / fast-forward in progress */
#define AGES_REPLAY_PSTATE_ENDED        5u
#define AGES_REPLAY_PSTATE_FAILED       6u /* corrupt or unsupported input; see the log */

#define AGES_REPLAY_PSTATEF_LIVE   1u /* the source is still being written */
#define AGES_REPLAY_PSTATEF_LOOPED 2u /* the last advance wrapped */

typedef struct ages_replay_player_state {
    uint32_t size; uint32_t version;   /* caller sets size; AGES_REPLAY_PLAYER_STATE_VERSION */
    uint32_t state;                    /* AGES_REPLAY_PSTATE_* */
    uint32_t flags;                    /* AGES_REPLAY_PSTATEF_* */
    double   time_s;                   /* playhead (absolute stream time) */
    double   start_s;                  /* earliest reachable time */
    double   duration_s;               /* known length past start_s (grows while live) */
    double   buffered_until_s;         /* data available up to here */
    double   seek_target_s;            /* SEEKING (or NO_SOURCE after a hot-swap): target time */
    uint32_t tick;                     /* tick of the last applied frame, 0xFFFFFFFF = none */
    uint32_t segment_index;
    uint32_t live_objects;
    uint32_t pending_requests;
} ages_replay_player_state;
#define AGES_REPLAY_PLAYER_STATE_VERSION 1u
AGES_ASSERT_SIZE(ages_replay_player_state, 72);

#define AGES_REPLAY_CHANGE_SPAWN   1u
#define AGES_REPLAY_CHANGE_DESPAWN 2u
#define AGES_REPLAY_CHANGE_STATE   3u /* channel_mask says which channels changed */

/* Per advance()/seek(), changes come in this order: DESPAWN, SPAWN, STATE. A seek reports
 * the difference between the old and new object sets (no despawn-all/respawn-all). */
typedef struct ages_replay_change {
    uint64_t key;
    uint64_t parent_key;
    uint32_t kind;          /* AGES_REPLAY_CHANGE_* */
    uint32_t slot;          /* player slot; stable while the object lives; for sample_channel */
    uint32_t class_index;
    uint32_t owner;
    uint32_t channel_mask;  /* STATE: bit c = channel c changed; SPAWN: all written channels */
    uint32_t _pad0;
} ages_replay_change;
AGES_ASSERT_SIZE(ages_replay_change, 40);

#define AGES_REPLAY_EVOUTF_FAST_FORWARD 1u /* delivered while skipping (seek), not in real time */

typedef struct ages_replay_event_out {
    uint64_t key;           /* 0 = global */
    const void* data;       /* valid until the next MAIN call on this player */
    double   time_s;
    uint32_t name_id;
    uint32_t size;
    uint32_t flags;         /* AGES_REPLAY_EVOUTF_* */
    uint32_t slot;          /* object slot, 0xFFFFFFFF for global events */
} ages_replay_event_out;
AGES_ASSERT_SIZE(ages_replay_event_out, 40);

/* ======================================================================== */
/* Function table (desc.api)                                                 */
/* ======================================================================== */

typedef struct ages_replay_api {
    uint32_t size; uint32_t version;   /* sizeof, AGES_REPLAY_API_MINOR */

    /* ---- recorder ------------------------------------------------------- */
    /* MAIN. Copies the desc and strings; records host->space into the header. */
    ages_result (AGES_CALL *create_recorder)(ages_plugin_ctx* ctx, const ages_replay_recorder_desc* desc, ages_replay_recorder* out_rec);
    /* MAIN. Undrained ops are dropped; call finalize + drain_ops first to keep a valid file. */
    ages_result (AGES_CALL *destroy_recorder)(ages_plugin_ctx* ctx, ages_replay_recorder rec);
    /* MAIN. Allowed at any time between frames; the class definition goes into the stream
     * and into every later keyframe. Registering the same class_key twice returns the
     * existing index if the channels match, else AGES_ERR_INVALID_ARG. */
    ages_result (AGES_CALL *register_class)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const ages_replay_class_desc* desc, uint32_t* out_class_index);
    /* MAIN. Opens a frame. time_s must not decrease; ticks are informational. */
    ages_result (AGES_CALL *begin_frame)(ages_plugin_ctx* ctx, ages_replay_recorder rec, double time_s, uint32_t tick);
    /* MAIN, inside a frame. out_slots[i] receives the slot for items[i]. A spawned object's
     * channels start zeroed; write them in the same frame. */
    ages_result (AGES_CALL *spawn)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const ages_replay_spawn* items, uint32_t count, uint32_t* out_slots);
    /* MAIN, inside a frame. Unknown keys are AGES_ERR_NOT_FOUND (nothing applied). */
    ages_result (AGES_CALL *despawn)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const uint64_t* keys, uint32_t count);
    /* RANGE, inside a frame, after this frame's spawn/despawn calls. Concurrent calls must
     * touch disjoint (slot, channel) pairs. Writing a value equal to the image is free. */
    ages_result (AGES_CALL *write_channel)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const ages_replay_channel_write* write);
    /* MAIN, inside a frame. */
    ages_result (AGES_CALL *add_events)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const ages_replay_event* events, uint32_t count);
    /* MAIN. Closes the frame and prepares encoding. The host then runs encode_range over
     * [0, *out_job_count) in any split, on any workers, and calls commit_frame. With
     * AGES_REPLAY_ENDF_INLINE everything happens here. Output bytes do not depend on the split. */
    ages_result (AGES_CALL *end_frame)(ages_plugin_ctx* ctx, ages_replay_recorder rec, uint32_t flags, uint32_t* out_job_count);
    /* RANGE. Disjoint [begin, end) ranges; worker_index < host->worker_count(). */
    ages_result (AGES_CALL *encode_range)(ages_plugin_ctx* ctx, ages_replay_recorder rec, uint32_t begin, uint32_t end, uint32_t worker_index);
    /* MAIN. Appends the frame; closes chunks, writes keyframes and trims the ring as due. */
    ages_result (AGES_CALL *commit_frame)(ages_plugin_ctx* ctx, ages_replay_recorder rec);
    /* MAIN. The next commit writes a keyframe (full if `full` != 0). */
    ages_result (AGES_CALL *request_keyframe)(ages_plugin_ctx* ctx, ages_replay_recorder rec, uint32_t full);
    /* MAIN, inside a frame. Starts a segment (scene change); forces a full keyframe. */
    ages_result (AGES_CALL *begin_segment)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const char* name);
    /* MAIN. Adds or replaces a timeline marker. */
    ages_result (AGES_CALL *set_marker)(ages_plugin_ctx* ctx, ages_replay_recorder rec, const ages_replay_marker_desc* marker);
    /* MAIN. FILE_OPS: hands out pending write ops in order; apply them in order. */
    ages_result (AGES_CALL *drain_ops)(ages_plugin_ctx* ctx, ages_replay_recorder rec, ages_replay_write_op* out_ops, uint32_t capacity, uint32_t* out_count);
    /* MAIN. Flushes, writes the index, clears the LIVE flag. No frames afterwards. */
    ages_result (AGES_CALL *finalize)(ages_plugin_ctx* ctx, ages_replay_recorder rec);
    /* MAIN. Writes a standalone finalized file of [from_s, to_s] (clamped to what is held;
     * starts at the last keyframe <= from_s). Works for both storage kinds. */
    ages_result (AGES_CALL *snapshot)(ages_plugin_ctx* ctx, ages_replay_recorder rec, double from_s, double to_s, const ages_writer* out);
    /* READ. */
    ages_result (AGES_CALL *get_recorder_stats)(ages_plugin_ctx* ctx, ages_replay_recorder rec, ages_replay_recorder_stats* out);

    /* ---- files (stateless) ---------------------------------------------- */
    /* READ. Validates summary + HEAD (+ index if finalized) of a whole file in memory. */
    ages_result (AGES_CALL *inspect)(ages_plugin_ctx* ctx, const void* data, uint64_t size, ages_replay_info* out);
    /* READ. Rebuilds a finalized file from a LIVE/crashed one: drops the torn tail, writes
     * an index. Returns AGES_ERR_CORRUPT_DATA only if not even HEAD survives. */
    ages_result (AGES_CALL *recover)(ages_plugin_ctx* ctx, const void* data, uint64_t size, const ages_writer* out);

    /* ---- player --------------------------------------------------------- */
    /* MAIN. */
    ages_result (AGES_CALL *create_player)(ages_plugin_ctx* ctx, const ages_replay_player_desc* desc, ages_replay_player* out_player);
    /* MAIN. */
    ages_result (AGES_CALL *destroy_player)(ages_plugin_ctx* ctx, ages_replay_player player);
    /* MAIN. SOURCE_MEMORY. After a hot-swap, a player whose bytes were not copied is in
     * PSTATE_NO_SOURCE with seek_target_s = its old playhead; calling this again resumes
     * there with slots kept (no spawn/despawn changes for objects that still exist). */
    ages_result (AGES_CALL *set_source_memory)(ages_plugin_ctx* ctx, ages_replay_player player, const void* data, uint64_t size, uint32_t flags);
    /* MAIN. SOURCE_REQUESTS: byte ranges the player wants. Requests stay listed until provided. */
    ages_result (AGES_CALL *get_requests)(ages_plugin_ctx* ctx, ages_replay_player player, ages_replay_read_request* out, uint32_t capacity, uint32_t* out_count);
    /* MAIN. Copies the bytes. size < requested means end of file (short read). */
    ages_result (AGES_CALL *provide)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t request_id, const void* data, uint64_t size);
    /* READ. AGES_REPLAY_PENDING while LOADING. */
    ages_result (AGES_CALL *get_info)(ages_plugin_ctx* ctx, ages_replay_player player, ages_replay_info* out);
    /* READ. Classes seen so far (grows during playback). */
    ages_result (AGES_CALL *get_class)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t class_index, ages_replay_class_info* out, ages_replay_channel_desc* out_channels, uint32_t channel_capacity);
    /* READ. Writes a NUL-terminated string; *out_len excludes the NUL (BUFFER_TOO_SMALL rule). */
    ages_result (AGES_CALL *get_text)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t what, uint32_t index, char* buf, uint32_t capacity, uint32_t* out_len);
    /* READ. Keyframe times in order (for scrub-bar ticks). */
    ages_result (AGES_CALL *get_keyframe_times)(ages_plugin_ctx* ctx, ages_replay_player player, double* out_times, uint32_t capacity, uint32_t* out_count);
    /* READ. group == null lists all markers; otherwise only that group. */
    ages_result (AGES_CALL *get_markers)(ages_plugin_ctx* ctx, ages_replay_player player, const char* group, ages_replay_marker_info* out, uint32_t capacity, uint32_t* out_count);
    /* MAIN. May return AGES_REPLAY_PENDING (SOURCE_REQUESTS) until the bytes arrive. */
    ages_result (AGES_CALL *read_marker_data)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t marker_index, void* out, uint64_t capacity, uint64_t* out_size);
    /* MAIN. Moves the playhead by dt_s (>= 0; the host scales for speed; 0 = paused) and
     * applies every frame up to it. AGES_REPLAY_PENDING if starved, AGES_REPLAY_ENDED at the end. */
    ages_result (AGES_CALL *advance)(ages_plugin_ctx* ctx, ages_replay_player player, double dt_s);
    /* MAIN. Loads the last keyframe <= time_s and fast-forwards to it. Returns
     * AGES_REPLAY_PENDING while data is missing or the fast-forward budget ran out; keep
     * calling advance(0) until it returns AGES_OK. Clamped to [start, duration - 0.01 s]. */
    ages_result (AGES_CALL *seek)(ages_plugin_ctx* ctx, ages_replay_player player, double time_s);
    /* MAIN. Live sources: seek to the newest keyframe and fast-forward to the newest data. */
    ages_result (AGES_CALL *jump_to_live)(ages_plugin_ctx* ctx, ages_replay_player player);
    /* READ. */
    ages_result (AGES_CALL *get_state)(ages_plugin_ctx* ctx, ages_replay_player player, ages_replay_player_state* out);
    /* READ. Changes produced by the last advance()/seek(). */
    ages_result (AGES_CALL *get_changes)(ages_plugin_ctx* ctx, ages_replay_player player, ages_replay_change* out, uint32_t capacity, uint32_t* out_count);
    /* READ. Events produced by the last advance()/seek(), in stream order. */
    ages_result (AGES_CALL *get_events)(ages_plugin_ctx* ctx, ages_replay_player player, ages_replay_event_out* out, uint32_t capacity, uint32_t* out_count);
    /* READ (RANGE-safe: split slots across jobs). TRANSFORM and BYTES channels, interpolated
     * at the playhead per the channel's interp mode. out->count >= count, out->stride >= value size.
     * `out` is a pointer so Burst jobs can call it (ARCHITECTURE section 4: no RANGE struct over 8 bytes by value). */
    ages_result (AGES_CALL *sample_channel)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t class_index, uint32_t channel_index, const uint32_t* slots, uint32_t count, const ages_view* out);
    /* READ. VARBYTES (or any channel): the last applied value of one object. */
    ages_result (AGES_CALL *read_value)(ages_plugin_ctx* ctx, ages_replay_player player, uint32_t slot, uint32_t channel_index, void* out, uint32_t capacity, uint32_t* out_size);
    /* READ. AGES_ERR_NOT_FOUND if the key is not live at the playhead. */
    ages_result (AGES_CALL *find_slot)(ages_plugin_ctx* ctx, ages_replay_player player, uint64_t key, uint32_t* out_slot);
} ages_replay_api;
AGES_ASSERT_SIZE(ages_replay_api, 8 + 40 * 8);

AGES_END_C

#endif /* AGES_REPLAY_H */
