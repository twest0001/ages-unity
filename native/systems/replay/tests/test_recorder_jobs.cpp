// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_recorder_jobs.cpp - output bytes do not depend on how encode_range was split or on
// the worker count; per-frame recording cost (AGES own code).
#include "replay_session.hpp"

#include <stdlib.h>

using namespace rt;

#if defined(__SANITIZE_ADDRESS__)
#  define AGES_TEST_SANITIZED 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define AGES_TEST_SANITIZED 1
#  endif
#endif
#ifndef AGES_TEST_SANITIZED
#  define AGES_TEST_SANITIZED 0
#endif

static void set_workers(const char* n) {
#if defined(_WIN32)
    _putenv_s("AGES_TEST_WORKERS", n);
#else
    setenv("AGES_TEST_WORKERS", n, 1);
#endif
}

// Records 16 s of 700 objects (3 blocks of slots) and returns a hash of file and ops.
static uint64_t run(uint32_t mode, uint32_t split_seed) {
    Lib lib;
    lib.open();
    uint64_t h = 0;
    {
        Config c;
        c.objects = 700;
        c.encode_mode = mode;
        c.split_seed = split_seed;
        c.keyframe_interval_s = 4.0;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 480; ++f) { // past the second class at frame 450
            s.step();
            s.drain();
        }
        s.finish();
        h = fnv(s.file.b.data, (size_t)s.file.b.size);
        h = fnv(s.op_log.b.data, (size_t)s.op_log.b.size, h);
        if (mode == 0) {
            const Decoded d = decode(s.file.b.data, s.file.b.size, s.frames);
            T_CHECK(d.ok && d.frames == 480);
        }
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
    return h;
}

static void cost(uint32_t objects, uint32_t mode, uint32_t frames) {
    Lib lib;
    lib.open();
    {
        Config c;
        c.objects = objects;
        c.encode_mode = mode;
        c.extras = false;
        c.churn_permille = 0;
        c.keyframe_interval_s = 1e6; // keyframe 0 only: the steady per-frame cost
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 31; ++f) s.step();
        s.drain();
        s.record_ns = 0;
        for (uint32_t f = 0; f < frames; ++f) {
            s.step();
            s.drain();
        }
        printf("cost: %u objects, end_frame+encode+commit %.3f ms/frame", objects, (double)s.record_ns / frames / 1e6);
        if (mode == 5) printf(", slowest of 8 ranges %.3f ms", (double)s.slowest_range_ns / 1e6);
        printf("\n");
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

int main() {
    set_workers("1");
    const uint64_t reference = run(0, 1);
    T_CHECK(run(1, 1) == reference);
    T_CHECK(run(2, 2) == reference);
    T_CHECK(run(3, 3) == reference);
    set_workers("3");
    T_CHECK(run(3, 4) == reference);
    set_workers("8");
    T_CHECK(run(3, 5) == reference);
    T_CHECK(run(2, 6) == reference);
#if !defined(_WIN32)
    T_CHECK(run(4, 7) == reference);
#endif
    cost(200, 0, 300);
    if (!AGES_TEST_SANITIZED) cost(10000, 5, 100); // timing under a sanitizer says nothing
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_recorder_jobs");
}
