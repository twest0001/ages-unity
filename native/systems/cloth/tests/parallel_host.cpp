// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// `user` is the host's user pointer; the pool size comes from the global below so
// the same pointer can stay the allocator's.
#include <pthread.h>

#include "parallel_host.hpp"

namespace {

struct Job {
    ages_range_fn fn;
    void* user;
    uint32_t count, grain;
    uint32_t next;
};
struct Worker {
    Job* job;
    uint32_t index;
};

void* run(void* arg)
{
    const Worker& w = *static_cast<const Worker*>(arg);
    Job& j = *w.job;
    for (;;) {
        const uint32_t begin = __atomic_fetch_add(&j.next, j.grain, __ATOMIC_RELAXED);
        if (begin >= j.count) return nullptr;
        const uint32_t end = j.count - begin < j.grain ? j.count : begin + j.grain;
        j.fn(j.user, begin, end, w.index);
    }
}

}  // namespace

uint32_t g_test_workers = 8;

void AGES_CALL test_parallel_for(void*, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    Job job = {fn, fn_user, count, grain ? grain : 1, 0};
    pthread_t threads[8];
    Worker workers[8];
    const uint32_t n = g_test_workers < 1 ? 1 : (g_test_workers > 8 ? 8 : g_test_workers);
    uint32_t started = 0;
    for (; started + 1 < n; ++started) {
        workers[started + 1] = Worker{&job, started + 1};
        if (pthread_create(&threads[started], nullptr, run, &workers[started + 1]) != 0) break;
    }
    workers[0] = Worker{&job, 0};
    run(&workers[0]);
    for (uint32_t i = 0; i < started; ++i) pthread_join(threads[i], nullptr);
}
