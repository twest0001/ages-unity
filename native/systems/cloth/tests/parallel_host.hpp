// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A parallel_for for the cloth tests: up to 8 pthreads pull chunks from a counter.
#ifndef AGES_CLOTH_TEST_PARALLEL_HOST_HPP
#define AGES_CLOTH_TEST_PARALLEL_HOST_HPP

#include "ages/ages_abi.h"

struct ParallelHost {
    uint32_t workers;   // 1 .. 8
};

void AGES_CALL test_parallel_for(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);

#endif
