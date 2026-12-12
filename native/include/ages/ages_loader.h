/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_loader.h - the permanent loader shim (libages_loader.so / ages_loader.dll).
 *
 * Lead-owned contract (docs/ARCHITECTURE.md section 3). Change only via the lead.
 * The engine binds this library once and never reloads it. It opens system
 * libraries (from a shadow copy when hot-swap is on), owns the default host
 * services and a log ring, and performs hot swaps.
 *
 * Threading: every ages_loader_* function is main-thread only, except
 * ages_loader_get, which may be called from any thread while no swap is running.
 */
#ifndef AGES_LOADER_H
#define AGES_LOADER_H

#include "ages_plugin.h"

#if defined(AGES_LOADER_BUILD)
#  define AGES_LOADER_API AGES_EXTERN_C AGES_EXPORT
#else
#  define AGES_LOADER_API AGES_EXTERN_C AGES_IMPORT
#endif

AGES_BEGIN_C

#define AGES_LOADER_VERSION 2u

typedef struct ages_loader_plugin  ages_loader_plugin;  /* one permanent slot per system name */
typedef struct ages_loader_pending ages_loader_pending; /* a swap between begin and commit/abort */

/* Loader flags. */
#define AGES_LOADER_SHADOW_COPY     1u /* open a uniquely named copy in staging_dir (needed for hot-swap) */
#define AGES_LOADER_KEEP_OLD_IMAGES 2u /* never unload replaced images (debugging dangling pointers) */
#define AGES_LOADER_DUMP_STATE      4u /* write each swap's state blob to staging_dir */

typedef struct ages_loader_config {
    uint32_t size; uint32_t version;   /* AGES_LOADER_CONFIG_VERSION */
    const char* staging_dir;           /* UTF-8; required with SHADOW_COPY or DUMP_STATE */
    /* Host services. Null = loader defaults (malloc, log ring, stdio, serial
     * parallel_for). The loader wraps mem_alloc/mem_free per plugin to count
     * live bytes, so it can report leaks before unloading an image. Any null
     * function pointer inside a non-null host also falls back to the default. */
    const ages_host_api* host;
    uint32_t flags;                    /* AGES_LOADER_* */
    uint32_t log_ring_capacity;        /* records; 0 = 1024 */
} ages_loader_config;
#define AGES_LOADER_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_loader_config, 32);

/* The host's fan-out services (ages_abi.h parallel_for), replaceable after init:
 * for an engine whose scheduler lives in a scripting domain that reloads while
 * the loader stays. Loader version 2. */
typedef struct ages_loader_parallel {
    uint32_t size; uint32_t version;   /* AGES_LOADER_PARALLEL_VERSION */
    void*    user;
    void     (AGES_CALL *parallel_for)(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);
    uint32_t (AGES_CALL *worker_count)(void* user);
    uint32_t flags;                    /* AGES_HOST_FLAG_* */
    uint32_t _pad0;
} ages_loader_parallel;
#define AGES_LOADER_PARALLEL_VERSION 1u
AGES_ASSERT_SIZE(ages_loader_parallel, 40);

/* What the host caches to call a system. Refetch when `generation` changes. */
typedef struct ages_loader_binding {
    uint32_t size; uint32_t generation;  /* generation increments on every successful swap */
    const ages_plugin_desc* desc;
    ages_plugin_ctx* ctx;
    const void* api;
} ages_loader_binding;
AGES_ASSERT_SIZE(ages_loader_binding, 32);

#define AGES_SWAP_STAGE_NONE       0
#define AGES_SWAP_STAGE_COPY       1 /* making the shadow copy */
#define AGES_SWAP_STAGE_OPEN       2 /* dlopen/LoadLibrary, entry symbol */
#define AGES_SWAP_STAGE_PREFLIGHT  3 /* ABI major, name, API major, schema range, AGES_CAP_STATE_SAVE */
#define AGES_SWAP_STAGE_INIT       4 /* new init() */
#define AGES_SWAP_STAGE_SAVE       5 /* old state_save() */
#define AGES_SWAP_STAGE_LOAD_STATE 6 /* new state_load() */
#define AGES_SWAP_STAGE_DONE       7

typedef struct ages_swap_report {
    uint32_t size; uint32_t version;   /* AGES_SWAP_REPORT_VERSION */
    ages_result result;
    int32_t  stage;                    /* AGES_SWAP_STAGE_* reached (failed stage on error) */
    uint32_t old_schema; uint32_t new_schema;
    uint64_t state_bytes;
    uint64_t elapsed_ns;
    uint64_t old_leaked_bytes;         /* live bytes the old image still held after shutdown */
    uint32_t old_unloaded;             /* 1 = old image confirmed gone from the process */
    uint32_t generation;               /* after the swap */
} ages_swap_report;
#define AGES_SWAP_REPORT_VERSION 1u
AGES_ASSERT_SIZE(ages_swap_report, 56);

typedef struct ages_log_record {
    int32_t  level;        /* AGES_LOG_* */
    uint32_t seq;          /* increments per record; a gap means the ring overflowed */
    char     system[16];
    char     message[232]; /* truncated, NUL-terminated */
} ages_log_record;
AGES_ASSERT_SIZE(ages_log_record, 256);

typedef struct ages_loader_stats {
    uint32_t size; uint32_t version;
    uint64_t live_bytes;
    uint64_t live_allocs;
    uint64_t peak_bytes;
    uint32_t generation;
    uint32_t _pad0;
} ages_loader_stats;
AGES_ASSERT_SIZE(ages_loader_stats, 40);

/* Idempotent: a second call with an equal config returns AGES_OK (so a host that
 * reloads its scripting domain can call it again); a different config returns AGES_ERR_STATE. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_init(const ages_loader_config* config);
AGES_LOADER_API uint32_t  AGES_CALL ages_loader_version(void);
/* Static NUL-terminated UTF-8 text: product name, release and the fork disclosure
 * ("Independently maintained fork of Unreal Engine systems, not affiliated with or
 * endorsed by Epic Games."). Never null, valid for the life of the process, not to be
 * freed. Additive: added in release 0.1.0-experimental, no ABI version change. */
AGES_LOADER_API const char* AGES_CALL ages_loader_about(void);
/* Use `parallel` for every library, open ones included; null restores what the
 * config's host gave (or the serial default). Call while no library call is in
 * flight. worker_count() as libraries see it never goes down. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_set_parallel(const ages_loader_parallel* parallel);

/* Open `path` as system `name` (must equal desc->name) and init it. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_open(const char* name, const char* utf8_path, ages_loader_plugin** out);
/* Find an already-open system, e.g. after a scripting-domain reload. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_find(const char* name, ages_loader_plugin** out);
AGES_LOADER_API ages_result AGES_CALL ages_loader_get(ages_loader_plugin* p, ages_loader_binding* out);
AGES_LOADER_API ages_result AGES_CALL ages_loader_stats_get(ages_loader_plugin* p, ages_loader_stats* out);
/* Shutdown and unload. The slot is freed; cached bindings become invalid. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_close(ages_loader_plugin* p);

/* Hot swap, two phases. The caller guarantees no MAIN, READ or RANGE call into the
 * plugin runs from begin until commit/abort returns (all jobs completed, frame
 * boundary), and no AUDIO call runs during commit. begin and abort never touch the
 * old context, so AUDIO calls into the old image may continue until the host
 * fences its audio thread right before commit.
 * begin: copy, open, preflight and init the new image; the old one is untouched.
 *        `out_new` lets the host re-register host-owned assets into the new
 *        context before commit (assets first, then state).
 * commit: old state_save -> new state_load. On success the old context is shut
 *        down, checked for leaks and unloaded, and the generation increments. On
 *        failure the new image is discarded and the old one keeps running as if
 *        nothing happened. Either way `pending` is consumed.
 * abort: discard the new image. */
AGES_LOADER_API ages_result AGES_CALL ages_loader_swap_begin(ages_loader_plugin* p, const char* utf8_new_path,
                                                     ages_loader_pending** out_pending, ages_loader_binding* out_new,
                                                     ages_swap_report* report);
AGES_LOADER_API ages_result AGES_CALL ages_loader_swap_commit(ages_loader_pending* pending, ages_swap_report* report);
AGES_LOADER_API void      AGES_CALL ages_loader_swap_abort(ages_loader_pending* pending);

/* Copy up to `max` log records out of the ring; returns the number copied. */
AGES_LOADER_API uint32_t  AGES_CALL ages_loader_drain_log(ages_log_record* out, uint32_t max);

AGES_END_C

#endif /* AGES_LOADER_H */
