// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Toy system "counter", built as several libraries:
//   AGES_COUNTER_VERSION 1: N counters.
//   AGES_COUNTER_VERSION 2: adds a per-counter step (new chunk version, migrates v1).
//   AGES_COUNTER_ABI_MAJOR / AGES_COUNTER_NAME: variants the loader must refuse.
// The environment variable AGES_TEST_FAIL=init|load|save|corrupt|leak|system makes the
// matching function misbehave.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ages/core/core.hpp"
#include "ages_counter.h"

#ifndef AGES_COUNTER_VERSION
#define AGES_COUNTER_VERSION 2
#endif
#ifndef AGES_COUNTER_ABI_MAJOR
#define AGES_COUNTER_ABI_MAJOR AGES_ABI_MAJOR
#endif
#ifndef AGES_COUNTER_NAME
#define AGES_COUNTER_NAME "counter"
#endif

struct ages_plugin_ctx {
    ages::Host host;
    ages::HandlePool pool;
    ages::Array<uint64_t> values;  // by slot index
#if AGES_COUNTER_VERSION >= 2
    ages::Array<uint32_t> steps;
#endif
    void* scratch = nullptr;
};

namespace {

constexpr uint32_t kPoolTag = AGES_FOURCC('P', 'O', 'O', 'L');
constexpr uint32_t kCounterTag = AGES_FOURCC('C', 'N', 'T', 'R');

bool failing(const char* what)
{
    const char* v = getenv("AGES_TEST_FAIL");
    return v && strcmp(v, what) == 0;
}

void empty(ages_plugin_ctx* c)
{
    c->pool.clear();
    c->values.clear();
#if AGES_COUNTER_VERSION >= 2
    c->steps.clear();
#endif
}

bool grow(ages_plugin_ctx* c, uint32_t slots)
{
    if (c->values.size() >= slots) return true;
#if AGES_COUNTER_VERSION >= 2
    if (!c->steps.resize(slots)) return false;
#endif
    return c->values.resize(slots);
}

ages_result AGES_CALL counter_create(ages_plugin_ctx* c, ages_counter_id* out)
{
    if (!c || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const uint64_t id = c->pool.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    if (!grow(c, c->pool.slot_count())) {
        c->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t i = ages::HandlePool::index(id);
    c->values[i] = 0;
#if AGES_COUNTER_VERSION >= 2
    c->steps[i] = 1;
#endif
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL counter_destroy(ages_plugin_ctx* c, ages_counter_id id)
{
    if (!c) return AGES_ERR_INVALID_ARG;
    return c->pool.free(id.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL counter_tick(ages_plugin_ctx* c)
{
    if (!c) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < c->pool.size(); ++i) {
        const uint32_t slot = c->pool.index_at(i);
#if AGES_COUNTER_VERSION >= 2
        c->values[slot] += c->steps[slot];
#else
        c->values[slot] += 1;
#endif
    }
    return AGES_OK;
}

ages_result AGES_CALL counter_get(ages_plugin_ctx* c, ages_counter_id id, uint64_t* out)
{
    if (!c || !out) return AGES_ERR_INVALID_ARG;
    if (!c->pool.valid(id.id)) return AGES_ERR_INVALID_HANDLE;
    *out = c->values[ages::HandlePool::index(id.id)];
    return AGES_OK;
}

ages_result AGES_CALL counter_count(ages_plugin_ctx* c, uint32_t* out)
{
    if (!c || !out) return AGES_ERR_INVALID_ARG;
    *out = c->pool.size();
    return AGES_OK;
}

#if AGES_COUNTER_VERSION >= 2
ages_result AGES_CALL counter_set_step(ages_plugin_ctx* c, ages_counter_id id, uint32_t step)
{
    if (!c) return AGES_ERR_INVALID_ARG;
    if (!c->pool.valid(id.id)) return AGES_ERR_INVALID_HANDLE;
    c->steps[ages::HandlePool::index(id.id)] = step;
    return AGES_OK;
}
#endif

ages_result AGES_CALL counter_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const ages::Host host(api);
    if (failing("init")) return AGES_ERR_INTERNAL;
    ages_plugin_ctx* c = host.create<ages_plugin_ctx>();
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    c->host = host;
    c->pool.init(host);
    c->values.init(host);
#if AGES_COUNTER_VERSION >= 2
    c->steps.init(host);
#endif
    c->scratch = host.alloc_bytes(128, 16);
    host.logf(AGES_LOG_INFO, AGES_COUNTER_NAME, "init v%d", AGES_COUNTER_VERSION);
    *out = c;
    return AGES_OK;
}

void AGES_CALL counter_shutdown(ages_plugin_ctx* c)
{
    if (!c) return;
    const ages::Host host = c->host;
    if (!failing("leak")) host.free(c->scratch);
    host.destroy(c);
}

// For "corrupt": forward the blob with one byte flipped.
struct FlipWriter {
    const ages_writer* out;
    ages::Host host;
};
ages_result AGES_CALL flip_write(void* user, const void* data, uint64_t size)
{
    FlipWriter* f = static_cast<FlipWriter*>(user);
    uint8_t* copy = f->host.alloc<uint8_t>(size);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, data, size_t(size));
    copy[size / 2] ^= 0x10;
    const ages_result r = f->out->write(f->out->user, copy, size);
    f->host.free(copy);
    return r;
}

ages_result AGES_CALL counter_state_save(ages_plugin_ctx* c, const ages_writer* out)
{
    if (!c || !out) return AGES_ERR_INVALID_ARG;
    if (failing("save")) return AGES_ERR_INTERNAL;
    ages::BlobWriter w(c->host, AGES_COUNTER_NAME, AGES_COUNTER_VERSION);
    w.begin_chunk(kPoolTag, 1, AGES_CHUNK_REQUIRED);
    c->pool.save(w);
    w.end_chunk();
    const uint32_t slots = c->pool.slot_count();
    w.begin_chunk(kCounterTag, AGES_COUNTER_VERSION, AGES_CHUNK_REQUIRED);
    w.put(slots);
    w.write(c->values.data(), uint64_t(slots) * sizeof(uint64_t));
#if AGES_COUNTER_VERSION >= 2
    w.write(c->steps.data(), uint64_t(slots) * sizeof(uint32_t));
#endif
    w.end_chunk();
    if (failing("corrupt")) {
        FlipWriter flip = {out, c->host};
        const ages_writer flipped = {&flip, flip_write};
        return w.finish(&flipped);
    }
    return w.finish(out);
}

ages_result load_chunks(ages_plugin_ctx* c, const void* blob, uint64_t size)
{
    ages::BlobReader r;
    ages_result res = r.open(blob, size, AGES_COUNTER_NAME);
    if (res < 0) return res;
    if (r.schema() < 1 || r.schema() > AGES_COUNTER_VERSION) return AGES_ERR_VERSION;
    bool pool_seen = false, values_seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == kPoolTag && chunk.version == 1 && !pool_seen) {
            res = c->pool.load(r);
            if (res < 0) return res;
            pool_seen = true;
        } else if (chunk.tag == kCounterTag && chunk.version >= 1 && chunk.version <= AGES_COUNTER_VERSION &&
                   pool_seen && !values_seen) {
            uint32_t slots = 0;
            if (r.get(&slots) < 0 || slots != c->pool.slot_count()) return AGES_ERR_CORRUPT_DATA;
            res = r.read_array(&c->values, slots);
            if (res < 0) return res;
#if AGES_COUNTER_VERSION >= 2
            if (chunk.version >= 2) {
                res = r.read_array(&c->steps, slots);
                if (res < 0) return res;
            } else {  // v1 had no step
                if (!c->steps.resize(slots)) return AGES_ERR_OUT_OF_MEMORY;
                for (uint32_t& step : c->steps) step = 1;
            }
#endif
            values_seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return pool_seen && values_seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result AGES_CALL counter_state_load(ages_plugin_ctx* c, const void* blob, uint64_t size)
{
    if (!c || !blob) return AGES_ERR_INVALID_ARG;
    empty(c);
    if (failing("load")) return AGES_ERR_INTERNAL;
    if (failing("system")) return AGES_ERR_SYSTEM_FIRST - 1;  // a system-specific code
    const ages_result r = load_chunks(c, blob, size);
    if (r < 0) empty(c);
    return r;
}

// "probe_services": use every host service once, for the loader tests. Reads the
// file named by AGES_TEST_FILE, writes it back to "<file>.out" and returns its size.
void AGES_CALL probe_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    for (uint32_t i = begin; i < end; ++i) __atomic_add_fetch(static_cast<uint64_t*>(user), i, __ATOMIC_RELAXED);
}
ages_result probe_services(ages_plugin_ctx* c, int64_t* out)
{
    const ages_host_api* h = c->host.api();
    void* aligned = h->mem_alloc(h->user, 100, 256, AGES_MEM_TEMP);
    const bool aligned_ok = aligned && (reinterpret_cast<uintptr_t>(aligned) & 255u) == 0;
    h->mem_free(h->user, aligned);
    if (!aligned_ok) return AGES_ERR_INTERNAL;

    uint64_t sum = 0;
    h->parallel_for(h->user, 1000, 7, probe_range, &sum);
    const uint64_t t0 = h->time_ns(h->user);
    if (sum != 499500 || h->worker_count(h->user) < 1 || h->time_ns(h->user) < t0) return AGES_ERR_INTERNAL;

    const char* path = getenv("AGES_TEST_FILE");
    if (!path) return AGES_ERR_NOT_FOUND;
    ages_buffer file = {};
    ages_result r = h->read_file(h->user, path, &file);
    if (r < 0) return r;
    char out_path[1024];
    const size_t n = strlen(path);
    if (n + 5 > sizeof out_path) r = AGES_ERR_INVALID_ARG;
    else {
        memcpy(out_path, path, n);
        memcpy(out_path + n, ".out", 5);
        r = h->write_file(h->user, out_path, file.data, file.size);
    }
    *out = int64_t(file.size);
    h->mem_free(h->user, file.data);
    return r;
}

// "probe_parallel": a fan-out the way a MAIN call does one. Every item must run
// exactly once, on a worker below worker_count(); a nested call must complete too.
// Returns worker_count() if the host offers a per-frame fan-out, else 0.
struct Fan {
    const ages_host_api* host;
    uint32_t workers;
    uint32_t bad;
    uint32_t nested;
    uint8_t hits[1000];
};
void AGES_CALL nested_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    __atomic_add_fetch(&static_cast<Fan*>(user)->nested, end - begin, __ATOMIC_RELAXED);
}
void AGES_CALL fan_range(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    Fan* f = static_cast<Fan*>(user);
    if (worker >= f->workers || end > sizeof f->hits) {
        __atomic_store_n(&f->bad, 1u, __ATOMIC_RELAXED);
        return;
    }
    for (uint32_t i = begin; i < end; ++i) __atomic_add_fetch(&f->hits[i], 1, __ATOMIC_RELAXED);
    if (begin == 0) f->host->parallel_for(f->host->user, 100, 8, nested_range, f);
}
ages_result probe_parallel(ages_plugin_ctx* c, int64_t* out)
{
    const ages_host_api* h = c->host.api();
    Fan fan = {};
    fan.host = h;
    fan.workers = h->worker_count(h->user);
    h->parallel_for(h->user, uint32_t(sizeof fan.hits), 16, fan_range, &fan);
    if (fan.bad || fan.nested != 100) return AGES_ERR_INTERNAL;
    for (const uint8_t hit : fan.hits)
        if (hit != 1) return AGES_ERR_INTERNAL;
    *out = c->host.frame_parallel() ? int64_t(fan.workers) : 0;
    return AGES_OK;
}

ages_result AGES_CALL counter_query(ages_plugin_ctx* c, const char* key, int64_t* out)
{
    if (!c || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "probe_services") == 0) return probe_services(c, out);
    if (strcmp(key, "probe_parallel") == 0) return probe_parallel(c, out);
    if (strcmp(key, "version") != 0) return AGES_ERR_NOT_FOUND;
    *out = AGES_COUNTER_VERSION;
    return AGES_OK;
}

const ages_counter_api kApi = {
#if AGES_COUNTER_VERSION >= 2
    sizeof(ages_counter_api), 1,
#else
    offsetof(ages_counter_api, set_step), 0,
#endif
    counter_create, counter_destroy, counter_tick, counter_get, counter_count,
#if AGES_COUNTER_VERSION >= 2
    counter_set_step,
#else
    nullptr,
#endif
};

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION,
    AGES_COUNTER_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_COUNTER_NAME, "counter test plugin",
    1, AGES_COUNTER_VERSION >= 2 ? 1 : 0,
    AGES_COUNTER_VERSION, 1,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    counter_init, counter_shutdown, counter_state_save, counter_state_load, counter_query,
    &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(counter)
{
    // The ABI-mismatch variant answers anyway, so the loader's own check is exercised.
    return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr;
}
