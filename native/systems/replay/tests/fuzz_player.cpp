// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// fuzz_player.cpp - a whole hostile file through a player (AGES own code, MIT). The last 16
// input bytes script the source, the advances and seeks; the rest is the file. Checksums are
// repaired so mutations reach the checks behind them. The player must neither crash nor use
// more than its budget (+ 1 MiB).
#include "replay_test_util.hpp"

#include "ages/ages_replay.h"

AGES_EXTERN_C AGES_EXPORT const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

using namespace rt;

namespace {

#define FUZZ_CHECK(c) do { if (!(c)) { fprintf(stderr, "fuzz invariant failed: %s\n", #c); __builtin_trap(); } } while (0)

constexpr size_t kScript = 16;
constexpr uint64_t kBudget = 4u << 20;

void AGES_CALL no_log(void*, int32_t, const char*, const char*) {}

void repair(uint8_t* f, size_t size) {
    if (size < 256) return;
    const uint32_t c = crc32(f, 200);
    memcpy(f + 200, &c, 4);
    for (uint64_t at = 256; at + 40 <= size;) {
        ages_replay_chunk_header h;
        memcpy(&h, f + at, sizeof h);
        if (h.disk_size > size - at - 40) break;
        h.crc32 = crc32(f + at + 40, h.disk_size);
        memcpy(f + at, &h, sizeof h);
        at += 40 + pad8(h.disk_size);
    }
}

struct Use {
    const ages_replay_api* api;
    ages_plugin_ctx* ctx;
    ages_replay_player p;
    const uint8_t* file;
    size_t size;
    uint64_t base;
    bool pulled;

    void within_budget() const { FUZZ_CHECK(test_host_live_bytes() - base <= kBudget + (1u << 20)); }

    void serve() const {
        if (!pulled) return;
        for (int round = 0; round < 4; ++round) {
            ages_replay_read_request req[16];
            uint32_t n = 0;
            if (api->get_requests(ctx, p, req, 16, &n) != AGES_OK || !n) return;
            for (uint32_t i = 0; i < n; ++i) {
                const uint64_t have = req[i].offset < size ? size - req[i].offset : 0;
                static const uint8_t none = 0;
                api->provide(ctx, p, req[i].id, have ? file + req[i].offset : &none,
                             have < req[i].size ? have : req[i].size);
                within_budget();
            }
        }
    }

    // Everything a host could ask after a call.
    void look() const {
        ages_replay_player_state st = {};
        st.size = sizeof st;
        FUZZ_CHECK(api->get_state(ctx, p, &st) == AGES_OK);
        ages_replay_change changes[64];
        uint32_t n = 0;
        if (api->get_changes(ctx, p, changes, 64, &n) == AGES_OK) {
            uint32_t last = 0;
            for (uint32_t i = 0; i < n; ++i) {
                const ages_replay_change& c = changes[i];
                FUZZ_CHECK(c.kind >= 1 && c.kind <= 3);
                const uint32_t rank = c.kind == AGES_REPLAY_CHANGE_DESPAWN ? 0 : c.kind;
                FUZZ_CHECK(rank >= last);
                last = rank;
                if (c.kind == AGES_REPLAY_CHANGE_DESPAWN) continue;
                ages_replay_class_info info;
                ages_replay_channel_desc ch[64];
                if (api->get_class(ctx, p, c.class_index, &info, ch, 64) != AGES_OK) continue;
                for (uint32_t k = 0; k < info.channel_count && k < 8; ++k) {
                    static uint8_t v[1u << 16];
                    uint32_t len = 0;
                    api->read_value(ctx, p, c.slot, k, v, sizeof v, &len);
                    ages_view view = {};
                    view.data = v;
                    view.stride = ch[k].size;
                    view.count = 1;
                    if (ch[k].size <= sizeof v) api->sample_channel(ctx, p, c.class_index, k, &c.slot, 1, &view);
                }
            }
        }
        ages_replay_event_out ev[64];
        if (api->get_events(ctx, p, ev, 64, &n) == AGES_OK) {
            uint64_t sum = 0;
            for (uint32_t i = 0; i < n; ++i)
                for (uint32_t k = 0; k < ev[i].size; ++k) sum += static_cast<const uint8_t*>(ev[i].data)[k];
            volatile uint64_t keep = sum;
            (void)keep;
        }
        within_budget();
    }

    void extras() const {
        ages_replay_info info = {};
        info.size = sizeof info;
        api->get_info(ctx, p, &info);
        char text[256];
        uint32_t len = 0;
        for (uint32_t what = 1; what <= 6; ++what)
            for (uint32_t i = 0; i < 4; ++i) api->get_text(ctx, p, what, i, text, sizeof text, &len);
        double times[64];
        api->get_keyframe_times(ctx, p, times, 64, &len);
        ages_replay_marker_info markers[16];
        uint32_t n = 0;
        if (api->get_markers(ctx, p, nullptr, markers, 16, &n) == AGES_OK)
            for (uint32_t i = 0; i < n; ++i) {
                static uint8_t data[4096];
                uint64_t size_out = 0;
                api->read_marker_data(ctx, p, markers[i].index, data, sizeof data, &size_out);
            }
        within_budget();
    }
};

void run(const uint8_t* file, size_t size, const uint8_t* script) {
    ages_host_api host = *test_host();
    host.log = no_log;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    ages_plugin_ctx* ctx = nullptr;
    FUZZ_CHECK(desc->init(&host, &ctx) == AGES_OK);
    const ages_replay_api* api = static_cast<const ages_replay_api*>(desc->api);

    ages_replay_player_desc d = {};
    d.size = sizeof d;
    d.version = AGES_REPLAY_PLAYER_DESC_VERSION;
    d.source = (script[0] & 1) ? AGES_REPLAY_SOURCE_REQUESTS : AGES_REPLAY_SOURCE_MEMORY;
    d.flags = (script[0] & 2) ? AGES_REPLAY_PLAYF_LOOP : 0u;
    d.memory_budget_bytes = kBudget;
    d.max_objects = 256;
    d.max_fast_forward_ms = (script[0] & 4) ? 0.001 : 0.0;
    d.source_size = (script[0] & 8) ? size : 0;

    Use u = { api, ctx, {}, file, size, test_host_live_bytes(), d.source == AGES_REPLAY_SOURCE_REQUESTS };
    FUZZ_CHECK(api->create_player(ctx, &d, &u.p) == AGES_OK);
    if (!u.pulled && size) api->set_source_memory(ctx, u.p, file, size, (script[0] & 16) ? AGES_REPLAY_MEMF_COPY : 0u);
    // The copy of the file is the host's choice, not part of the playback budget.
    if (!u.pulled && (script[0] & 16)) u.base += size;

    for (int i = 0; i < 4; ++i) {
        u.serve();
        api->advance(ctx, u.p, 0.0);
        u.look();
    }
    for (size_t i = 1; i < kScript; ++i) {
        const uint8_t b = script[i];
        u.serve();
        switch (b % 6) {
        case 0: api->advance(ctx, u.p, (b >> 3) / 100.0); break;
        case 1: api->advance(ctx, u.p, (b >> 3) * 1.0); break;
        case 2: api->seek(ctx, u.p, (b >> 3) / 8.0); break;
        case 3: api->seek(ctx, u.p, (b >> 3) * 4.0); break;
        case 4: api->jump_to_live(ctx, u.p); break;
        default: u.extras(); break;
        }
        u.look();
    }
    u.extras();
    desc->shutdown(ctx);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < kScript || size > (1u << 18)) return 0;
    const size_t n = size - kScript;
    // An exact-size copy, so the sanitizer catches any read past the file.
    uint8_t* file = static_cast<uint8_t*>(malloc(n ? n : 1));
    if (!file) return 0;
    if (n) memcpy(file, data, n);
    repair(file, n);
    const uint64_t before = test_host_live_bytes();
    run(file, n, data + n);
    FUZZ_CHECK(test_host_live_bytes() == before);
    free(file);
    return 0;
}
