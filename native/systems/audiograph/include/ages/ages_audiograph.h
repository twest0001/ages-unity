/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_audiograph.h - procedural audio graphs: a block-based, sample-accurate
 * DSP graph runtime and its node library. Public C API of the "audiograph"
 * system library (docs/systems/audiograph/DESIGN.md).
 *
 * A graph is a compiled, pointer-free blob (format below): typed inputs and
 * outputs, nodes ("ops" from the library's catalogue), bindings, literals.
 * An instance is one playing voice of a graph. It renders audio in fixed
 * internal blocks, carries any surplus frames to the next call, fires trigger
 * outputs as events, and finishes when its FINISHED output fires.
 *
 * Engine-neutral. Audio is 32-bit float, interleaved on output. Time is in
 * seconds (TIME values are double), frames are counted at the instance's sample
 * rate, angles are radians. Graph values are audio units (Hz, dB, semitones,
 * seconds); no world position or axis ever enters a graph. The one helper that
 * reads ages_space is listener_relative().
 *
 * Threading. Audio is rendered on a real-time thread while the host's control
 * thread keeps working, so this system extends ARCHITECTURE section 4:
 *   MAIN         the host's control thread. Never concurrent with another MAIN,
 *                MAIN-FENCED or READ call. MAY run while AUDIO calls are in
 *                flight: every MAIN function here is safe against concurrent
 *                rendering of any instance.
 *   MAIN-FENCED  as MAIN, and no AUDIO call that renders the named instance (or,
 *                for whole-context calls, any instance) may be in flight. The
 *                plugin's state_save and state_load are MAIN-FENCED for the
 *                whole context: a hot swap needs the binding's audio fence.
 *   READ         concurrent with READ and AUDIO calls.
 *   AUDIO        a RANGE entry for real-time threads: no allocation, no lock,
 *                no system call and no host callback (not even log or profile
 *                hooks). Job-safe over disjoint item ranges; one instance must
 *                never appear in two items that are rendered at the same time.
 * Commands to instances go through a lock-free single-producer queue per
 * instance (instance_post), so the control thread never blocks the audio thread.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch functions apply every valid entry, skip the others, and return the first
 * error.
 */
#ifndef AGES_AUDIOGRAPH_H
#define AGES_AUDIOGRAPH_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_AG_API_MAJOR 1u
#define AGES_AG_API_MINOR 0u
#define AGES_AG_STATE_SCHEMA 1u

/* ---- limits (also answered by desc->query) --------------------------------- */
#define AGES_AG_MAX_GRAPHS 4096u           /* registered graph ids */
#define AGES_AG_MAX_BUFFERS 16384u         /* registered PCM buffers */
#define AGES_AG_MAX_INSTANCES 4096u        /* live instances per context */
#define AGES_AG_MAX_NODES 65535u           /* per graph */
#define AGES_AG_MAX_GRAPH_VERTICES 1024u   /* graph inputs, and graph outputs, each */
#define AGES_AG_MAX_CHANNELS 8u            /* graph output and render output channels */
#define AGES_AG_MIN_BLOCK_FRAMES 4u
#define AGES_AG_MAX_BLOCK_FRAMES 16384u
#define AGES_AG_BLOCK_ALIGN 4u             /* block_frames is a multiple of this */
#define AGES_AG_MIN_SAMPLE_RATE 8000u
#define AGES_AG_MAX_SAMPLE_RATE 384000u
#define AGES_AG_MAX_TRIGGERS_PER_SLOT 64u  /* pending trigger frames one trigger value holds */
#define AGES_AG_MAX_PROBES 8u              /* probe slots per instance */
#define AGES_AG_MAX_ARRAY 4096u            /* elements of one array value */
#define AGES_AG_DEFAULT_COMMANDS 256u      /* instance command queue when the desc says 0 */
#define AGES_AG_DEFAULT_BLOCK_RATE 100.0f  /* blocks per second when block_frames is 0 */

#define AGES_AG_NONE 0xFFFFFFFFu           /* "no index" */

AGES_DEFINE_HANDLE(ages_ag_instance);

/* ---- value types ------------------------------------------------------------ *
 * A value is carried as 64 bits ("bits") plus its type:
 *   FLOAT   float bit pattern in the low 32 bits      AUDIO   no literal (silence)
 *   INT32   int32 bit pattern in the low 32 bits      TRIGGER 1 = fire at the first frame
 *   BOOL    0 or 1                                     TIME    IEEE double, seconds
 *   ENUM    int32 value of enum `enum_id`              BUFFER  a registered buffer id (0 = none)
 *   STRING  byte offset into the graph's string table (constructor-only, never posted)
 * ARRAY | element type (FLOAT, INT32, BOOL, TIME, ENUM, BUFFER) is an array value;
 * in a literal, `count` is its length and `bits` the byte offset of its elements
 * in the literal data (4-byte elements, 8-byte for TIME and BUFFER). */
#define AGES_AG_TYPE_NONE    0
#define AGES_AG_TYPE_AUDIO   1
#define AGES_AG_TYPE_TRIGGER 2
#define AGES_AG_TYPE_FLOAT   3
#define AGES_AG_TYPE_INT32   4
#define AGES_AG_TYPE_BOOL    5
#define AGES_AG_TYPE_TIME    6
#define AGES_AG_TYPE_ENUM    7
#define AGES_AG_TYPE_BUFFER  8
#define AGES_AG_TYPE_STRING  9
#define AGES_AG_TYPE_ARRAY   0x100

/* Channel layouts of a graph's audio outputs. Channel order is the WAVE order:
 * FL, FR, FC, LFE, BL, BR, SL, SR (QUAD = FL, FR, BL, BR). Rendering converts to
 * the item's out_channels with the same order (1 = mono, 2 = stereo, 4 = quad,
 * 6 = 5.1, 8 = 7.1; other counts take the first channels). */
#define AGES_AG_LAYOUT_NONE        0 /* no audio output (control-only graph) */
#define AGES_AG_LAYOUT_MONO        1
#define AGES_AG_LAYOUT_STEREO      2
#define AGES_AG_LAYOUT_QUAD        3
#define AGES_AG_LAYOUT_SURROUND_51 4
#define AGES_AG_LAYOUT_SURROUND_71 5

/* Vertex roles: what the host or the runtime does with a graph input or output. */
#define AGES_AG_ROLE_NONE      0
#define AGES_AG_ROLE_PLAY      1  /* input, TRIGGER: fired at frame 0 of the first block */
#define AGES_AG_ROLE_FINISHED  2  /* output, TRIGGER: the instance finishes at its first frame */
#define AGES_AG_ROLE_AZIMUTH   3  /* input, FLOAT: degrees, 0 right, 90 front (listener_relative) */
#define AGES_AG_ROLE_ELEVATION 4  /* input, FLOAT: degrees, +90 straight up */
#define AGES_AG_ROLE_DISTANCE  5  /* input, FLOAT: metres from the listener */
#define AGES_AG_ROLE_CHANNEL0  16 /* output, AUDIO: channel n of the layout is ROLE_CHANNEL0 + n */

/* Vertex flags. */
#define AGES_AG_VERTEX_CONSTRUCTOR 1u /* read once when the instance (or op) is created */
#define AGES_AG_VERTEX_PRIVATE     2u /* graph input the host may not post to */
#define AGES_AG_VERTEX_WATCH       4u /* graph output: emit VALUE events when it changes */
#define AGES_AG_VERTEX_ADVANCED    8u /* catalogue hint: hide behind "advanced" in editors */

#define AGES_AG_SIDE_INPUT  0
#define AGES_AG_SIDE_OUTPUT 1

/* ---- graph blob ------------------------------------------------------------- *
 * Little-endian. In order, each section starting on an 8-byte boundary (zero
 * padding between sections), with no other gaps:
 *   ages_ag_graph_header,
 *   ages_ag_node_def[node_count],
 *   ages_ag_binding_def[binding_count],
 *   ages_ag_input_def[input_count],
 *   ages_ag_output_def[output_count],
 *   ages_ag_literal_def[literal_count],
 *   literal data (literal_bytes, padded to 8),
 *   ages_ag_order_def[order_count],
 *   ages_ag_variable_def[variable_count],
 *   strings (string_bytes: NUL-terminated UTF-8; offset 0 is the empty string).
 * content_hash is FNV-1a 64 over bytes [header_size, total_size).
 * graph_register validates every field, index and offset (the blob is untrusted).
 *
 * Rules: node i's inputs are bindings [binding_begin, binding_begin + binding_count),
 * one per input of its op in catalogue order; an older op_version may have fewer
 * (the rest take the op defaults). Edges and order edges must form no cycle.
 * Subgraphs, presets and pages are resolved by the compiler: the blob is flat. */
#define AGES_AG_GRAPH_MAGIC AGES_FOURCC('A', 'A', 'G', 'R')
#define AGES_AG_GRAPH_VERSION 1u

typedef struct ages_ag_graph_header {
    uint32_t magic;          /* AGES_AG_GRAPH_MAGIC */
    uint32_t version;        /* AGES_AG_GRAPH_VERSION */
    uint32_t header_size;    /* sizeof(ages_ag_graph_header) */
    uint32_t total_size;     /* bytes of the whole blob */
    uint64_t content_hash;
    uint32_t node_count;
    uint32_t binding_count;
    uint32_t input_count;
    uint32_t output_count;
    uint32_t literal_count;
    uint32_t literal_bytes;
    uint32_t order_count;
    uint32_t variable_count;
    uint32_t string_bytes;
    uint32_t layout;         /* AGES_AG_LAYOUT_* */
    uint32_t channels;       /* audio outputs with ROLE_CHANNEL0.. (matches layout) */
    uint32_t flags;          /* 0 */
} ages_ag_graph_header;
AGES_ASSERT_SIZE(ages_ag_graph_header, 72);

typedef struct ages_ag_node_def {
    uint64_t uid;            /* stable editor id (survives edits); nonzero, unique in the graph */
    uint32_t op_kind;        /* ages_name_id of the op name, e.g. "ages.osc.sine" */
    uint32_t op_version;     /* the op interface version the compiler saw */
    uint32_t binding_begin;
    uint32_t binding_count;
    uint32_t config_literal; /* op-specific config (e.g. a variable index) or AGES_AG_NONE */
    uint32_t name_str;       /* debug name, string table offset */
} ages_ag_node_def;
AGES_ASSERT_SIZE(ages_ag_node_def, 32);

#define AGES_AG_BIND_DEFAULT 0 /* the op's default value for this input */
#define AGES_AG_BIND_EDGE    1 /* a = source node index, b = its output index */
#define AGES_AG_BIND_LITERAL 2 /* a = literal index */
#define AGES_AG_BIND_INPUT   3 /* a = graph input index */

typedef struct ages_ag_binding_def {
    int32_t  kind;           /* AGES_AG_BIND_* */
    uint32_t a;
    uint32_t b;
    uint32_t _pad0;
} ages_ag_binding_def;
AGES_ASSERT_SIZE(ages_ag_binding_def, 16);

typedef struct ages_ag_input_def {
    uint32_t name_id;         /* ages_name_id(name) */
    uint32_t name_str;
    int32_t  type;            /* AGES_AG_TYPE_* (no AUDIO graph inputs in version 1) */
    uint32_t enum_id;         /* ENUM only */
    uint32_t role;            /* AGES_AG_ROLE_* */
    uint32_t flags;           /* AGES_AG_VERTEX_CONSTRUCTOR, PRIVATE */
    uint32_t default_literal; /* literal index, or AGES_AG_NONE for the type's zero */
    uint32_t array_capacity;  /* ARRAY types: elements reserved per instance */
} ages_ag_input_def;
AGES_ASSERT_SIZE(ages_ag_input_def, 32);

typedef struct ages_ag_output_def {
    uint32_t name_id;
    uint32_t name_str;
    int32_t  type;
    uint32_t role;            /* AGES_AG_ROLE_FINISHED, ROLE_CHANNEL0 + n, or NONE */
    uint32_t flags;           /* AGES_AG_VERTEX_WATCH */
    uint32_t _pad0;
    ages_ag_binding_def source; /* EDGE, LITERAL or INPUT */
} ages_ag_output_def;
AGES_ASSERT_SIZE(ages_ag_output_def, 40);

typedef struct ages_ag_literal_def {
    int32_t  type;            /* AGES_AG_TYPE_* (with ARRAY for arrays) */
    uint32_t count;           /* 1 for scalars, the length for arrays */
    uint64_t bits;            /* the value, or the byte offset of array elements */
} ages_ag_literal_def;
AGES_ASSERT_SIZE(ages_ag_literal_def, 16);

/* Extra execution order (variable writes before reads), node indices. */
typedef struct ages_ag_order_def {
    uint32_t before;
    uint32_t after;
} ages_ag_order_def;
AGES_ASSERT_SIZE(ages_ag_order_def, 8);

typedef struct ages_ag_variable_def {
    int32_t  type;
    uint32_t enum_id;
    uint32_t default_literal; /* literal index or AGES_AG_NONE */
    uint32_t array_capacity;
} ages_ag_variable_def;
AGES_ASSERT_SIZE(ages_ag_variable_def, 16);

/* ---- registration ------------------------------------------------------------ */
#define AGES_AG_REGISTER_RETAIN      1u /* zero-copy: the host keeps the bytes alive and unchanged until unregister */
#define AGES_AG_REGISTER_LIVE_UPDATE 2u /* replacing an id with live instances migrates them (see graph_register) */

/* PCM formats of a registered buffer (interleaved). */
#define AGES_AG_PCM_F32 1
#define AGES_AG_PCM_S16 2

typedef struct ages_ag_cue {
    uint64_t frame;           /* start frame */
    uint64_t length;          /* frames; 0 for a point cue */
    uint32_t id;
    uint32_t label_name_id;   /* ages_name_id of the label, 0 if none */
} ages_ag_cue;
AGES_ASSERT_SIZE(ages_ag_cue, 24);

typedef struct ages_ag_buffer_desc {
    uint32_t size; uint32_t version; /* AGES_AG_BUFFER_DESC_VERSION */
    const void* frames;              /* frame_count * channels samples in `format` */
    uint64_t frame_count;
    uint32_t channels;               /* 1..AGES_AG_MAX_CHANNELS */
    uint32_t sample_rate;            /* Hz; players resample to the instance rate */
    int32_t  format;                 /* AGES_AG_PCM_* */
    uint32_t flags;                  /* AGES_AG_REGISTER_RETAIN */
    const ages_ag_cue* cues;         /* copied; may be null */
    uint32_t cue_count;
    uint32_t _pad0;
} ages_ag_buffer_desc;
#define AGES_AG_BUFFER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_buffer_desc, 56);

/* ---- queries ------------------------------------------------------------------ */
#define AGES_AG_GRAPH_ONE_SHOT 1u /* graph_info.flags: has a FINISHED output */

typedef struct ages_ag_graph_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_AG_GRAPH_INFO_VERSION */
    uint64_t graph_id;
    uint64_t content_hash;
    uint32_t input_count;
    uint32_t output_count;
    uint32_t node_count;
    uint32_t channels;
    uint32_t layout;
    uint32_t flags;                  /* AGES_AG_GRAPH_* */
    uint32_t instance_count;         /* live instances using this graph */
    uint32_t _pad0;
} ages_ag_graph_info;
#define AGES_AG_GRAPH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_graph_info, 56);

/* One graph input or output. `name` points into the registered graph and is
 * valid until it is unregistered or replaced. */
typedef struct ages_ag_vertex_info {
    const char* name;
    uint32_t name_id;
    int32_t  type;
    uint32_t enum_id;
    uint32_t role;
    uint32_t flags;
    uint32_t array_capacity;
    uint64_t default_bits;
} ages_ag_vertex_info;
AGES_ASSERT_SIZE(ages_ag_vertex_info, 40);

/* The op catalogue: the library is the single source of truth for every op an
 * editor may place. Strings are static and live as long as the image (refetch
 * after a hot swap). */
#define AGES_AG_OP_DEPRECATED 1u /* still loads; editors should not offer it */
#define AGES_AG_OP_SOURCE     2u /* may run with no inputs connected (generators) */

typedef struct ages_ag_op_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_AG_OP_INFO_VERSION */
    uint32_t kind_id;                /* ages_name_id(name) */
    uint32_t op_version;             /* interface version: inputs are only ever appended */
    uint32_t input_count;
    uint32_t output_count;
    uint32_t flags;                  /* AGES_AG_OP_* */
    uint32_t _pad0;
    const char* name;                /* "ages.filter.biquad.audio" */
    const char* base_name;           /* "ages.filter.biquad" (variants share it) */
    const char* variant;             /* "audio", "float", "stereo.4", or "" */
    const char* display_name;
    const char* category;            /* "Filters", "Generators", ... */
    const char* description;
} ages_ag_op_info;
#define AGES_AG_OP_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_op_info, 80);

typedef struct ages_ag_op_vertex_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_AG_OP_VERTEX_INFO_VERSION */
    uint32_t name_id;
    int32_t  type;
    uint32_t enum_id;
    uint32_t flags;                  /* AGES_AG_VERTEX_CONSTRUCTOR, ADVANCED */
    uint64_t default_bits;
    const char* name;
    const char* display_name;
    const char* description;
} ages_ag_op_vertex_info;
#define AGES_AG_OP_VERTEX_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_op_vertex_info, 56);

typedef struct ages_ag_enum_entry {
    int32_t  value;
    uint32_t name_id;
    const char* name;
    const char* display_name;
} ages_ag_enum_entry;
AGES_ASSERT_SIZE(ages_ag_enum_entry, 24);

/* ---- instances ------------------------------------------------------------- */
#define AGES_AG_INSTANCE_PLAY 1u /* fire the ROLE_PLAY input at frame 0 of the first block */

typedef struct ages_ag_instance_desc {
    uint32_t size; uint32_t version; /* AGES_AG_INSTANCE_DESC_VERSION */
    uint64_t graph_id;
    uint64_t user;                   /* echoed by instance_info */
    uint64_t seed;                   /* PRNG seed for ops with seed -1; 0 = derived from the handle id */
    uint32_t sample_rate;            /* Hz, AGES_AG_MIN_SAMPLE_RATE..MAX */
    uint32_t block_frames;           /* 0 = from block_rate; else a multiple of 4 in [4, 16384] */
    float    block_rate;             /* blocks per second when block_frames is 0; 0 = default */
    uint32_t command_capacity;       /* queue entries; 0 = AGES_AG_DEFAULT_COMMANDS */
    uint32_t flags;                  /* AGES_AG_INSTANCE_* */
    uint32_t _pad0;
} ages_ag_instance_desc;
#define AGES_AG_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_instance_desc, 56);

#define AGES_AG_STATUS_PLAYING  0
#define AGES_AG_STATUS_FINISHED 1 /* later renders write silence (or nothing with MIX) */

typedef struct ages_ag_instance_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_AG_INSTANCE_INFO_VERSION */
    uint64_t graph_id;
    uint64_t user;
    uint64_t frames_rendered;        /* frames handed to the host so far (may lag a render in flight) */
    uint64_t arena_bytes;            /* memory this instance holds */
    uint32_t sample_rate;
    uint32_t block_frames;
    uint32_t channels;               /* the graph's channel count */
    int32_t  status;                 /* AGES_AG_STATUS_* */
    uint32_t queue_used;
    uint32_t queue_capacity;
} ages_ag_instance_info;
#define AGES_AG_INSTANCE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_instance_info, 64);

/* Commands (instance_post). `at_frame` is an absolute frame of the instance's own
 * clock (frames rendered since it started); 0 or a past frame means "the next
 * block rendered". SET applies at the start of the block that contains
 * at_frame (block-accurate); TRIGGER fires at exactly at_frame (sample-accurate).
 * Commands for the same frame apply in post order. */
#define AGES_AG_CMD_SET     1 /* index = graph input, type/bits = value (type must match) */
#define AGES_AG_CMD_TRIGGER 2 /* index = graph input of type TRIGGER */
#define AGES_AG_CMD_RESET   3 /* restart: every op resets, inputs keep their values, PLAY fires again */
#define AGES_AG_CMD_PROBE   4 /* index = probe slot, bits = node uid (0 clears), type = node output index */

typedef struct ages_ag_command {
    ages_ag_instance instance;
    int32_t  kind;                   /* AGES_AG_CMD_* */
    uint32_t index;
    uint64_t at_frame;
    uint64_t bits;
    int32_t  type;
    uint32_t _pad0;
} ages_ag_command;
AGES_ASSERT_SIZE(ages_ag_command, 40);

/* ---- rendering --------------------------------------------------------------- */
#define AGES_AG_RENDER_MIX    1u /* add into `out` instead of overwriting it */
#define AGES_AG_RENDER_METER  2u /* emit one METER event per output channel per call */
#define AGES_AG_RENDER_VALUES 4u /* emit VALUE events for WATCH outputs */

typedef struct ages_ag_render_item {
    ages_ag_instance instance;       /* in */
    float*   out;                    /* in: frames * out_channels floats, interleaved */
    uint32_t out_channels;           /* in: 1..AGES_AG_MAX_CHANNELS; the graph layout is converted */
    uint32_t flags;                  /* in: AGES_AG_RENDER_* */
    int32_t  status;                 /* out: AGES_AG_STATUS_*, or a negative ages_result for this item */
    uint32_t frames_written;         /* out: frames of real audio (the rest of the call is silence) */
    uint32_t event_count;            /* out: events written; events_per_item + 1 means some were dropped */
    uint32_t _pad0;
} ages_ag_render_item;
AGES_ASSERT_SIZE(ages_ag_render_item, 40);

#define AGES_AG_EVENT_TRIGGER    1 /* index = graph output (TRIGGER) that fired at `frame` */
#define AGES_AG_EVENT_VALUE      2 /* index = WATCH output; type/bits = its value at the end of a block */
#define AGES_AG_EVENT_FINISHED   3 /* the instance finished at `frame` */
#define AGES_AG_EVENT_METER      4 /* index = output channel; bits: low 32 = peak, high 32 = RMS (floats) */
#define AGES_AG_EVENT_PROBE      5 /* index = probe slot; AUDIO probes report peak/RMS like METER */
#define AGES_AG_EVENT_NODE_RESET 6 /* index = node index whose state could not be carried over */
#define AGES_AG_EVENT_DROPPED    7 /* index = commands dropped (queue overflow or bad entries) since last report */

typedef struct ages_ag_event {
    int32_t  kind;                   /* AGES_AG_EVENT_* */
    uint32_t index;
    uint32_t frame;                  /* offset within this call's output */
    int32_t  type;                   /* AGES_AG_TYPE_* of bits, NONE if unused */
    uint64_t bits;
} ages_ag_event;
AGES_ASSERT_SIZE(ages_ag_event, 24);

/* One render call: every item renders the same number of frames. */
typedef struct ages_ag_render_packet {
    uint32_t size; uint32_t version; /* AGES_AG_RENDER_PACKET_VERSION */
    ages_ag_render_item* items;      /* [item_count]; an AUDIO call writes the out fields of its range only */
    ages_ag_event* events;           /* [item_count * events_per_item]; item i uses its own slice; may be null */
    uint32_t item_count;
    uint32_t frames;                 /* >= 1, any count: whole blocks run inside, surplus frames carry over */
    uint32_t events_per_item;        /* 0 = no events */
    uint32_t flags;                  /* 0 */
} ages_ag_render_packet;
#define AGES_AG_RENDER_PACKET_VERSION 1u
AGES_ASSERT_SIZE(ages_ag_render_packet, 40);

/* ---- listener-relative helper ----------------------------------------------- *
 * Converts a source position to the angles the ROLE_AZIMUTH/ELEVATION/DISTANCE
 * inputs expect, using the host's ages_space (forward, right, up; any handedness).
 * Positions are in host units; distance_m uses space->meters_per_unit. */
typedef struct ages_ag_listener_query {
    ages_transform listener;         /* listener pose in host space (scale ignored) */
    ages_vec3 source;                /* source position in host space */
    float _pad0;
} ages_ag_listener_query;
AGES_ASSERT_SIZE(ages_ag_listener_query, 64);

typedef struct ages_ag_listener_result {
    float azimuth;                   /* radians, 0 = listener's right, pi/2 = front, counter-clockwise seen from above */
    float elevation;                 /* radians, +pi/2 = straight up */
    float distance;                  /* host units */
    float distance_m;                /* metres */
} ages_ag_listener_result;
AGES_ASSERT_SIZE(ages_ag_listener_result, 16);

/* ---- function table ------------------------------------------------------------ */
typedef struct ages_ag_api {
    uint32_t size; uint32_t version; /* sizeof(ages_ag_api), AGES_AG_API_MINOR */

    /* MAIN: validate the blob (blob.data, blob.count bytes, stride 1), build the
     * execution plan and keep it (copied unless AGES_AG_REGISTER_RETAIN). Every op
     * kind must be in the catalogue with op_version <= the library's. Graphs are
     * host-owned assets: they are not in the state blob, and the host
     * re-registers them under the same ids before state_load.
     * Replacing an id that live instances use fails with AGES_ERR_STATE unless
     * AGES_AG_REGISTER_LIVE_UPDATE is set. Then each live instance gets a new
     * arena here, and switches at its next block boundary inside render_range:
     * ops with the same uid, kind, state version and state size keep their state,
     * the others start fresh (NODE_RESET events). Old arenas are freed by collect. */
    ages_result (AGES_CALL *graph_register)(ages_plugin_ctx* ctx, uint64_t graph_id, ages_cview blob, uint32_t flags);
    /* MAIN: AGES_ERR_STATE while an instance uses the graph. */
    ages_result (AGES_CALL *graph_unregister)(ages_plugin_ctx* ctx, uint64_t graph_id);
    /* READ */
    ages_result (AGES_CALL *graph_info)(ages_plugin_ctx* ctx, uint64_t graph_id, ages_ag_graph_info* out_info);
    /* READ: graph inputs or outputs [first, first + count) of `side`
     * (AGES_AG_SIDE_*), in blob order; *out_total = the side's vertex count. */
    ages_result (AGES_CALL *graph_vertices)(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t first,
                                            uint32_t count, ages_ag_vertex_info* out_vertices, uint32_t* out_total);
    /* READ: index of the vertex named `name_id`, AGES_ERR_NOT_FOUND if none. */
    ages_result (AGES_CALL *graph_find_vertex)(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t name_id,
                                               uint32_t* out_index);

    /* MAIN: PCM that wave players read. Copied unless AGES_AG_REGISTER_RETAIN.
     * Buffers are host-owned assets (re-registered before state_load). Replacing
     * an id is AGES_ERR_STATE while a player holds it. */
    ages_result (AGES_CALL *buffer_register)(ages_plugin_ctx* ctx, uint64_t buffer_id, const ages_ag_buffer_desc* desc);
    /* MAIN: AGES_ERR_STATE while a player holds the buffer (stop or destroy those instances first). */
    ages_result (AGES_CALL *buffer_unregister)(ages_plugin_ctx* ctx, uint64_t buffer_id);

    /* READ: the op catalogue, in a stable order within one image. */
    ages_result (AGES_CALL *op_count)(ages_plugin_ctx* ctx, uint32_t* out_count);
    ages_result (AGES_CALL *op_info)(ages_plugin_ctx* ctx, uint32_t op_index, ages_ag_op_info* out_info);
    ages_result (AGES_CALL *op_vertex)(ages_plugin_ctx* ctx, uint32_t op_index, int32_t side, uint32_t vertex,
                                       ages_ag_op_vertex_info* out_vertex);
    /* READ: entries [first, first + count) of enum `enum_id`; *out_total = its entry count. */
    ages_result (AGES_CALL *enum_entries)(ages_plugin_ctx* ctx, uint32_t enum_id, uint32_t first, uint32_t count,
                                          ages_ag_enum_entry* out_entries, uint32_t* out_total);

    /* MAIN: allocate and initialise an instance (operator state, buffers, command
     * queue). It renders only when the host puts it in a render packet. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_ag_instance_desc* desc,
                                             ages_ag_instance* out_instance);
    /* MAIN-FENCED (this instance): no render of it may be in flight. */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_ag_instance instance);
    /* MAIN: queue commands; never blocks. A full queue gives AGES_ERR_BUFFER_TOO_SMALL
     * for that entry; a SET whose type does not match its input, or a SET/TRIGGER
     * to a PRIVATE or CONSTRUCTOR input, gives AGES_ERR_INVALID_ARG. */
    ages_result (AGES_CALL *instance_post)(ages_plugin_ctx* ctx, const ages_ag_command* commands, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_ag_instance instance,
                                           ages_ag_instance_info* out_info);

    /* AUDIO: render items [begin, end) of the packet. For each item: apply due
     * commands, run whole blocks (ops in plan order), convert the graph layout to
     * out_channels, write (or MIX) exactly packet->frames frames, keep the surplus
     * of the last block for the next call, and write events to the item's slice.
     * Never allocates; an item with a bad handle gets a negative status and
     * silence (no write with MIX). Concatenating the output of two calls of n and
     * m frames equals one call of n + m frames, bit for bit. */
    ages_result (AGES_CALL *render_range)(ages_plugin_ctx* ctx, const ages_ag_render_packet* packet, uint32_t begin,
                                          uint32_t end);

    /* MAIN: free memory the audio side retired (arenas replaced by live updates).
     * *out_freed_bytes may be null. Cheap when there is nothing to free. */
    ages_result (AGES_CALL *collect)(ages_plugin_ctx* ctx, uint64_t* out_freed_bytes);

    /* READ (any thread, pure): see ages_ag_listener_query. */
    ages_result (AGES_CALL *listener_relative)(ages_plugin_ctx* ctx, const ages_ag_listener_query* queries,
                                               uint32_t count, ages_ag_listener_result* out_results);
} ages_ag_api;
AGES_ASSERT_SIZE(ages_ag_api, 8 + 18 * 8);

AGES_END_C

#endif /* AGES_AUDIOGRAPH_H */
