// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "host.hpp"

#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

namespace ages {
namespace loader {
namespace {

constexpr uint64_t kBlockMagic = 0x4147455353424C4Bull;  // "AGESSBLK"
constexpr uint64_t kBlockFreed = 0x4147455346524545ull;

// Sits immediately before every pointer a plugin gets.
struct BlockHeader {
    uint64_t magic;
    Account* owner;
    void* raw;  // what the underlying allocator returned
    uint64_t size;
};

/* ---- defaults ------------------------------------------------------------ */

void* AGES_CALL default_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    return plat::aligned_alloc_bytes(size_t(size), size_t(align));
}
void AGES_CALL default_free(void*, void* ptr) { plat::aligned_free_bytes(ptr); }

ages_result AGES_CALL default_write_file(void*, const char* path, const void* data, uint64_t size)
{
    if (!path || (!data && size)) return AGES_ERR_INVALID_ARG;
    FILE* f = plat::open_file(path, "wb");
    if (!f) return AGES_ERR_IO;
    const bool ok = size == 0 || fwrite(data, 1, size_t(size), f) == size_t(size);
    return (fclose(f) == 0 && ok) ? AGES_OK : AGES_ERR_IO;
}

void AGES_CALL default_parallel_for(void*, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    if (!fn) return;
    if (grain == 0) grain = count;
    for (uint32_t begin = 0; begin < count;) {
        const uint32_t end = count - begin > grain ? begin + grain : count;
        fn(fn_user, begin, end, 0);
        begin = end;
    }
}
uint32_t AGES_CALL default_worker_count(void*) { return 1; }
uint64_t AGES_CALL default_time_ns(void*) { return plat::monotonic_ns(); }

/* ---- per-image wrappers: user = Account* --------------------------------- */

void* AGES_CALL account_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    Account* a = static_cast<Account*>(user);
    if (align < 16) align = 16;
    if (size == 0 || (align & (align - 1)) != 0 || align > (1u << 20) || size > (uint64_t(1) << 48)) return nullptr;
    const uint64_t offset = (sizeof(BlockHeader) + align - 1) & ~(align - 1);
    const ages_host_api& base = a->host->base;
    char* raw = static_cast<char*>(base.mem_alloc(base.user, size + offset, align, tag));
    if (!raw) return nullptr;
    char* ptr = raw + offset;
    const BlockHeader header = {kBlockMagic, a, raw, size};
    memcpy(ptr - sizeof header, &header, sizeof header);
    const uint64_t live = __atomic_add_fetch(&a->live_bytes, size, __ATOMIC_RELAXED);
    __atomic_add_fetch(&a->live_allocs, 1, __ATOMIC_RELAXED);
    uint64_t peak = __atomic_load_n(&a->peak_bytes, __ATOMIC_RELAXED);
    while (live > peak &&
           !__atomic_compare_exchange_n(&a->peak_bytes, &peak, live, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
    return ptr;
}

void AGES_CALL account_free(void* user, void* ptr)
{
    if (!ptr) return;
    Account* a = static_cast<Account*>(user);
    BlockHeader header;
    char* at = static_cast<char*>(ptr) - sizeof header;
    memcpy(&header, at, sizeof header);
    if (header.magic != kBlockMagic) {
        log_message(a->host, AGES_LOG_ERROR, "loader",
                    header.magic == kBlockFreed ? "mem_free: double free ignored"
                                                : "mem_free: pointer not from mem_alloc ignored");
        return;
    }
    memcpy(at, &kBlockFreed, sizeof kBlockFreed);
    Account* owner = header.owner;
    __atomic_sub_fetch(&owner->live_bytes, header.size, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&owner->live_allocs, 1, __ATOMIC_RELAXED);
    const ages_host_api& base = owner->host->base;
    base.mem_free(base.user, header.raw);
}

void AGES_CALL account_log(void* user, int32_t level, const char* system, const char* message)
{
    log_message(static_cast<Account*>(user)->host, level, system, message);
}

// A host-supplied reader allocates with the host's own allocator, so its buffer
// is copied into an accounted block that the plugin can mem_free.
ages_result AGES_CALL account_read_file(void* user, const char* path, ages_buffer* out)
{
    if (!path || !out) return AGES_ERR_INVALID_ARG;
    Account* a = static_cast<Account*>(user);
    const ages_host_api& base = a->host->base;
    out->data = nullptr;
    out->size = 0;
    if (base.read_file) {
        ages_buffer theirs = {};
        const ages_result r = base.read_file(base.user, path, &theirs);
        if (r < 0) return r;
        void* copy = account_alloc(a, theirs.size ? theirs.size : 1, 16, AGES_MEM_FILE);
        if (copy && theirs.size) memcpy(copy, theirs.data, size_t(theirs.size));
        if (theirs.data) base.mem_free(base.user, theirs.data);
        if (!copy) return AGES_ERR_OUT_OF_MEMORY;
        out->data = copy;
        out->size = theirs.size;
        return AGES_OK;
    }
    FILE* f = plat::open_file(path, "rb");
    if (!f) return AGES_ERR_NOT_FOUND;
    ages_result r = AGES_ERR_IO;
#if defined(_WIN32)
    const int64_t size = _fseeki64(f, 0, SEEK_END) == 0 ? _ftelli64(f) : -1;
    if (size >= 0 && _fseeki64(f, 0, SEEK_SET) == 0) {
#else
    const int64_t size = fseek(f, 0, SEEK_END) == 0 ? int64_t(ftell(f)) : -1;
    if (size >= 0 && fseek(f, 0, SEEK_SET) == 0) {
#endif
        void* data = account_alloc(a, size ? uint64_t(size) : 1, 16, AGES_MEM_FILE);
        if (!data) {
            r = AGES_ERR_OUT_OF_MEMORY;
        } else if (fread(data, 1, size_t(size), f) == size_t(size)) {
            out->data = data;
            out->size = uint64_t(size);
            r = AGES_OK;
        } else {
            account_free(a, data);
        }
    }
    fclose(f);
    return r;
}

ages_result AGES_CALL account_write_file(void* user, const char* path, const void* data, uint64_t size)
{
    const ages_host_api& base = static_cast<Account*>(user)->host->base;
    return base.write_file(base.user, path, data, size);
}
void AGES_CALL account_parallel_for(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    const ages_loader_parallel& p = static_cast<Account*>(user)->host->parallel;
    p.parallel_for(p.user, count, grain, fn, fn_user);
}
uint32_t AGES_CALL account_worker_count(void* user)
{
    const HostState* h = static_cast<Account*>(user)->host;
    const uint32_t n = h->parallel.worker_count(h->parallel.user);
    return n > h->workers_seen ? n : h->workers_seen;
}
uint64_t AGES_CALL account_time_ns(void* user)
{
    const ages_host_api& base = static_cast<Account*>(user)->host->base;
    return base.time_ns(base.user);
}
void AGES_CALL account_profile_begin(void* user, const char* zone)
{
    const ages_host_api& base = static_cast<Account*>(user)->host->base;
    base.profile_begin(base.user, zone);
}
void AGES_CALL account_profile_end(void* user)
{
    const ages_host_api& base = static_cast<Account*>(user)->host->base;
    base.profile_end(base.user);
}

// Used when the caller supplies no space: right-handed, +Y up, -Z forward, +X
// right, metres (the glTF convention). Hosts should declare their own.
ages_space default_space()
{
    ages_space s = {};
    s.size = sizeof s;
    s.version = AGES_SPACE_VERSION;
    s.up = {0.0f, 1.0f, 0.0f};
    s.forward = {0.0f, 0.0f, -1.0f};
    s.right = {1.0f, 0.0f, 0.0f};
    s.handedness = AGES_HANDED_RIGHT;
    s.meters_per_unit = 1.0f;
    return s;
}

}  // namespace

ages_result host_state_init(HostState* state, const ages_host_api* host, uint32_t ring_capacity)
{
    ages_host_api base = {};
    if (host) {
        if (host->size < offsetof(ages_host_api, mem_alloc)) return AGES_ERR_INVALID_ARG;
        if (host->version < 1 || host->version > AGES_HOST_API_VERSION) return AGES_ERR_VERSION;
        memcpy(&base, host, host->size < sizeof base ? host->size : sizeof base);
        if (host->version < 2) base.flags = 0;
    }
    // An allocator must come as a pair; half of one cannot be mixed with ours.
    if (!base.mem_alloc != !base.mem_free) return AGES_ERR_INVALID_ARG;
    if (!base.mem_alloc) {
        base.mem_alloc = default_alloc;
        base.mem_free = default_free;
        base.read_file = nullptr;  // its buffers could not be released with our allocator
    }
    // base.read_file and base.log stay null when absent: handled by the wrappers.
    if (!base.write_file) base.write_file = default_write_file;
    if (!base.parallel_for || !base.worker_count) {
        base.parallel_for = default_parallel_for;
        base.worker_count = default_worker_count;
        base.flags = 0;  // the serial default is not a per-frame fan-out
    }
    if (!base.time_ns) base.time_ns = default_time_ns;
    if (!base.profile_begin || !base.profile_end) {
        base.profile_begin = nullptr;
        base.profile_end = nullptr;
    }

    ages_space space = default_space();
    if (base.space) {
        if (base.space->size < sizeof space || base.space->version != AGES_SPACE_VERSION) return AGES_ERR_INVALID_ARG;
        memcpy(&space, base.space, sizeof space);
        if (space.handedness != AGES_HANDED_LEFT && space.handedness != AGES_HANDED_RIGHT) return AGES_ERR_INVALID_ARG;
    }

    if (ring_capacity == 0) ring_capacity = 1024;
    if (ring_capacity > (1u << 20)) return AGES_ERR_INVALID_ARG;
    ages_log_record* ring = static_cast<ages_log_record*>(calloc(ring_capacity, sizeof(ages_log_record)));
    if (!ring) return AGES_ERR_OUT_OF_MEMORY;

    memset(state, 0, sizeof *state);
    state->base = base;
    state->space = space;
    state->config_parallel.size = sizeof state->config_parallel;
    state->config_parallel.version = AGES_LOADER_PARALLEL_VERSION;
    state->config_parallel.user = base.user;
    state->config_parallel.parallel_for = base.parallel_for;
    state->config_parallel.worker_count = base.worker_count;
    state->config_parallel.flags = base.flags;
    host_state_set_parallel(state, nullptr);
    state->ring = ring;
    state->ring_capacity = ring_capacity;
    return AGES_OK;
}

void host_state_set_parallel(HostState* state, const ages_loader_parallel* parallel)
{
    state->parallel = parallel ? *parallel : state->config_parallel;
    const uint32_t n = state->parallel.worker_count(state->parallel.user);
    if (n > state->workers_seen) state->workers_seen = n;
}

Account* account_create(HostState* state)
{
    Account* a = static_cast<Account*>(calloc(1, sizeof(Account)));
    if (!a) return nullptr;
    a->host = state;
    ages_host_api& api = a->api;
    api.size = sizeof api;
    api.version = AGES_HOST_API_VERSION;
    api.user = a;
    api.space = &state->space;
    api.mem_alloc = account_alloc;
    api.mem_free = account_free;
    api.log = account_log;
    api.read_file = account_read_file;
    api.write_file = account_write_file;
    api.parallel_for = account_parallel_for;
    api.worker_count = account_worker_count;
    api.time_ns = account_time_ns;
    api.profile_begin = state->base.profile_begin ? account_profile_begin : nullptr;
    api.profile_end = state->base.profile_end ? account_profile_end : nullptr;
    api.flags = state->parallel.flags;
    return a;
}

void account_destroy(Account* account)
{
    // Leaked blocks still point at their account, so it has to outlive them.
    if (account && __atomic_load_n(&account->live_allocs, __ATOMIC_RELAXED) == 0) free(account);
}

void log_message(HostState* state, int32_t level, const char* system, const char* message)
{
    if (!system) system = "";
    if (!message) message = "";
    if (state->base.log) {
        state->base.log(state->base.user, level, system, message);
        return;
    }
    if (!state->ring) return;
    plat::lock(state->log_lock);
    uint32_t slot;
    if (state->ring_count == state->ring_capacity) {  // full: drop the oldest
        slot = state->ring_head;
        state->ring_head = (state->ring_head + 1) % state->ring_capacity;
    } else {
        slot = (state->ring_head + state->ring_count) % state->ring_capacity;
        ++state->ring_count;
    }
    ages_log_record& r = state->ring[slot];
    r.level = level;
    r.seq = state->log_seq++;
    snprintf(r.system, sizeof r.system, "%.*s", int(sizeof r.system - 1), system);
    snprintf(r.message, sizeof r.message, "%.*s", int(sizeof r.message - 1), message);
    plat::unlock(state->log_lock);
}

void logf(HostState* state, int32_t level, const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    log_message(state, level, "loader", buffer);
}

uint32_t drain_log(HostState* state, ages_log_record* out, uint32_t max)
{
    if (!out || !state->ring) return 0;
    plat::lock(state->log_lock);
    uint32_t n = 0;
    while (n < max && state->ring_count > 0) {
        out[n++] = state->ring[state->ring_head];
        state->ring_head = (state->ring_head + 1) % state->ring_capacity;
        --state->ring_count;
    }
    plat::unlock(state->log_lock);
    return n;
}

}  // namespace loader
}  // namespace ages
