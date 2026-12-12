/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_replay_format.h - on-disk layout of an AGES replay file (format version 1).
 *
 * AGES's own declarations (not copied from Unreal Engine). The container's *design*
 * (append-only typed chunks with time ranges, a summary rewritten in place, checkpoint
 * chunks that point at the next stream chunk, cleared chunks that readers skip) follows
 * the UE 5.9 local-file replay streamer; the code that implements it lives in
 * native/systems/replay/epic/ under the Unreal Engine EULA. Spec: docs/systems/replay/DESIGN.md §4.
 *
 * Every multi-byte value is little-endian. Nothing in a file is trusted: readers
 * bounds-check every size, count, offset and index against the limits below and the
 * actual buffer, and fail with AGES_ERR_CORRUPT_DATA. Layout rule: ages_abi.h.
 *
 * File = ages_replay_file_summary (256 bytes at offset 0)
 *      + chunks, each = ages_replay_chunk_header (40 bytes) + payload (disk_size bytes)
 *        + zero padding to the next multiple of 8. The first chunk starts at offset 256.
 */
#ifndef AGES_REPLAY_FORMAT_H
#define AGES_REPLAY_FORMAT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_REPLAY_FILE_MAGIC     0x50524741u /* "AGRP" */
#define AGES_REPLAY_FORMAT_VERSION 1u          /* file format; separate from API and state schema */
#define AGES_REPLAY_CODEC_VERSION  1u          /* record/channel codec inside DATA and KEYF payloads */

/* ---- limits every reader enforces (untrusted input) ------------------------ */
#define AGES_REPLAY_MAX_CHUNK_BYTES    (64u << 20) /* disk_size and mem_size, per chunk */
#define AGES_REPLAY_MAX_ZSTD_RATIO     64u         /* mem_size <= 64 * disk_size for zstd chunks */
#define AGES_REPLAY_MAX_CHUNKS         (1u << 22)
#define AGES_REPLAY_MAX_CLASSES        65535u
#define AGES_REPLAY_MAX_CHANNELS       32u         /* per class; a state record's mask fits in 32 bits */
#define AGES_REPLAY_MAX_FIXED_BYTES    4096u       /* TRANSFORM / BYTES channel value */
#define AGES_REPLAY_MAX_VAR_BYTES      65536u      /* VARBYTES channel value */
#define AGES_REPLAY_MAX_EVENT_BYTES    65536u      /* in-stream object event payload */
#define AGES_REPLAY_MAX_MARKER_BYTES   (1u << 20)  /* timeline marker payload */
#define AGES_REPLAY_MAX_STRING_BYTES   255u        /* any string, excluding the NUL */
#define AGES_REPLAY_MAX_STRINGS        1024u       /* strings in HEAD (2 + 2 * metadata pairs) */
#define AGES_REPLAY_MAX_OBJECTS_HARD   (1u << 22)  /* live objects; recorder/player caps may be lower */
#define AGES_REPLAY_MAX_SEGMENTS       4096u
#define AGES_REPLAY_MAX_RECORDS        (1u << 24)  /* records in one frame */

/* ---- summary (offset 0, fixed size, rewritten in place) --------------------- */
#define AGES_REPLAY_FILEF_LIVE            1u  /* still being written (or the writer died) */
#define AGES_REPLAY_FILEF_FINALIZED       2u  /* index_offset is valid */
#define AGES_REPLAY_FILEF_DELTA_KEYFRAMES 4u
#define AGES_REPLAY_FILEF_CLIENT_RECORDED 8u
#define AGES_REPLAY_FILEF_ENCRYPTED       16u /* reserved: version-1 readers reject it */

typedef struct ages_replay_file_summary {
    uint32_t magic;               /* AGES_REPLAY_FILE_MAGIC */
    uint32_t format_version;      /* AGES_REPLAY_FORMAT_VERSION; a reader rejects newer versions */
    uint32_t summary_size;        /* 256 */
    uint32_t flags;               /* AGES_REPLAY_FILEF_* */
    uint64_t duration_us;         /* recorded length so far */
    uint64_t stream_bytes;        /* total uncompressed DATA payload bytes */
    uint64_t index_offset;        /* offset of the INDX chunk header; 0 until finalized */
    uint64_t created_unix_ms;     /* host wall clock at start (the library has no clock) */
    uint32_t game_protocol;       /* host protocol number (see recorder desc) */
    uint32_t chunk_count;         /* chunks written so far, including VOID */
    uint8_t  guid[16];            /* host-generated */
    char     friendly_name[128];  /* UTF-8, NUL-padded; fixed size so a rename is an in-place patch */
    uint32_t crc32;               /* IEEE CRC-32 over bytes [0, 200) */
    uint32_t _reserved[13];       /* zero */
} ages_replay_file_summary;
AGES_ASSERT_SIZE(ages_replay_file_summary, 256);

/* ---- chunks ----------------------------------------------------------------- */
#define AGES_REPLAY_CHUNK_HEAD AGES_FOURCC('H', 'E', 'A', 'D') /* replay header; exactly one, first chunk */
#define AGES_REPLAY_CHUNK_DATA AGES_FOURCC('D', 'A', 'T', 'A') /* stream frames for [time_start, time_end) */
#define AGES_REPLAY_CHUNK_KEYF AGES_FOURCC('K', 'E', 'Y', 'F') /* keyframe (checkpoint) at time_start */
#define AGES_REPLAY_CHUNK_MARK AGES_FOURCC('M', 'A', 'R', 'K') /* timeline marker (named/grouped event) */
#define AGES_REPLAY_CHUNK_INDX AGES_FOURCC('I', 'N', 'D', 'X') /* seek index; last chunk of a finalized file */
#define AGES_REPLAY_CHUNK_VOID AGES_FOURCC('V', 'O', 'I', 'D') /* cleared chunk (replaced marker); skipped */

#define AGES_REPLAY_CHUNKF_ZSTD 1u /* payload is one zstd frame whose content size == mem_size.
                                     KEYF exception: the 32-byte prefix is stored raw first and
                                     only the rest is one zstd frame (mem_size counts both) */

typedef struct ages_replay_chunk_header {
    uint32_t type;           /* AGES_REPLAY_CHUNK_*; unknown types are skipped */
    uint32_t flags;          /* AGES_REPLAY_CHUNKF_* */
    uint32_t disk_size;      /* payload bytes that follow this header (before padding) */
    uint32_t mem_size;       /* payload bytes after decompression (== disk_size when not compressed) */
    uint64_t time_start_us;
    uint64_t time_end_us;    /* >= time_start_us; DATA ranges of one file never overlap */
    uint32_t seq;            /* chunk ordinal: 0 for HEAD, then +1 per chunk, VOID included */
    uint32_t crc32;          /* IEEE CRC-32 over the on-disk payload */
} ages_replay_chunk_header;
AGES_ASSERT_SIZE(ages_replay_chunk_header, 40);

/* HEAD payload (never compressed): this fixed part, then string_count strings, each a
 * LEB128 length (<= AGES_REPLAY_MAX_STRING_BYTES) followed by UTF-8 bytes without NUL.
 * strings[0] = friendly name, strings[1] = game version, then metadata key/value pairs. */
typedef struct ages_replay_head_fixed {
    uint32_t codec_version;        /* AGES_REPLAY_CODEC_VERSION */
    uint32_t flags;                /* copy of the summary flags at start (LIVE cleared) */
    uint32_t tick_rate;            /* host tick rate, 0 = unknown */
    uint32_t game_protocol;
    double   keyframe_interval_s;
    double   chunk_interval_s;
    uint64_t created_unix_ms;
    ages_space space;              /* the recorder's conventions; values are in this space */
    uint32_t string_count;
    uint32_t _pad0;
} ages_replay_head_fixed;
AGES_ASSERT_SIZE(ages_replay_head_fixed, 104);

/* KEYF payload: this prefix, always stored uncompressed (so seeking can read keyframe kinds
 * and chains without decompressing), then the keyframe image (DESIGN §4.5), which is the
 * zstd-compressed part when the chunk has AGES_REPLAY_CHUNKF_ZSTD. */
#define AGES_REPLAY_KEYF_FULL  1u
#define AGES_REPLAY_KEYF_DELTA 2u /* objects changed since the previous keyframe + despawned list */
typedef struct ages_replay_keyframe_prefix {
    uint32_t keyframe_index;  /* 0, 1, 2 ... in file order */
    uint32_t kind;            /* AGES_REPLAY_KEYF_* */
    uint32_t base_full_index; /* DELTA: index of the FULL keyframe this chain starts from; FULL: own index */
    uint32_t data_chunk_seq;  /* seq of the first DATA chunk that follows this keyframe */
    uint64_t time_us;
    uint64_t stream_offset;   /* uncompressed stream byte offset where that DATA chunk starts */
} ages_replay_keyframe_prefix;
AGES_ASSERT_SIZE(ages_replay_keyframe_prefix, 32);

/* MARK payload (after decompression): prefix, name, group, meta (UTF-8, lengths below,
 * each <= AGES_REPLAY_MAX_STRING_BYTES), then data_size payload bytes. */
typedef struct ages_replay_marker_prefix {
    uint32_t name_len;
    uint32_t group_len;
    uint32_t meta_len;
    uint32_t _pad0;
    uint64_t time_start_us;
    uint64_t time_end_us;
    uint64_t data_size;       /* <= AGES_REPLAY_MAX_MARKER_BYTES */
} ages_replay_marker_prefix;
AGES_ASSERT_SIZE(ages_replay_marker_prefix, 40);

/* INDX payload (never compressed): u32 entry_count, u32 segment_count, entry_count entries
 * (one per non-VOID chunk except INDX itself, in file order), then segment_count segments,
 * each u64 time_us + LEB128 length + UTF-8 name. */
typedef struct ages_replay_index_entry {
    uint32_t type;
    uint32_t seq;
    uint64_t offset;          /* offset of the chunk header */
    uint64_t time_start_us;
    uint64_t time_end_us;
} ages_replay_index_entry;
AGES_ASSERT_SIZE(ages_replay_index_entry, 32);

/* ---- stream (DATA payload after decompression) ------------------------------ *
 * A sequence of frames. Each frame = ages_replay_frame_header + frame_size - 20 bytes of
 * records (frame_size counts everything after the frame_size field itself, so a reader
 * can skip a frame in O(1)). Frame times are non-decreasing across the whole stream.
 * Each record = u8 kind + LEB128 payload length + payload; unknown kinds are skipped. */
typedef struct ages_replay_frame_header {
    uint32_t frame_size;
    uint32_t segment_index;
    uint64_t time_us;
    uint32_t tick;            /* host tick, 0xFFFFFFFF = none */
    uint32_t record_count;    /* <= AGES_REPLAY_MAX_RECORDS */
} ages_replay_frame_header;
AGES_ASSERT_SIZE(ages_replay_frame_header, 24);

#define AGES_REPLAY_REC_CLASS      1 /* class definition; class index = order of definition */
#define AGES_REPLAY_REC_SPAWN      2
#define AGES_REPLAY_REC_DESPAWN    3
#define AGES_REPLAY_REC_STATE      4 /* oid, channel mask, encoded values */
#define AGES_REPLAY_REC_EVENT      5 /* in-stream object event */
#define AGES_REPLAY_REC_SEGMENT    6 /* scene/segment change */
#define AGES_REPLAY_REC_FRAME_META 7 /* game-defined frame data (key id + bytes) */

/* Channel value encodings inside STATE records and keyframes. */
#define AGES_REPLAY_ENC_RAW     0 /* the full value */
#define AGES_REPLAY_ENC_XOR_RLE 1 /* XOR with the previous value, then (zero run, literal run) pairs */

AGES_END_C

#endif /* AGES_REPLAY_FORMAT_H */
