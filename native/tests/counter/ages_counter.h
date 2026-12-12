/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The toy "counter" system used to test the loader and the CLI host. */
#ifndef AGES_COUNTER_H
#define AGES_COUNTER_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

AGES_DEFINE_HANDLE(ages_counter_id);

typedef struct ages_counter_api {
    uint32_t size; uint32_t version;
    /* MAIN */
    ages_result (AGES_CALL *create)(ages_plugin_ctx* ctx, ages_counter_id* out_id);
    /* MAIN */
    ages_result (AGES_CALL *destroy)(ages_plugin_ctx* ctx, ages_counter_id id);
    /* MAIN: every live counter += its step (1 until set_step). */
    ages_result (AGES_CALL *tick)(ages_plugin_ctx* ctx);
    /* READ */
    ages_result (AGES_CALL *get)(ages_plugin_ctx* ctx, ages_counter_id id, uint64_t* out_value);
    /* READ */
    ages_result (AGES_CALL *count)(ages_plugin_ctx* ctx, uint32_t* out_count);
    /* MAIN. api_minor 1 (check `size`). */
    ages_result (AGES_CALL *set_step)(ages_plugin_ctx* ctx, ages_counter_id id, uint32_t step);
} ages_counter_api;

AGES_END_C

#endif
