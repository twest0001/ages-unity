/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_host_cli's parallel_for: every item once, worker indices in range and
 * never shared by two running ranges, more than one thread used, and nested or
 * concurrent callers still complete. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parallel.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

#define ITEMS 1000u
#define WORKERS 4u

typedef struct job {
    ages_cli_pool* pool;
    uint8_t hits[ITEMS];
    int active[WORKERS]; /* ranges running now, per worker index */
    int used[WORKERS];
    int rendezvous; /* ranges wait for a second thread to arrive */
    int arrived;
    int nest;
} job;

static void AGES_CALL leaf(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    uint32_t* sum = (uint32_t*)user; /* nested ranges run on this thread only */
    (void)worker;
    *sum += end - begin;
}

static void AGES_CALL range(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    job* j = (job*)user;
    CHECK(worker < WORKERS && begin < end && end <= ITEMS);
    CHECK(__atomic_add_fetch(&j->active[worker], 1, __ATOMIC_SEQ_CST) == 1);
    __atomic_store_n(&j->used[worker], 1, __ATOMIC_SEQ_CST);
    if (j->rendezvous) {
        __atomic_add_fetch(&j->arrived, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&j->arrived, __ATOMIC_SEQ_CST) < 2) {}
    }
    for (uint32_t i = begin; i < end; ++i) __atomic_add_fetch(&j->hits[i], 1, __ATOMIC_RELAXED);
    if (j->nest) {
        uint32_t sum = 0; /* unsynchronised: a parallel nested run would race */
        ages_cli_parallel_for(j->pool, 64, 4, leaf, &sum);
        CHECK(sum == 64);
    }
    __atomic_sub_fetch(&j->active[worker], 1, __ATOMIC_SEQ_CST);
}

static void run(job* j, uint32_t count, uint32_t grain)
{
    memset(j->hits, 0, sizeof j->hits);
    j->arrived = 0;
    ages_cli_parallel_for(j->pool, count, grain, range, j);
    for (uint32_t i = 0; i < ITEMS; ++i) CHECK(j->hits[i] == (i < count));
}

static void* other_thread(void* arg)
{
    for (int i = 0; i < 200; ++i) run((job*)arg, ITEMS, 7);
    return 0;
}

int main(void)
{
    CHECK(!ages_cli_pool_create(0) && !ages_cli_pool_create(AGES_CLI_MAX_WORKERS + 1));
    ages_cli_pool_destroy(0);
    ages_cli_pool* pool = ages_cli_pool_create(WORKERS);
    CHECK(pool && ages_cli_pool_workers(pool) == WORKERS);

    static job a, b;
    a.pool = b.pool = pool;
    run(&a, 0, 1);
    run(&a, 1, 0);
    run(&a, ITEMS, 0);
    run(&a, ITEMS, 2000);
    for (int i = 0; i < 500; ++i) run(&a, ITEMS, 1 + (uint32_t)i % 13);

    a.rendezvous = 1; /* only finishes if two threads run ranges at once */
    run(&a, ITEMS, 100);
    a.rendezvous = 0;
    int used = 0;
    for (uint32_t i = 0; i < WORKERS; ++i) used += a.used[i];
    CHECK(used >= 2);

    a.nest = 1;
    run(&a, ITEMS, 25);
    a.nest = 0;

    /* Two callers at once: one gets the pool, the other runs serially. Each has
     * its own job, so worker index 0 may be in use by both. */
    pthread_t t;
    CHECK(pthread_create(&t, 0, other_thread, &b) == 0);
    for (int i = 0; i < 200; ++i) run(&a, ITEMS, 11);
    CHECK(pthread_join(t, 0) == 0);

    ages_cli_pool_destroy(pool);
    ages_cli_pool* serial = ages_cli_pool_create(1);
    a.pool = serial;
    run(&a, ITEMS, 10);
    ages_cli_pool_destroy(serial);
    printf("cli parallel_for: all tests passed\n");
    return 0;
}
