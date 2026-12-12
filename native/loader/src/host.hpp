// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Host services: the loader's defaults, the log ring, and the per-image wrapper
// that counts every plugin's live memory.
#ifndef AGES_LOADER_HOST_HPP
#define AGES_LOADER_HOST_HPP

#include "ages/ages_loader.h"
#include "platform.hpp"

namespace ages {
namespace loader {

// The host services in effect: the caller's, with every gap filled by a default.
struct HostState {
    ages_host_api base;  // underlying functions; base.user is the caller's user
    ages_space space;    // our copy
    ages_loader_parallel config_parallel;  // from the config's host, or the serial default
    ages_loader_parallel parallel;         // in effect (ages_loader_set_parallel)
    uint32_t workers_seen;                 // largest worker_count() so far
    ages_log_record* ring;
    uint32_t ring_capacity;
    uint32_t ring_head;   // next record to drain
    uint32_t ring_count;
    uint32_t log_seq;
    plat::SpinLock log_lock;
};

// One per loaded image. `api` is what the plugin receives.
struct Account {
    ages_host_api api;
    HostState* host;
    uint64_t live_bytes;
    uint64_t live_allocs;
    uint64_t peak_bytes;
};

// Fills `state` from the config's host (may be null). Returns AGES_ERR_INVALID_ARG
// for a host struct that cannot be used.
ages_result host_state_init(HostState* state, const ages_host_api* host, uint32_t ring_capacity);
// Null restores config_parallel. The caller updates each live Account::api.flags.
void host_state_set_parallel(HostState* state, const ages_loader_parallel* parallel);
Account* account_create(HostState* state);
void account_destroy(Account* account);  // keeps it if allocations are still live

void log_message(HostState* state, int32_t level, const char* system, const char* message);
void logf(HostState* state, int32_t level, const char* fmt, ...) __attribute__((format(__printf__, 3, 4)));
uint32_t drain_log(HostState* state, ages_log_record* out, uint32_t max);

}  // namespace loader
}  // namespace ages

#endif
