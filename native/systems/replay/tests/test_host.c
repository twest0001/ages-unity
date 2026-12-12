/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* test_host.c - see test_host.h (AGES own code). */
#include "test_host.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#  include <malloc.h>
#  include <windows.h>
#else
#  include <time.h>
#endif

int t_failures = 0;
static uint64_t g_live = 0, g_count = 0;
static int64_t g_fail_after = -1;
static int g_quiet = 1;

typedef struct { uint64_t size; uint64_t pad; } blk_hdr; /* 16 bytes before the aligned block */

static void* AGES_CALL h_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    (void)user; (void)tag;
    if (g_fail_after == 0) return NULL;
    if (g_fail_after > 0) --g_fail_after;
    if (align < 16) align = 16;
    if (size > (1ull << 40) || (align & (align - 1))) return NULL;
    uint64_t total = size + align + sizeof(blk_hdr) + sizeof(void*);
    unsigned char* raw = (unsigned char*)malloc((size_t)total);
    if (!raw) return NULL;
    uintptr_t p = ((uintptr_t)raw + sizeof(blk_hdr) + sizeof(void*) + (align - 1)) & ~(uintptr_t)(align - 1);
    ((void**)p)[-1] = raw;
    ((blk_hdr*)raw)->size = size;
    g_live += size; ++g_count;
    return (void*)p;
}

static void AGES_CALL h_free(void* user, void* ptr)
{
    (void)user;
    if (!ptr) return;
    unsigned char* raw = (unsigned char*)((void**)ptr)[-1];
    g_live -= ((blk_hdr*)raw)->size;
    free(raw);
}

static void AGES_CALL h_log(void* user, int32_t level, const char* sys, const char* msg)
{
    (void)user;
    if (g_quiet && level < AGES_LOG_WARN) return;
    static const char* names[] = { "debug", "info", "warn", "error" };
    fprintf(stderr, "[%s] %s: %s\n", (level >= 0 && level <= 3) ? names[level] : "?", sys ? sys : "?", msg ? msg : "");
}

static ages_result AGES_CALL h_read(void* user, const char* path, ages_buffer* out)
{
    FILE* f = fopen(path, "rb");
    if (!f) return AGES_ERR_IO;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return AGES_ERR_IO; }
    out->data = h_alloc(user, (uint64_t)n + 1, 16, AGES_MEM_FILE);
    if (!out->data) { fclose(f); return AGES_ERR_OUT_OF_MEMORY; }
    out->size = fread(out->data, 1, (size_t)n, f);
    fclose(f);
    return out->size == (uint64_t)n ? AGES_OK : AGES_ERR_IO;
}

static ages_result AGES_CALL h_write(void* user, const char* path, const void* data, uint64_t size)
{
    (void)user;
    FILE* f = fopen(path, "wb");
    if (!f) return AGES_ERR_IO;
    size_t w = fwrite(data, 1, (size_t)size, f);
    fclose(f);
    return w == size ? AGES_OK : AGES_ERR_IO;
}

static void AGES_CALL h_pfor(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    (void)user;
    if (grain == 0) grain = 1;
    for (uint32_t b = 0; b < count; b += grain) fn(fn_user, b, (count - b < grain) ? count : b + grain, 0);
}

static uint32_t AGES_CALL h_workers(void* user)
{
    (void)user;
    const char* e = getenv("AGES_TEST_WORKERS");
    int n = e ? atoi(e) : 4;
    return n < 1 ? 1u : (uint32_t)n;
}

static uint64_t AGES_CALL h_time(void* user)
{
    (void)user;
#if defined(_WIN32)
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

static ages_space g_space_yup = { sizeof(ages_space), AGES_SPACE_VERSION, {0, 1, 0}, {0, 0, 1}, {1, 0, 0},
                                  AGES_HANDED_LEFT, 1.0f, 0 };
static ages_space g_space_zup = { sizeof(ages_space), AGES_SPACE_VERSION, {0, 0, 1}, {1, 0, 0}, {0, -1, 0},
                                  AGES_HANDED_RIGHT, 1.0f, 0 };

static ages_host_api make_host(const ages_space* s)
{
    ages_host_api h;
    memset(&h, 0, sizeof h);
    h.size = sizeof h; h.version = AGES_HOST_API_VERSION; h.space = s;
    h.mem_alloc = h_alloc; h.mem_free = h_free; h.log = h_log; h.read_file = h_read; h.write_file = h_write;
    h.parallel_for = h_pfor; h.worker_count = h_workers; h.time_ns = h_time;
    return h;
}

const ages_host_api* test_host(void) { static ages_host_api h; static int init = 0; if (!init) { h = make_host(&g_space_yup); init = 1; } return &h; }
const ages_host_api* test_host_zup(void) { static ages_host_api h; static int init = 0; if (!init) { h = make_host(&g_space_zup); init = 1; } return &h; }
uint64_t test_host_live_bytes(void) { return g_live; }
uint64_t test_host_alloc_count(void) { return g_count; }
void test_host_fail_alloc_after(int64_t n) { g_fail_after = n; }
void test_host_quiet(int quiet) { g_quiet = quiet; }

int t_finish(const char* name)
{
    if (t_failures == 0) { printf("AGES-PASS %s\n", name); return 0; }
    printf("AGES-FAIL %s (%d checks)\n", name, t_failures);
    return 1;
}
