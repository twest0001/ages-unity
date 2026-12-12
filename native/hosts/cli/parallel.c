/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
#include "parallel.h"

#include <pthread.h>
#include <stdlib.h>

typedef struct worker {
    ages_cli_pool* pool;
    pthread_t thread;
    uint32_t index;
} worker;

struct ages_cli_pool {
    pthread_mutex_t lock;
    pthread_cond_t wake, done;
    uint32_t workers; /* the caller is worker 0 */
    /* The current job, all under `lock`. */
    ages_range_fn fn;
    void* fn_user;
    uint32_t count, grain, next;
    uint32_t running; /* pool threads inside the job */
    uint64_t job;
    int busy, quit;
    worker threads[AGES_CLI_MAX_WORKERS];
};

static __thread uint32_t t_depth;  /* >0 inside a parallel_for fn */
static __thread uint32_t t_worker; /* this thread's index; 0 outside the pool */

/* Takes ranges until none are left. Entered and left with the lock held. */
static void run_ranges(ages_cli_pool* p, uint32_t index)
{
    while (p->next < p->count) {
        const uint32_t begin = p->next;
        const uint32_t end = p->count - begin > p->grain ? begin + p->grain : p->count;
        p->next = end;
        const ages_range_fn fn = p->fn;
        void* user = p->fn_user;
        pthread_mutex_unlock(&p->lock);
        ++t_depth;
        fn(user, begin, end, index);
        --t_depth;
        pthread_mutex_lock(&p->lock);
    }
}

static void* worker_main(void* arg)
{
    worker* w = (worker*)arg;
    ages_cli_pool* p = w->pool;
    uint64_t seen = 0;
    t_worker = w->index;
    pthread_mutex_lock(&p->lock);
    for (;;) {
        while (!p->quit && (!p->busy || p->job == seen)) pthread_cond_wait(&p->wake, &p->lock);
        if (p->quit) break;
        seen = p->job;
        ++p->running;
        run_ranges(p, w->index);
        if (--p->running == 0) pthread_cond_signal(&p->done);
    }
    pthread_mutex_unlock(&p->lock);
    return 0;
}

ages_cli_pool* ages_cli_pool_create(uint32_t workers)
{
    if (workers < 1 || workers > AGES_CLI_MAX_WORKERS) return 0;
    ages_cli_pool* p = (ages_cli_pool*)calloc(1, sizeof *p);
    if (!p) return 0;
    pthread_mutex_init(&p->lock, 0);
    pthread_cond_init(&p->wake, 0);
    pthread_cond_init(&p->done, 0);
    p->workers = 1;
    for (uint32_t i = 1; i < workers; ++i) {
        worker* w = &p->threads[i];
        w->pool = p;
        w->index = i;
        if (pthread_create(&w->thread, 0, worker_main, w) != 0) break;
        p->workers = i + 1;
    }
    return p;
}

void ages_cli_pool_destroy(ages_cli_pool* p)
{
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    p->quit = 1;
    pthread_cond_broadcast(&p->wake);
    pthread_mutex_unlock(&p->lock);
    for (uint32_t i = 1; i < p->workers; ++i) pthread_join(p->threads[i].thread, 0);
    pthread_cond_destroy(&p->done);
    pthread_cond_destroy(&p->wake);
    pthread_mutex_destroy(&p->lock);
    free(p);
}

uint32_t ages_cli_pool_workers(const ages_cli_pool* p) { return p->workers; }

void AGES_CALL ages_cli_parallel_for(void* pool, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    ages_cli_pool* p = (ages_cli_pool*)pool;
    if (!fn || count == 0) return;
    if (grain == 0) {
        grain = count / (p->workers * 4u);
        if (grain == 0) grain = 1;
    }
    if (t_depth == 0 && count > grain && p->workers > 1) {
        pthread_mutex_lock(&p->lock);
        if (!p->busy) {
            p->fn = fn;
            p->fn_user = fn_user;
            p->count = count;
            p->grain = grain;
            p->next = 0;
            p->busy = 1;
            ++p->job;
            pthread_cond_broadcast(&p->wake);
            run_ranges(p, 0);
            while (p->running > 0) pthread_cond_wait(&p->done, &p->lock);
            p->busy = 0;
            pthread_mutex_unlock(&p->lock);
            return;
        }
        pthread_mutex_unlock(&p->lock);
    }
    for (uint32_t begin = 0; begin < count;) {
        const uint32_t end = count - begin > grain ? begin + grain : count;
        ++t_depth;
        fn(fn_user, begin, end, t_worker);
        --t_depth;
        begin = end;
    }
}
