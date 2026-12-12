/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_host_cli's parallel_for: a persistent thread pool. The host owns the
 * threads; the libraries it loads own none (ages_abi.h parallel_for). */
#ifndef AGES_CLI_PARALLEL_H
#define AGES_CLI_PARALLEL_H

#include "ages/ages_abi.h"

#define AGES_CLI_MAX_WORKERS 64u

typedef struct ages_cli_pool ages_cli_pool;

/* `workers` counts the calling thread, so 1 starts no thread. Null on failure. */
ages_cli_pool* ages_cli_pool_create(uint32_t workers);
void ages_cli_pool_destroy(ages_cli_pool* pool); /* no call may be running; null is allowed */
uint32_t ages_cli_pool_workers(const ages_cli_pool* pool);

/* The ages_host_api callbacks, with `pool` as the user pointer or the first
 * argument. Nested calls, and calls while another thread is using the pool, run
 * serially on the calling thread. */
void AGES_CALL ages_cli_parallel_for(void* pool, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);

#endif
