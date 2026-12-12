// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Loader tests with the counter plugin.
// Usage: ages_test_loader <swap|keep|host> <plugin dir> <staging dir>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../test_support.hpp"
#include "ages/ages_loader.h"
#include "ages/core/blob.hpp"
#include "ages_counter.h"

// The leak-injection case leaks on purpose; keep LeakSanitizer on for the rest.
#if defined(__SANITIZE_ADDRESS__)
#define AGES_TEST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define AGES_TEST_ASAN 1
#endif
#endif
#if defined(AGES_TEST_ASAN)
#include <sanitizer/lsan_interface.h>
#else
static void __lsan_disable() {}
static void __lsan_enable() {}
#endif

#if defined(_WIN32)
#define LIB(n) "/ages_counter" n ".dll"
static void set_env(const char* k, const char* v) { _putenv_s(k, v ? v : ""); }
#else
#define LIB(n) "/libages_counter" n ".so"
static void set_env(const char* k, const char* v)
{
    if (v) setenv(k, v, 1);
    else unsetenv(k);
}
#endif

namespace {

const char* g_dir;
const char* g_staging;

struct Path {
    char p[1024];
    explicit Path(const char* file) { snprintf(p, sizeof p, "%s%s", g_dir, file); }
};

constexpr int kCounters = 50;
ages_counter_id g_ids[kCounters];

struct Hash {
    uint64_t h = 14695981039346656037ull;
    uint32_t schema = 0;
};
ages_result AGES_CALL hash_write(void* user, const void* data, uint64_t size)
{
    Hash* hash = static_cast<Hash*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0; i < size; ++i) hash->h = (hash->h ^ p[i]) * 1099511628211ull;
    ages_state_header header;
    memcpy(&header, data, sizeof header);
    hash->schema = header.schema;
    return AGES_OK;
}

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b;
    CHECK(ages_loader_get(p, &b) == AGES_OK && b.size == sizeof b && b.ctx && b.api && b.desc);
    return b;
}
const ages_counter_api* api_of(const ages_loader_binding& b) { return static_cast<const ages_counter_api*>(b.api); }

uint64_t state_hash(ages_loader_plugin* p)
{
    const ages_loader_binding b = binding(p);
    Hash h;
    const ages_writer w = {&h, hash_write};
    CHECK(b.desc->state_save(b.ctx, &w) == AGES_OK);
    return h.h;
}

void populate(ages_loader_plugin* p)
{
    const ages_loader_binding b = binding(p);
    for (ages_counter_id& id : g_ids) CHECK(api_of(b)->create(b.ctx, &id) == AGES_OK);
    for (int i = 0; i < kCounters; i += 5) {
        CHECK(api_of(b)->destroy(b.ctx, g_ids[i]) == AGES_OK);
        CHECK(api_of(b)->create(b.ctx, &g_ids[i]) == AGES_OK);
        CHECK(api_of(b)->tick(b.ctx) == AGES_OK);
    }
}

uint64_t value_of(ages_loader_plugin* p, int i)
{
    const ages_loader_binding b = binding(p);
    uint64_t v = 0;
    CHECK(api_of(b)->get(b.ctx, g_ids[i], &v) == AGES_OK);
    return v;
}

void tick(ages_loader_plugin* p)
{
    const ages_loader_binding b = binding(p);
    CHECK(api_of(b)->tick(b.ctx) == AGES_OK);
}

// Runs begin + commit; returns the report of whichever step ended it.
ages_swap_report swap(ages_loader_plugin* p, const char* path)
{
    ages_loader_pending* pending = nullptr;
    ages_loader_binding next;
    ages_swap_report report;
    if (ages_loader_swap_begin(p, path, &pending, &next, &report) < 0) {
        CHECK(!pending);
        return report;
    }
    CHECK(pending && next.ctx && next.generation == binding(p).generation + 1 && report.stage == AGES_SWAP_STAGE_INIT);
    ages_loader_swap_commit(pending, &report);
    return report;
}

// A failed swap: right stage and result, and the old image is exactly as before.
void expect_failure(ages_loader_plugin* p, const char* file, const char* env, int32_t stage, ages_result result)
{
    const uint64_t before = state_hash(p);
    const ages_loader_binding was = binding(p);
    ages_loader_stats stats_before, stats_after;
    CHECK(ages_loader_stats_get(p, &stats_before) == AGES_OK);

    set_env("AGES_TEST_FAIL", env);
    const ages_swap_report r = swap(p, file);
    set_env("AGES_TEST_FAIL", nullptr);

    if (r.stage != stage || r.result != result)
        fprintf(stderr, "%s env=%s: stage %d result %d (expected %d %d)\n", file, env ? env : "-", r.stage, r.result,
                stage, result);
    CHECK(r.stage == stage && r.result == result);
    const ages_loader_binding now = binding(p);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.generation == was.generation && r.generation == was.generation);
    CHECK(ages_loader_stats_get(p, &stats_after) == AGES_OK && stats_after.live_bytes == stats_before.live_bytes);
    CHECK(state_hash(p) == before);
    tick(p);  // and it still runs
    CHECK(state_hash(p) != before);
    printf("  refused as expected: %-28s env=%-8s stage %d result %d\n", strrchr(file, '/') + 1, env ? env : "-",
           r.stage, r.result);
}

void expect_success(const ages_swap_report& r, uint32_t old_schema, uint32_t new_schema)
{
    CHECK(r.result == AGES_OK && r.stage == AGES_SWAP_STAGE_DONE && r.old_schema == old_schema &&
          r.new_schema == new_schema && r.state_bytes > 0);
    CHECK(r.old_unloaded == 1 && r.old_leaked_bytes == 0);
}

ages_loader_config make_config(uint32_t flags, const ages_host_api* host)
{
    ages_loader_config c = {};
    c.size = sizeof c;
    c.version = AGES_LOADER_CONFIG_VERSION;
    c.staging_dir = g_staging;
    c.host = host;
    c.flags = flags;
    return c;
}

void test_swap()
{
    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_ERR_STATE);  // before init
    CHECK(ages_loader_init(nullptr) == AGES_ERR_INVALID_ARG);
    ages_loader_config config = make_config(AGES_LOADER_SHADOW_COPY, nullptr);
    config.size = 4;
    CHECK(ages_loader_init(&config) == AGES_ERR_INVALID_ARG);
    config.size = sizeof config;
    CHECK(ages_loader_init(&config) == AGES_OK && ages_loader_init(&config) == AGES_OK);  // idempotent
    ages_loader_config different = config;
    different.flags |= AGES_LOADER_KEEP_OLD_IMAGES;
    CHECK(ages_loader_init(&different) == AGES_ERR_STATE);
    CHECK(ages_loader_version() == AGES_LOADER_VERSION);
    CHECK(ages_loader_about() != nullptr && strstr(ages_loader_about(), "not affiliated with or endorsed by Epic Games") != nullptr);

    // A file that is not a library, next to the staging copies.
    char junk[1100];
    snprintf(junk, sizeof junk, "%s/junk.so", g_staging);
    FILE* f = fopen(junk, "wb");
    CHECK(f && fputs("this is not a library", f) >= 0 && fclose(f) == 0);

    CHECK(ages_loader_open("Bad Name", Path(LIB("")).p, &p) == AGES_ERR_INVALID_ARG && !p);
    CHECK(ages_loader_open("counter", Path("/nothing.so").p, &p) == AGES_ERR_NOT_FOUND && !p);
    CHECK(ages_loader_open("counter", junk, &p) == AGES_ERR_IO && !p);
    CHECK(ages_loader_open("counter", Path(LIB("_badname")).p, &p) == AGES_ERR_INVALID_ARG && !p);
    CHECK(ages_loader_open("counter", Path(LIB("_badabi")).p, &p) == AGES_ERR_VERSION && !p);
    set_env("AGES_TEST_FAIL", "init");
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_ERR_INTERNAL && !p);
    set_env("AGES_TEST_FAIL", nullptr);
    CHECK(ages_loader_find("counter", &p) == AGES_ERR_NOT_FOUND);

    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_OK && p);
    ages_loader_plugin* found = nullptr;
    CHECK(ages_loader_find("counter", &found) == AGES_OK && found == p);
    ages_loader_plugin* second = nullptr;
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &second) == AGES_ERR_STATE);
    const uint32_t generation = binding(p).generation;
    CHECK(binding(p).desc->state_schema == 1 && api_of(binding(p))->size < sizeof(ages_counter_api));
    populate(p);

    expect_failure(p, Path(LIB("_v2")).p, "init", AGES_SWAP_STAGE_INIT, AGES_ERR_INTERNAL);
    expect_failure(p, Path(LIB("_v2")).p, "save", AGES_SWAP_STAGE_SAVE, AGES_ERR_INTERNAL);
    expect_failure(p, Path(LIB("_v2")).p, "load", AGES_SWAP_STAGE_LOAD_STATE, AGES_ERR_INTERNAL);
    expect_failure(p, Path(LIB("_v2")).p, "corrupt", AGES_SWAP_STAGE_LOAD_STATE, AGES_ERR_CORRUPT_DATA);
    // A system-specific code reaches the host unchanged.
    static_assert(AGES_ERR_SYSTEM_FIRST < AGES_ERR_INTERNAL && AGES_ERR_SYSTEM_LAST < AGES_ERR_SYSTEM_FIRST, "ranges");
    expect_failure(p, Path(LIB("_v2")).p, "system", AGES_SWAP_STAGE_LOAD_STATE, -101);
    expect_failure(p, Path(LIB("_badabi")).p, nullptr, AGES_SWAP_STAGE_PREFLIGHT, AGES_ERR_VERSION);
    expect_failure(p, Path(LIB("_badname")).p, nullptr, AGES_SWAP_STAGE_PREFLIGHT, AGES_ERR_INVALID_ARG);
    expect_failure(p, Path("/nothing.so").p, nullptr, AGES_SWAP_STAGE_COPY, AGES_ERR_NOT_FOUND);
    expect_failure(p, junk, nullptr, AGES_SWAP_STAGE_OPEN, AGES_ERR_IO);

    // v1 -> v2 migrates; values and handles survive.
    uint64_t values[kCounters];
    for (int i = 0; i < kCounters; ++i) values[i] = value_of(p, i);
    expect_success(swap(p, Path(LIB("_v2")).p), 1, 2);
    CHECK(binding(p).generation == generation + 1 && api_of(binding(p))->size == sizeof(ages_counter_api));
    for (int i = 0; i < kCounters; ++i) CHECK(value_of(p, i) == values[i]);

    expect_failure(p, Path(LIB("")).p, nullptr, AGES_SWAP_STAGE_PREFLIGHT, AGES_ERR_VERSION);  // downgrade

    // v2 -> v2 keeps the new field.
    CHECK(api_of(binding(p))->set_step(binding(p).ctx, g_ids[3], 9) == AGES_OK);
    expect_success(swap(p, Path(LIB("_v2")).p), 2, 2);
    const uint64_t before = value_of(p, 3);
    tick(p);
    CHECK(value_of(p, 3) == before + 9);

    // Abort, and misuse of the pending handle.
    ages_loader_pending* pending = nullptr;
    ages_loader_pending* other = nullptr;
    ages_swap_report report;
    const uint64_t hash = state_hash(p);
    const uint32_t gen = binding(p).generation;
    CHECK(ages_loader_swap_begin(p, Path(LIB("_v2")).p, &pending, nullptr, &report) == AGES_OK);
    CHECK(ages_loader_swap_begin(p, Path(LIB("_v2")).p, &other, nullptr, &report) == AGES_ERR_STATE && !other);
    ages_loader_swap_abort(pending);
    CHECK(binding(p).generation == gen && state_hash(p) == hash);
    CHECK(ages_loader_swap_commit(pending, &report) == AGES_ERR_INVALID_HANDLE);
    ages_loader_swap_abort(pending);  // again: harmless
    ages_loader_swap_abort(nullptr);
    CHECK(ages_loader_swap_commit(nullptr, &report) == AGES_ERR_INVALID_HANDLE);

    // Host services as a plugin sees them.
    char data_file[1100], copy_file[1110];
    snprintf(data_file, sizeof data_file, "%s/probe.bin", g_staging);
    snprintf(copy_file, sizeof copy_file, "%s.out", data_file);
    f = fopen(data_file, "wb");
    CHECK(f && fputs("0123456789", f) >= 0 && fclose(f) == 0);
    set_env("AGES_TEST_FILE", data_file);
    int64_t bytes = 0;
    CHECK(binding(p).desc->query(binding(p).ctx, "probe_services", &bytes) == AGES_OK && bytes == 10);
    f = fopen(copy_file, "rb");
    char text[16] = {};
    CHECK(f && fread(text, 1, sizeof text, f) == 10 && strcmp(text, "0123456789") == 0 && fclose(f) == 0);
    remove(data_file);
    remove(copy_file);
    remove(junk);

    ages_loader_stats stats;
    CHECK(ages_loader_stats_get(p, &stats) == AGES_OK && stats.live_bytes > 0 && stats.live_allocs > 0 &&
          stats.peak_bytes >= stats.live_bytes && stats.generation == binding(p).generation);

    // The leak counter sees what an old image keeps. This image's allocations are
    // the ones that will leak, so LeakSanitizer is told to ignore them.
    __lsan_disable();
    expect_success(swap(p, Path(LIB("_v2")).p), 2, 2);
    __lsan_enable();
    set_env("AGES_TEST_FAIL", "leak");
    report = swap(p, Path(LIB("_v2")).p);
    set_env("AGES_TEST_FAIL", nullptr);
    CHECK(report.result == AGES_OK && report.old_leaked_bytes == 128 && report.old_unloaded == 1);

#if !defined(_WIN32)
    // The unload check sees an image that stays mapped.
    expect_success(swap(p, Path(LIB("_nodelete")).p), 2, 2);
    report = swap(p, Path(LIB("_v2")).p);
    CHECK(report.result == AGES_OK && report.old_unloaded == 0);
#endif

    ages_log_record log[256];
    uint32_t n, total = 0, last = 0;
    bool saw_init = false, saw_leak = false;
    while ((n = ages_loader_drain_log(log, 256)) > 0) {
        for (uint32_t i = 0; i < n; ++i, ++total) {
            CHECK(total == 0 || log[i].seq == last + 1);
            last = log[i].seq;
            saw_init |= strcmp(log[i].system, "counter") == 0 && strncmp(log[i].message, "init v", 6) == 0;
            saw_leak |= strstr(log[i].message, "still allocated") != nullptr;
        }
    }
    CHECK(saw_init && saw_leak && ages_loader_drain_log(log, 256) == 0);

    ages_loader_binding stale;
    CHECK(ages_loader_close(p) == AGES_OK);
    CHECK(ages_loader_close(p) == AGES_ERR_INVALID_HANDLE && ages_loader_get(p, &stale) == AGES_ERR_INVALID_HANDLE);
    CHECK(ages_loader_find("counter", &found) == AGES_ERR_NOT_FOUND);
    CHECK(ages_loader_close(nullptr) == AGES_ERR_INVALID_HANDLE);
    CHECK(ages_loader_close(reinterpret_cast<ages_loader_plugin*>(&stale)) == AGES_ERR_INVALID_HANDLE);

    // A reused slot still counts generations upwards.
    CHECK(ages_loader_open("counter", Path(LIB("_v2")).p, &p) == AGES_OK && binding(p).generation > generation);
    CHECK(ages_loader_close(p) == AGES_OK);
}

void test_keep()
{
    const ages_loader_config config =
        make_config(AGES_LOADER_SHADOW_COPY | AGES_LOADER_KEEP_OLD_IMAGES, nullptr);
    CHECK(ages_loader_init(&config) == AGES_OK);
    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_OK);
    populate(p);
    const ages_swap_report r = swap(p, Path(LIB("_v2")).p);
    CHECK(r.result == AGES_OK && r.old_unloaded == 0 && r.old_leaked_bytes == 0);
    tick(p);
    CHECK(ages_loader_close(p) == AGES_OK);
}

// A host with its own allocator and log; also DUMP_STATE, and no shadow copy.
struct OwnHost : TestHost {
    int logs = 0;
    static void AGES_CALL log_fn(void* user, int32_t, const char*, const char*)
    {
        ++static_cast<OwnHost*>(static_cast<TestHost*>(user))->logs;
    }
};

void* AGES_CALL aligned_alloc_fn(void* user, uint64_t size, uint64_t align, uint32_t)
{
    // TestHost only hands out malloc alignment; the loader's header keeps its
    // own pointers inside the block, so over-allocate and align here.
    TestHost* h = static_cast<TestHost*>(user);
    if (align < 16) align = 16;
    char* raw = static_cast<char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    char* p = raw + sizeof(void*);
    p += (align - reinterpret_cast<uintptr_t>(p) % align) % align;
    reinterpret_cast<void**>(p)[-1] = raw;
    ++h->live, ++h->allocs;
    return p;
}
void AGES_CALL aligned_free_fn(void* user, void* ptr)
{
    if (!ptr) return;
    --static_cast<TestHost*>(user)->live;
    free(static_cast<void**>(ptr)[-1]);
}

// A host's fan-out: serial here, but it counts calls and claims several workers.
struct FanOut {
    int calls = 0;
    uint32_t workers = 0;
};
void AGES_CALL fan_for(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    ++static_cast<FanOut*>(user)->calls;
    for (uint32_t begin = 0; begin < count; begin += grain)
        fn(fn_user, begin, count - begin > grain ? begin + grain : count, 0);
}
uint32_t AGES_CALL fan_workers(void* user) { return static_cast<FanOut*>(user)->workers; }

// What the counter sees: its worker_count() if the host offers a per-frame fan-out, else 0.
int64_t probe_parallel(ages_loader_plugin* p)
{
    const ages_loader_binding b = binding(p);
    int64_t v = -1;
    CHECK(b.desc->query(b.ctx, "probe_parallel", &v) == AGES_OK);
    return v;
}

// A version 1 host (no flags field): accepted, and offers no per-frame fan-out
// even if the bytes where version 2 keeps its flags say otherwise.
void test_host_v1()
{
    static TestHost host;
    host.api.size = 104;
    host.api.version = 1;
    host.api.mem_alloc = nullptr;
    host.api.mem_free = nullptr;
    host.api.space = nullptr;  // the loader's default
    host.api.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
    ages_loader_config config = make_config(0, &host.api);
    ages_host_api future = host.api;
    future.version = AGES_HOST_API_VERSION + 1;
    ages_loader_config bad = config;
    bad.host = &future;
    CHECK(ages_loader_init(&bad) == AGES_ERR_VERSION);
    CHECK(ages_loader_init(&config) == AGES_OK);
    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_OK);
    CHECK(probe_parallel(p) == 0);
    CHECK(ages_loader_close(p) == AGES_OK);
}

void test_host()
{
    static OwnHost host;
    host.api.mem_alloc = aligned_alloc_fn;
    host.api.mem_free = aligned_free_fn;
    host.api.log = OwnHost::log_fn;
    host.space.up.z = 1.0f, host.space.forward.x = 1.0f, host.space.right.y = -1.0f;
    host.space.handedness = AGES_HANDED_RIGHT;
    host.space.meters_per_unit = 1.0f;
    ages_loader_config config = make_config(AGES_LOADER_SHADOW_COPY | AGES_LOADER_DUMP_STATE, &host.api);

    // Half an allocator is refused.
    ages_host_api half = host.api;
    half.mem_free = nullptr;
    ages_loader_config bad = config;
    bad.host = &half;
    CHECK(ages_loader_init(&bad) == AGES_ERR_INVALID_ARG);
    CHECK(ages_loader_set_parallel(nullptr) == AGES_ERR_STATE);  // before init
    CHECK(ages_loader_init(&config) == AGES_OK);
    const ages_host_api moved = host.api;  // same content at a new address
    ages_loader_config again = config;
    again.host = &moved;
    CHECK(ages_loader_init(&again) == AGES_OK);

    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open("counter", Path(LIB("")).p, &p) == AGES_OK);
    populate(p);
    CHECK(host.allocs > 0 && host.live > 0 && host.logs > 0);
    const uint32_t generation = binding(p).generation;
    expect_success(swap(p, Path(LIB("_v2")).p), 1, 2);

    // The config's host gave no fan-out; set_parallel offers one to the open
    // library, a swap keeps it, and null takes it away again.
    CHECK(probe_parallel(p) == 0);
    static FanOut fan;
    fan.workers = 3;
    ages_loader_parallel parallel = {};
    parallel.size = sizeof parallel;
    parallel.version = AGES_LOADER_PARALLEL_VERSION;
    parallel.user = &fan;
    parallel.parallel_for = fan_for;
    parallel.worker_count = fan_workers;
    parallel.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
    ages_loader_parallel broken = parallel;
    broken.parallel_for = nullptr;
    CHECK(ages_loader_set_parallel(&broken) == AGES_ERR_INVALID_ARG);
    CHECK(ages_loader_set_parallel(&parallel) == AGES_OK);
    CHECK(probe_parallel(p) == 3 && fan.calls == 2);  // the probe and its nested call
    char dump[1100];
    snprintf(dump, sizeof dump, "%s/counter-gen%u.agst", g_staging, generation);
    static unsigned char bytes[1 << 14];
    FILE* f = fopen(dump, "rb");
    CHECK(f);
    const size_t size = fread(bytes, 1, sizeof bytes, f);
    fclose(f);
    ages::BlobReader r;
    CHECK(r.open(bytes, size, "counter") == AGES_OK && r.schema() == 1);
    remove(dump);

    const ages_loader_binding was = binding(p);
    expect_success(swap(p, Path(LIB("_v2")).p), 2, 2);
    CHECK(binding(p).ctx != was.ctx && probe_parallel(p) == 3);
    CHECK(ages_loader_set_parallel(nullptr) == AGES_OK);
    fan.calls = 0;
    CHECK(probe_parallel(p) == 0 && fan.calls == 0);
    CHECK(ages_loader_close(p) == AGES_OK);
    CHECK(host.live == 0);  // every block went back to the host allocator
    ages_log_record record;
    CHECK(ages_loader_drain_log(&record, 1) == 0);  // the host's log took them
}

}  // namespace

int main(int argc, char** argv)
{
    CHECK(argc == 4);
    g_dir = argv[2];
    g_staging = argv[3];
    set_env("AGES_TEST_FAIL", nullptr);
    if (strcmp(argv[1], "swap") == 0) test_swap();
    else if (strcmp(argv[1], "keep") == 0) test_keep();
    else if (strcmp(argv[1], "host") == 0) test_host();
    else if (strcmp(argv[1], "hostv1") == 0) test_host_v1();
    else return 2;
    printf("loader %s: all tests passed\n", argv[1]);
    return 0;
}
