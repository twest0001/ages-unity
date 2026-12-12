/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Scenarios drive a system in ages_host_cli the way an engine would.
 *
 * To add one: create hosts/cli/scenarios_<sys>.c that defines
 *     const ages_cli_scenario ages_cli_scenario_<sys> = { "<sys>", ... };
 * CMake finds the file and lists it; no other file needs editing. A scenario
 * uses only the public C APIs (never an epic/ header). */
#ifndef AGES_CLI_SCENARIOS_H
#define AGES_CLI_SCENARIOS_H

#include "ages/ages_loader.h"

typedef struct ages_cli_env {
    ages_loader_binding system;  /* the scenario's system; refreshed every frame */
    const ages_space* space;     /* right-handed, Z-up: deliberately not any one engine's */
    uint32_t frame;              /* 0-based */
    /* Running FNV-1a 64 of whatever the scenario observes (commands, query
     * results). swaptest requires it to match the run without swaps. */
    uint64_t trace;
} ages_cli_env;

/* Fold bytes into env->trace. */
void ages_cli_trace(ages_cli_env* env, const void* data, uint64_t size);

typedef struct ages_cli_scenario {
    const char* system;             /* desc->name it drives */
    /* Other systems it needs, NULL-terminated, or NULL. They are loaded from the
     * folder of the main library (override with --with name=path) and are not
     * swapped. Get them with ages_loader_find + ages_loader_get. */
    const char* const* companions;
    uint64_t state_size;            /* zeroed host-side state, kept across swaps */
    /* Register host-owned assets (templates, tree assets) into `target`. Called
     * before setup and on every new image before its state is loaded. May be NULL. */
    ages_result (*assets)(ages_cli_env* env, void* state, const ages_loader_binding* target);
    ages_result (*setup)(ages_cli_env* env, void* state);   /* once, before frame 0 */
    ages_result (*frame)(ages_cli_env* env, void* state);   /* once per frame */
    void (*teardown)(ages_cli_env* env, void* state);       /* may be NULL; free host memory */
} ages_cli_scenario;

uint32_t ages_cli_scenario_count(void);
const ages_cli_scenario* ages_cli_scenario_at(uint32_t i);
/* "<stem>" of the scenarios_<stem>.c that defines scenario i. A system with
 * several scenarios is reached by stem: swaptest <stem> <libA> <libB>. */
const char* ages_cli_scenario_file(uint32_t i);

#endif
