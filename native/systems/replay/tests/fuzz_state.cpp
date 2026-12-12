// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// fuzz_state.cpp - state_load on hostile blobs, then use of whatever loaded (AGES own code,
// MIT). The header's size and CRC are repaired so mutations reach the checks behind them.
#include "ages/ages_replay.h"
#include "test_host.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

AGES_EXTERN_C AGES_EXPORT const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

#define FUZZ_CHECK(c) do { if (!(c)) { fprintf(stderr, "fuzz invariant failed: %s\n", #c); __builtin_trap(); } } while (0)

namespace {

void AGES_CALL no_log(void*, int32_t, const char*, const char*) {}

struct Sink {
    uint8_t* data = nullptr;
    uint64_t size = 0;
    static ages_result AGES_CALL write(void* user, const void* p, uint64_t n) {
        Sink& s = *static_cast<Sink*>(user);
        if (s.size + n > (64u << 20)) return AGES_ERR_OUT_OF_MEMORY;
        uint8_t* grown = static_cast<uint8_t*>(realloc(s.data, (size_t)(s.size + n)));
        if (!grown) return AGES_ERR_OUT_OF_MEMORY;
        s.data = grown;
        if (n) memcpy(s.data + s.size, p, (size_t)n);
        s.size += n;
        return AGES_OK;
    }
};

uint32_t crc32_of(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

void use_recorder(const ages_replay_api* api, ages_plugin_ctx* ctx, ages_replay_recorder h) {
    ages_replay_recorder_stats st = {};
    st.size = sizeof st;
    if (api->get_recorder_stats(ctx, h, &st) != AGES_OK) return;
    Sink snap;
    const ages_writer wr = { &snap, Sink::write };
    api->snapshot(ctx, h, 0.0, 1e12, &wr);
    // Two more frames, far enough ahead that chunks close and keyframes are due.
    for (int i = 0; i < 2; ++i) {
        if (api->begin_frame(ctx, h, 4e9 + 100.0 * i, 1u) != AGES_OK) break;
        const ages_replay_spawn s = { 0xFFFF000000000001ull + (uint64_t)i, 0, 0, 0 };
        uint32_t slot = 0, jobs = 0;
        api->spawn(ctx, h, &s, 1, &slot);
        const ages_replay_event e = { 0, "x", 1, 1, 0, 0 };
        api->add_events(ctx, h, &e, 1);
        if (api->end_frame(ctx, h, AGES_REPLAY_ENDF_INLINE, &jobs) != AGES_OK) break;
    }
    uint32_t n = 0;
    if (api->drain_ops(ctx, h, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL && n <= 4096) {
        ages_replay_write_op* ops = static_cast<ages_replay_write_op*>(calloc(n, sizeof *ops));
        if (ops && api->drain_ops(ctx, h, ops, n, &n) == AGES_OK) {
            uint32_t sum = 0;
            for (uint32_t i = 0; i < n; ++i) sum ^= crc32_of(static_cast<const uint8_t*>(ops[i].data), (size_t)ops[i].size);
            (void)sum;
        }
        free(ops);
    }
    api->finalize(ctx, h);
    free(snap.data);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    ages_host_api host = *test_host();
    host.log = no_log;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_replay_api* api = static_cast<const ages_replay_api*>(desc->api);

    uint8_t* blob = static_cast<uint8_t*>(malloc(size ? size : 1));
    if (!blob) return 0;
    if (size) memcpy(blob, data, size);
    if (size >= sizeof(ages_state_header)) {
        const uint64_t total = size;
        const uint32_t crc = crc32_of(blob + sizeof(ages_state_header), size - sizeof(ages_state_header));
        memcpy(blob + offsetof(ages_state_header, total_size), &total, 8);
        memcpy(blob + offsetof(ages_state_header, crc32), &crc, 4);
    }

    ages_plugin_ctx* ctx = nullptr;
    FUZZ_CHECK(desc->init(&host, &ctx) == AGES_OK);
    if (desc->state_load(ctx, blob, size) == AGES_OK) {
        // What loaded can be saved, and that save loads again.
        Sink saved;
        const ages_writer wr = { &saved, Sink::write };
        if (desc->state_save(ctx, &wr) == AGES_OK) {
            ages_plugin_ctx* second = nullptr;
            FUZZ_CHECK(desc->init(&host, &second) == AGES_OK);
            const ages_result rc = desc->state_load(second, saved.data, saved.size);
            FUZZ_CHECK(rc == AGES_OK || rc == AGES_ERR_OUT_OF_MEMORY);
            desc->shutdown(second);
        }
        free(saved.data);
        // Handles are in the recorder chunks: the first 8 payload bytes.
        size_t at = sizeof(ages_state_header);
        while (at + sizeof(ages_state_chunk) + 8 <= size) {
            ages_state_chunk c;
            memcpy(&c, blob + at, sizeof c);
            if (c.size > size - at - sizeof c) break;
            if (c.tag == AGES_FOURCC('R', 'R', 'E', 'C') && c.size >= 8) {
                ages_replay_recorder h;
                memcpy(&h.id, blob + at + sizeof c, 8);
                use_recorder(api, ctx, h);
            }
            at += sizeof c + (size_t)((c.size + 7) & ~7ull);
        }
    }
    desc->shutdown(ctx);
    free(blob);
    FUZZ_CHECK(test_host_live_bytes() == 0);
    return 0;
}
