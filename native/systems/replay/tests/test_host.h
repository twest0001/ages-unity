/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* test_host.h - a minimal ages_host_api for replay unit tests and fuzzers (AGES own code).
 * Tracks the live bytes per allocation tag so tests can assert "no leaks". Usable from C and C++. */
#ifndef AGES_REPLAY_TEST_HOST_H
#define AGES_REPLAY_TEST_HOST_H

#include "ages/ages_abi.h"
#include <stdio.h>

AGES_BEGIN_C

/* Host with Y up, Z forward, X right, left-handed, metres. Workers
 * default to 4 (env AGES_TEST_WORKERS). parallel_for runs serially in index order. */
const ages_host_api* test_host(void);
/* Same, but with a Z-up right-handed space (to test space mismatch handling). */
const ages_host_api* test_host_zup(void);
uint64_t test_host_live_bytes(void);       /* all tags */
uint64_t test_host_alloc_count(void);
void     test_host_fail_alloc_after(int64_t n); /* -1 = never; for out-of-memory tests */
void     test_host_quiet(int quiet);       /* 1 = drop DEBUG/INFO log lines */

extern int t_failures;
#define T_CHECK(c) do { if (!(c)) { fprintf(stderr, "AGES-FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++t_failures; } } while (0)
#define T_CHECK_OK(r) T_CHECK((r) == AGES_OK)
/* Prints "AGES-PASS <name>" or "AGES-FAIL <name> (<n> checks)" and returns the exit code. */
int t_finish(const char* name);

AGES_END_C

#endif
