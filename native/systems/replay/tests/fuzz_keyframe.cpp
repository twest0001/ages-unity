// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// fuzz_keyframe.cpp - apply_keyframe on a keyframe and the one after it, as a player does
// (AGES own code, MIT). Input: u32 length of the first payload, the payload, the second.
#include "replay_internal.hpp"
#include "test_host.h"

using namespace ages::replay;

#define FUZZ_CHECK(c) do { if (!(c)) { fprintf(stderr, "fuzz invariant failed: %s\n", #c); __builtin_trap(); } } while (0)

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    test_host_quiet(1);
    if (size < 4) return 0;
    uint32_t first = 0;
    memcpy(&first, data, 4);
    data += 4;
    size -= 4;
    if (first > size) first = (uint32_t)size;
    Image img, copy;
    FUZZ_CHECK(img.init(test_host(), 256, 4u << 20) == AGES_OK);
    FUZZ_CHECK(copy.init(test_host(), 256, 0) == AGES_OK);
    if (apply_keyframe(img, data, first, nullptr, nullptr) == AGES_OK &&
        (first == size || apply_keyframe(img, data + first, size - first, nullptr, nullptr) == AGES_OK)) {
        // What a reader holds can be written out and read back unchanged.
        Buf a, b;
        a.host = b.host = test_host();
        ages_replay_keyframe_prefix p = {};
        if (write_keyframe(img, AGES_REPLAY_KEYF_FULL, p, 0, "s", a) == AGES_OK) {
            FUZZ_CHECK(apply_keyframe(copy, a.data, a.size, nullptr, nullptr) == AGES_OK);
            FUZZ_CHECK(write_keyframe(copy, AGES_REPLAY_KEYF_FULL, p, 0, "s", b) == AGES_OK);
            FUZZ_CHECK(a.size == b.size && memcmp(a.data, b.data, (size_t)a.size) == 0);
        }
        a.release();
        b.release();
    }
    img.release();
    copy.release();
    FUZZ_CHECK(test_host_live_bytes() == 0);
    return 0;
}
