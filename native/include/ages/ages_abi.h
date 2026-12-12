/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_abi.h - shared C ABI: types, result codes, conventions, host services.
 *
 * Lead-owned contract (docs/ARCHITECTURE.md section 2). Change only via the lead.
 * Engine-neutral: no engine type, header or assumption may appear here or in any
 * library built on it. Plain C11; also compiles as C++17.
 *
 * Layout rule for every struct in a public ages_*.h header:
 *   - fixed-width scalars only: int32_t, uint32_t, int64_t, uint64_t, float, double,
 *     plus pointers (64-bit targets only) and fixed arrays of those;
 *   - no bool, enum, bitfield, long, size_t or wchar_t (enums are int32_t + #define);
 *   - every 8-byte field (pointer, 64-bit int, double) sits on an 8-byte offset;
 *   - no implicit padding: add explicit _pad fields; check with AGES_ASSERT_SIZE;
 *   - extensible structs start with `uint32_t size; uint32_t version;`
 *     (size = sizeof as the writer knows it; fields are only ever appended).
 *   Arrays of hot-path elements (views, transforms) carry no header; they are
 *   versioned by the API minor version of the table that takes them.
 */
#ifndef AGES_ABI_H
#define AGES_ABI_H

#include <stdint.h>

#define AGES_ABI_MAJOR 1u /* descriptor / host API / loader contract; bump = incompatible */
#define AGES_ABI_MINOR 1u /* appended fields or functions only */

/* ---- platform macros ---------------------------------------------------- */
#if defined(_WIN32)
#  define AGES_CALL   __cdecl
#  define AGES_EXPORT __declspec(dllexport)
#  define AGES_IMPORT __declspec(dllimport)
#else
#  define AGES_CALL
#  define AGES_EXPORT __attribute__((visibility("default")))
#  define AGES_IMPORT
#endif

#ifdef __cplusplus
#  define AGES_EXTERN_C extern "C"
#  define AGES_BEGIN_C extern "C" {
#  define AGES_END_C }
#  define AGES_STATIC_ASSERT(c, m) static_assert(c, m)
#else
#  define AGES_EXTERN_C
#  define AGES_BEGIN_C
#  define AGES_END_C
#  define AGES_STATIC_ASSERT(c, m) _Static_assert(c, m)
#endif

#define AGES_ASSERT_SIZE(T, n) AGES_STATIC_ASSERT(sizeof(T) == (n), "ABI size of " #T)

AGES_STATIC_ASSERT(sizeof(void*) == 8, "64-bit targets only");

AGES_BEGIN_C

/* ---- results ------------------------------------------------------------- */
/* Every fallible function returns ages_result. Negative = failure, 0 = success,
 * positive values are reserved for informational success codes. Failure details
 * go to the host log; there is no thread-local "last error". */
typedef int32_t ages_result;
#define AGES_OK                    0
#define AGES_ERR_INVALID_ARG      -1  /* null pointer, bad range, bad struct size */
#define AGES_ERR_INVALID_HANDLE   -2  /* null, destroyed, or stale generation */
#define AGES_ERR_OUT_OF_MEMORY    -3
#define AGES_ERR_BUFFER_TOO_SMALL -4  /* the out count holds the required count */
#define AGES_ERR_VERSION          -5  /* ABI, API, struct, asset or state version unsupported */
#define AGES_ERR_CORRUPT_DATA     -6  /* a blob failed validation (blobs are untrusted input) */
#define AGES_ERR_STATE            -7  /* not valid now (e.g. slot already claimed) */
#define AGES_ERR_NOT_FOUND        -8
#define AGES_ERR_UNSUPPORTED      -9
#define AGES_ERR_IO              -10
#define AGES_ERR_INTERNAL        -11  /* a bug in the library; details logged */
/* -100 .. -199 are system-specific failure codes ("cancelled", "algorithm failed
 * on this input"), defined in each system header. Core codes stay above them, and
 * every layer passes them through unchanged. */
#define AGES_ERR_SYSTEM_FIRST   -100
#define AGES_ERR_SYSTEM_LAST    -199
#define AGES_SUCCEEDED(r) ((r) >= 0)
#define AGES_FAILED(r)    ((r) < 0)

/* ---- handles ------------------------------------------------------------- */
/* Handles are 64-bit ids, never pointers: low 32 bits = slot index + 1, high 32
 * bits = generation. 0 is null. Ids survive a hot-swap unchanged (they are part
 * of the saved state), so the host may cache them across swaps. */
#define AGES_DEFINE_HANDLE(name) typedef struct name { uint64_t id; } name
#define AGES_NULL_ID 0ull

/* ---- maths and conventions --------------------------------------------- */
/* Quaternions are (x, y, z, w). Angles are radians. Durations are seconds
 * (float for deltas, double for absolute time). There are NO matrices in the ABI;
 * if one is ever unavoidable it is float[16], column-major, column vectors
 * (p' = M * p), and the header says so. */
typedef struct ages_vec3 { float x, y, z; } ages_vec3;
typedef struct ages_quat { float x, y, z, w; } ages_quat;
typedef struct ages_transform {
    ages_quat rot;
    ages_vec3 pos;
    float   _pad0;
    ages_vec3 scale;
    float   _pad1;
} ages_transform;
AGES_ASSERT_SIZE(ages_vec3, 12);
AGES_ASSERT_SIZE(ages_quat, 16);
AGES_ASSERT_SIZE(ages_transform, 48);

/* The host declares its coordinate conventions once; libraries do maths in the
 * host's space and only consult this where a direction or handedness matters
 * (up for gravity/ground, forward for facing, the sign of yaw). No library may
 * assume any particular engine's axes or units. */
#define AGES_HANDED_LEFT   1
#define AGES_HANDED_RIGHT  2
typedef struct ages_space {
    uint32_t size; uint32_t version;  /* AGES_SPACE_VERSION */
    ages_vec3  up;                      /* unit vector, e.g. (0,1,0) */
    ages_vec3  forward;                 /* unit vector, orthogonal to up */
    ages_vec3  right;                   /* unit vector; with up and forward it fixes handedness */
    int32_t  handedness;              /* AGES_HANDED_*; must agree with right = +/- cross(up, forward) */
    float    meters_per_unit;         /* 1.0 for metre units */
    uint32_t _pad0;
} ages_space;
#define AGES_SPACE_VERSION 1u
AGES_ASSERT_SIZE(ages_space, 56);

/* ---- memory views ------------------------------------------------------- */
/* Zero-copy views over host memory (e.g. an engine's native array). Valid only for
 * the duration of the call that receives them unless the function's comment
 * says the library retains them. */
typedef struct ages_view {
    void*    data;
    uint64_t count;    /* elements */
    uint32_t stride;   /* bytes between elements */
    uint32_t _pad0;
} ages_view;
typedef struct ages_cview {
    const void* data;
    uint64_t    count;
    uint32_t    stride;
    uint32_t    _pad0;
} ages_cview;
typedef struct ages_buffer {
    void*    data;
    uint64_t size;     /* bytes */
} ages_buffer;
AGES_ASSERT_SIZE(ages_view, 24);
AGES_ASSERT_SIZE(ages_cview, 24);
AGES_ASSERT_SIZE(ages_buffer, 16);

/* Streaming sink used for state saves and debug dumps. */
typedef struct ages_writer {
    void* user;
    ages_result (AGES_CALL *write)(void* user, const void* data, uint64_t size);
} ages_writer;
AGES_ASSERT_SIZE(ages_writer, 16);

/* ---- host services ------------------------------------------------------ */
#define AGES_LOG_DEBUG 0
#define AGES_LOG_INFO  1
#define AGES_LOG_WARN  2
#define AGES_LOG_ERROR 3

#define AGES_MEM_GENERAL 0u
#define AGES_MEM_STATE   1u
#define AGES_MEM_ASSET   2u
#define AGES_MEM_TEMP    3u
#define AGES_MEM_FILE    4u

/* Called by parallel_for for [begin, end). worker_index < worker_count(). */
typedef void (AGES_CALL *ages_range_fn)(void* fn_user, uint32_t begin, uint32_t end, uint32_t worker_index);

/* Supplied by the host (through the loader) at plugin init. All function
 * pointers are non-null unless marked optional. Every callback must be safe to
 * call from any thread, because libraries may call them from inside host jobs. */
typedef struct ages_host_api {
    uint32_t size; uint32_t version;  /* AGES_HOST_API_VERSION */
    void*    user;
    const ages_space* space;            /* host conventions; lives as long as the host */
    void*    (AGES_CALL *mem_alloc)(void* user, uint64_t size, uint64_t align, uint32_t tag);
    void     (AGES_CALL *mem_free)(void* user, void* ptr);
    void     (AGES_CALL *log)(void* user, int32_t level, const char* system, const char* message);
    /* out->data comes from mem_alloc(tag AGES_MEM_FILE); the caller frees it with mem_free. */
    ages_result (AGES_CALL *read_file)(void* user, const char* utf8_path, ages_buffer* out);
    ages_result (AGES_CALL *write_file)(void* user, const char* utf8_path, const void* data, uint64_t size);
    /* Fan-out: runs fn over [0, count) in ranges of about `grain` (0 = the host
     * picks), possibly on several threads, and returns only when every range has
     * finished. The threads are the host's: libraries own none. The host may run
     * every range serially on the calling thread, and does so when called from
     * inside a job or from inside another parallel_for fn.
     * - Offline/editor work (cooks, bakes, calls whose caller opted into parallel
     *   execution) may always use it.
     * - Per frame (MAIN and OBJECT calls) only a library with AGES_CAP_HOST_PARALLEL
     *   uses it, and only while `flags` has AGES_HOST_FLAG_FRAME_PARALLEL.
     *   RANGE and READ calls never use it.
     * - Results never depend on the split or on worker_count().
     * - worker_index < worker_count(); within one call, ranges with the same
     *   worker_index never overlap in time. Read worker_count() before the call
     *   rather than caching it at init. */
    void     (AGES_CALL *parallel_for)(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);
    uint32_t (AGES_CALL *worker_count)(void* user);   /* upper bound on worker_index, >= 1 */
    uint64_t (AGES_CALL *time_ns)(void* user);        /* monotonic */
    void     (AGES_CALL *profile_begin)(void* user, const char* zone); /* optional (may be null) */
    void     (AGES_CALL *profile_end)(void* user);                     /* optional (may be null) */
    /* Host API version 2: read only when size covers them. */
    uint32_t flags;                   /* AGES_HOST_FLAG_*; may change between calls */
    uint32_t _pad0;
} ages_host_api;
#define AGES_HOST_API_VERSION 2u
/* parallel_for is a real fan-out, cheap enough to use every frame (e.g. engine jobs). */
#define AGES_HOST_FLAG_FRAME_PARALLEL 1u
AGES_ASSERT_SIZE(ages_host_api, 112);

/* ---- names ---------------------------------------------------------------- */
/* Hot paths use 32-bit name ids (tags, events, parameters): FNV-1a over the
 * UTF-8 bytes. Every binding must produce identical ids. */
static inline uint32_t ages_name_id(const char* utf8)
{
    uint32_t h = 2166136261u;
    while (*utf8) { h ^= (uint8_t)*utf8++; h *= 16777619u; }
    return h;
}

AGES_END_C

#endif /* AGES_ABI_H */
