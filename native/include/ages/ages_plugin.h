/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_plugin.h - the descriptor every system library exports, and the state blob format.
 *
 * Lead-owned contract (docs/ARCHITECTURE.md sections 2 and 3). Change only via the lead.
 */
#ifndef AGES_PLUGIN_H
#define AGES_PLUGIN_H

#include "ages_abi.h"

AGES_BEGIN_C

typedef struct ages_plugin_ctx ages_plugin_ctx; /* opaque; one per loaded library image */

/* Capability bits (ages_plugin_desc.capabilities). */
#define AGES_CAP_STATE_SAVE     (1ull << 0) /* state_save/state_load work: hot-swappable with state */
#define AGES_CAP_BATCH_JOBS     (1ull << 1) /* has job-safe range entry points */
#define AGES_CAP_DETERMINISTIC  (1ull << 2) /* bit-identical results across Linux and Windows builds */
#define AGES_CAP_DEBUG_SNAPSHOT (1ull << 3) /* has a debug snapshot entry point */
#define AGES_CAP_HOST_PARALLEL  (1ull << 4) /* MAIN calls may fan out through host->parallel_for (ages_abi.h) */

typedef struct ages_plugin_desc {
    uint32_t size; uint32_t version;        /* sizeof, AGES_PLUGIN_DESC_VERSION */
    uint32_t abi_major; uint32_t abi_minor; /* AGES_ABI_MAJOR/MINOR this build used */
    const char* name;                       /* stable system name, [a-z0-9_]{1,15}, e.g. "sobj" */
    const char* build_id;                   /* free text (version, git sha, time) for swap reports */
    uint32_t api_major; uint32_t api_minor; /* version of the system function table at `api` */
    uint32_t state_schema;                  /* schema of the state blob this build writes */
    uint32_t state_schema_min;              /* oldest schema state_load can migrate from */
    uint64_t capabilities;                  /* AGES_CAP_* */
    /* Create the library context. `host` outlives the context. */
    ages_result (AGES_CALL *init)(const ages_host_api* host, ages_plugin_ctx** out_ctx);
    /* Free everything. No thread, callback, allocation or registered pointer may
     * outlive this call; the loader verifies allocations and then unloads the image. */
    void      (AGES_CALL *shutdown)(ages_plugin_ctx* ctx);
    /* Write the whole live state as one state blob (format below). */
    ages_result (AGES_CALL *state_save)(ages_plugin_ctx* ctx, const ages_writer* out);
    /* Replace the (empty, freshly initialised) state from a blob written by any
     * schema in [state_schema_min, state_schema]. On failure the context must be
     * left valid and empty. The blob is untrusted: validate every size and index. */
    ages_result (AGES_CALL *state_load)(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);
    /* Named limits and features, e.g. "max_worlds". AGES_ERR_NOT_FOUND if unknown. */
    ages_result (AGES_CALL *query)(ages_plugin_ctx* ctx, const char* key, int64_t* out_value);
    /* System function table. It starts with `uint32_t size; uint32_t version;`
     * (version = api_minor), and functions are only appended within a major. */
    const void* api;
} ages_plugin_desc;
#define AGES_PLUGIN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_plugin_desc, 104);

/* The single exported symbol of a system library. Returns null if the library
 * cannot serve `host_abi_major`. */
typedef const ages_plugin_desc* (AGES_CALL *ages_plugin_get_fn)(uint32_t host_abi_major);
#define AGES_PLUGIN_ENTRY_SYMBOL "ages_plugin_get"

/* Use exactly once per library:  AGES_PLUGIN_ENTRY(sobj) { return host_abi_major == AGES_ABI_MAJOR ? &desc : 0; }
 * With AGES_STATIC_PLUGINS (platforms without dynamic loading) the symbol gets the
 * system's name so several libraries can be linked into one binary. */
#ifdef AGES_STATIC_PLUGINS
#  define AGES_PLUGIN_ENTRY(sys) AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get_##sys(uint32_t host_abi_major)
#else
#  define AGES_PLUGIN_ENTRY(sys) AGES_EXTERN_C AGES_EXPORT const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major)
#endif

/* ---- state blob format ---------------------------------------------------- *
 * Little-endian, no pointers, 8-byte aligned. Layout:
 *   ages_state_header, then chunk_count x (ages_state_chunk + payload padded to 8 bytes).
 * Each chunk is versioned on its own, so a reader migrates chunk by chunk. Unknown
 * chunks are skipped unless AGES_CHUNK_REQUIRED is set, in which case the load fails
 * (and the swap rolls back). crc32 is IEEE CRC-32 over every byte after the header.
 * The same container is used for save games and replays; ids inside are the
 * library's handle ids, so the host's cached handles stay valid. */
#define AGES_STATE_MAGIC    0x54534741u /* "AGST" */
#define AGES_STATE_FORMAT   1u
#define AGES_CHUNK_REQUIRED 1u
#define AGES_FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

typedef struct ages_state_header {
    uint32_t magic;       /* AGES_STATE_MAGIC */
    uint32_t format;      /* AGES_STATE_FORMAT */
    uint32_t schema;      /* the writer's ages_plugin_desc.state_schema */
    uint32_t chunk_count;
    uint64_t total_size;  /* bytes including this header */
    char     system[16];  /* writer's ages_plugin_desc.name, NUL-padded */
    uint32_t crc32;
    uint32_t flags;       /* reserved, 0 */
} ages_state_header;
AGES_ASSERT_SIZE(ages_state_header, 48);

typedef struct ages_state_chunk {
    uint32_t tag;         /* AGES_FOURCC */
    uint32_t version;     /* per-chunk version */
    uint32_t flags;       /* AGES_CHUNK_REQUIRED */
    uint32_t _reserved;
    uint64_t size;        /* payload bytes, excluding this header and padding */
} ages_state_chunk;
AGES_ASSERT_SIZE(ages_state_chunk, 24);

AGES_END_C

#endif /* AGES_PLUGIN_H */
