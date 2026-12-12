// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_end_to_end.cpp - record, finalize, inspect, play, seek and loop a session of 1000
// objects (10 minutes; 1 minute under sanitizers), and report the timings of DESIGN 14
// (AGES own code, MIT).
#include "player_world.hpp"

#include <map>

#if defined(__SANITIZE_ADDRESS__)
#define PW_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PW_SANITIZED 1
#endif
#endif
#ifndef PW_SANITIZED
#define PW_SANITIZED 0
#endif

namespace {

using namespace pw;

uint64_t now_ns() { return test_host()->time_ns(test_host()->user); }
double ms_since(uint64_t t0) { return (double)(now_ns() - t0) / 1e6; }

// What a host keeps: key -> (slot, class), from the change lists.
struct Mirror {
    Lib& lib;
    ages_replay_player p = {};
    std::map<uint64_t, std::pair<uint32_t, uint32_t>> held;
    explicit Mirror(Lib& l) : lib(l) {}

    bool follow() {
        for (const ages_replay_change& c : changes_of(lib, p)) {
            if (c.kind == AGES_REPLAY_CHANGE_DESPAWN) {
                PW_REQUIRE(held.erase(c.key) == 1);
            } else if (c.kind == AGES_REPLAY_CHANGE_SPAWN) {
                PW_REQUIRE(held.emplace(c.key, std::make_pair(c.slot, c.class_index)).second);
            } else {
                auto it = held.find(c.key);
                PW_REQUIRE(it != held.end() && it->second.first == c.slot);
            }
        }
        PW_REQUIRE(player_state(lib, p).live_objects == held.size());
        return true;
    }

    // advance() or seek() until it is done, keeping the mirror.
    bool step(ages_result r) {
        for (int i = 0; r == AGES_REPLAY_PENDING && i < 100000; ++i) r = lib.api->advance(lib.ctx, p, 0.0);
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_ENDED);
        return follow();
    }

    uint64_t hash() {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const auto& kv : held) {
            uint32_t slot = kv.second.first, n = 0;
            h = fnv(&kv.first, 8, h);
            ages_transform t;
            T_CHECK_OK(lib.api->read_value(lib.ctx, p, slot, kChTr, &t, sizeof t, &n));
            float f[10];
            floats_of(t, f);
            h = fnv(f, sizeof f, h);
            uint8_t v[kTextMax];
            T_CHECK_OK(lib.api->read_value(lib.ctx, p, slot, kChData, v, sizeof v, &n));
            h = fnv(v, n, h);
        }
        return h;
    }

    bool open(const std::vector<uint8_t>& file, uint32_t flags, double* load_ms) {
        ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_MEMORY);
        d.flags = flags;
        PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
        const uint64_t t0 = now_ns();
        PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p, file.data(), file.size(), 0) == AGES_OK);
        const ages_result r = lib.api->advance(lib.ctx, p, 0.0);
        if (load_ms) *load_ms = ms_since(t0);
        return step(r);
    }
};

bool run() {
    Lib lib;
    lib.open();
    Config cfg;
    cfg.objects = 1000;
    cfg.frames = PW_SANITIZED ? 1800 : 18000;
    cfg.keyframe_interval_s = 10;
    cfg.full_every = 0; // the default chain
    cfg.shadow = false;
    World w(lib, cfg);
    uint64_t t0 = now_ns();
    w.record();
    const double record_ms = ms_since(t0);
    PW_REQUIRE(lib.api->destroy_recorder(lib.ctx, w.rec) == AGES_OK);

    ages_replay_info info = {};
    info.size = sizeof info;
    PW_REQUIRE(lib.api->inspect(lib.ctx, w.file.data(), w.file.size(), &info) == AGES_OK);
    const double length = (double)frame_time_us(cfg.frames - 1) / 1e6;
    PW_REQUIRE(fabs(info.duration_s - length) < 1e-6 && info.marker_count == w.markers);
    PW_REQUIRE(info.keyframe_count >= (uint32_t)(length / 10));

    const uint64_t bytes_before = test_host_live_bytes();
    Mirror a(lib);
    double load_ms = 0;
    PW_REQUIRE(a.open(w.file, 0, &load_ms));
    PW_REQUIRE(a.held.size() == cfg.objects);

    // Play half a minute at 60 Hz.
    std::vector<double> costs;
    uint64_t peak = 0;
    for (int i = 0; i < 1800; ++i) {
        t0 = now_ns();
        const ages_result r = lib.api->advance(lib.ctx, a.p, 1.0 / 60.0);
        costs.push_back(ms_since(t0));
        PW_REQUIRE(r == AGES_OK);
        PW_REQUIRE(a.follow());
        const uint64_t used = test_host_live_bytes() - bytes_before;
        if (used > peak) peak = used;
    }
    std::sort(costs.begin(), costs.end());
    const double p95 = costs[costs.size() * 95 / 100];

    // sample_channel for every transform.
    std::vector<uint32_t> slots[2];
    for (const auto& kv : a.held) slots[kv.second.second].push_back(kv.second.first);
    std::vector<ages_transform> out(cfg.objects);
    t0 = now_ns();
    for (int i = 0; i < 100; ++i)
        for (uint32_t c = 0; c < 2; ++c) {
            ages_view view = {};
            view.data = out.data();
            view.stride = sizeof(ages_transform);
            view.count = (uint32_t)slots[c].size();
            PW_REQUIRE(lib.api->sample_channel(lib.ctx, a.p, c, kChTr, slots[c].data(), view.count, &view) == AGES_OK);
        }
    const double sample_us = ms_since(t0) * 1000.0 / 100.0;

    t0 = now_ns();
    ages_result r = lib.api->seek(lib.ctx, a.p, length / 2);
    const double seek_ms = ms_since(t0);
    PW_REQUIRE(a.step(r));

    // Worst of 20 seeks.
    Rng rng(8);
    double worst = 0;
    for (int i = 0; i < 20; ++i) {
        const double target = rng.below((uint32_t)(length * 1000)) / 1000.0;
        t0 = now_ns();
        r = lib.api->seek(lib.ctx, a.p, target);
        const double ms = ms_since(t0);
        if (ms > worst) worst = ms;
        PW_REQUIRE(a.step(r));
        const uint64_t used = test_host_live_bytes() - bytes_before;
        if (used > peak) peak = used;
    }

    // A seek and a playthrough that arrive at the same time show the same thing.
    Mirror b(lib);
    PW_REQUIRE(b.open(w.file, 0, nullptr));
    const double meet = length * 0.7;
    PW_REQUIRE(a.step(lib.api->seek(lib.ctx, a.p, meet)));
    PW_REQUIRE(b.step(lib.api->seek(lib.ctx, b.p, meet - 12.0)));
    for (int i = 0; i < 12 * 30; ++i) PW_REQUIRE(b.step(lib.api->advance(lib.ctx, b.p, 1.0 / 30.0)));
    PW_REQUIRE(fabs(player_state(lib, b.p).time_s - player_state(lib, a.p).time_s) < 1e-6);
    PW_REQUIRE(a.hash() == b.hash());
    PW_REQUIRE(lib.api->destroy_player(lib.ctx, b.p) == AGES_OK);

    // Loop.
    Mirror c(lib);
    PW_REQUIRE(c.open(w.file, AGES_REPLAY_PLAYF_LOOP, nullptr));
    const uint64_t at_start = c.hash();
    PW_REQUIRE(c.step(lib.api->seek(lib.ctx, c.p, length - 0.5)));
    bool looped = false;
    uint32_t shown = 0;
    for (int i = 0; i < 60 && !looped; ++i) {
        shown = frame_of(us_of(player_state(lib, c.p).time_s));
        PW_REQUIRE(c.step(lib.api->advance(lib.ctx, c.p, 1.0 / 30.0)));
        looped = (player_state(lib, c.p).flags & AGES_REPLAY_PSTATEF_LOOPED) != 0;
    }
    PW_REQUIRE(looped);
    PW_REQUIRE(player_state(lib, c.p).time_s == 0.0);
    PW_REQUIRE(c.hash() == at_start);
    // The wrapping call delivers what was left before the end, then frame 0 again.
    std::vector<Delivered> ev;
    PW_REQUIRE(events_of(lib, c.p, w, ev));
    size_t first_frame = 0, at_zero = 0;
    for (const Ev& e : w.events) first_frame += e.frame == 0;
    for (const Delivered& e : ev) {
        PW_REQUIRE(w.events[e.serial].frame == 0 || w.events[e.serial].frame > shown);
        at_zero += w.events[e.serial].frame == 0;
    }
    PW_REQUIRE(first_frame > 0 && at_zero == first_frame);

    printf("test_end_to_end: %.0f s, %u objects, file %.1f MiB, recorded in %.0f ms%s\n", length, cfg.objects,
           (double)w.file.size() / 1048576.0, record_ms, PW_SANITIZED ? " (sanitized)" : "");
    printf("test_end_to_end: load %.2f ms, seek to middle %.2f ms, worst of 20 seeks %.2f ms (target 150)\n",
           load_ms, seek_ms, worst);
    printf("test_end_to_end: advance p95 %.3f ms, 1000 transforms sampled in %.1f us, player memory %.1f MiB\n",
           p95, sample_us, (double)peak / 1048576.0);
    PW_REQUIRE(peak <= (128ull << 20) + (1u << 20));
    if (!PW_SANITIZED) PW_REQUIRE(seek_ms <= 150.0 && worst <= 150.0);

    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

} // namespace

int main() {
    T_CHECK(run());
    return t_finish("test_end_to_end");
}
