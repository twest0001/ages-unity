// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_player_sources.cpp - the same recording through host memory (copied or not), pull
// requests served out of order with short reads, and an attached recorder gives identical
// samples and events; a pull player follows a file while it is written (AGES own code, MIT).
#include "player_world.hpp"

namespace {

using namespace pw;

// Everything a host would sample: every live object of the frame shown, interpolated.
bool sample_hash(Lib& lib, const World& w, ages_replay_player p, uint64_t* out) {
    const ages_replay_player_state st = player_state(lib, p);
    const std::vector<Rec>& objs = w.shadow[frame_of(us_of(st.time_s))];
    PW_REQUIRE(st.live_objects == objs.size());
    uint64_t h = fnv(&st.live_objects, 4);
    for (const Rec& r : objs) {
        uint32_t slot = 0;
        PW_REQUIRE(lib.api->find_slot(lib.ctx, p, r.key, &slot) == AGES_OK);
        const uint32_t sizes[3] = { 48, kData, 8 };
        for (uint32_t c = 0; c < channels_of(r.cls) && c < 3; ++c) {
            uint8_t v[48] = { 0 };
            ages_view view = {};
            view.data = v;
            view.stride = sizes[c];
            view.count = 1;
            PW_REQUIRE(lib.api->sample_channel(lib.ctx, p, r.cls, c, &slot, 1, &view) == AGES_OK);
            if (c == kChTr) { // the padding of ages_transform is not part of a value
                ages_transform t;
                memcpy(&t, v, 48);
                float f[10];
                floats_of(t, f);
                h = fnv(f, sizeof f, h);
            } else {
                h = fnv(v, sizes[c], h);
            }
        }
        if (r.cls == 0) {
            uint8_t text[kTextMax];
            uint32_t n = 0;
            PW_REQUIRE(lib.api->read_value(lib.ctx, p, slot, kChText, text, sizeof text, &n) == AGES_OK);
            h = fnv(text, n, h);
        }
    }
    *out = h;
    return true;
}

struct Step {
    double time_s;
    uint64_t sample, events;
};

bool add_events(Lib& lib, const World& w, ages_replay_player p, uint64_t* h, uint32_t* count) {
    std::vector<Delivered> ev;
    PW_REQUIRE(events_of(lib, p, w, ev));
    for (const Delivered& e : ev) {
        *h = fnv(&e.serial, 4, *h);
        *h = fnv(&e.flags, 4, *h);
        ++*count;
    }
    return true;
}

// Host-memory playback to each of `times` in turn.
bool run_memory(Lib& lib, const World& w, const std::vector<double>& times, bool copy, std::vector<Step>& out) {
    const ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_MEMORY);
    ages_replay_player p = {};
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    std::vector<uint8_t> bytes = w.file;
    PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p, bytes.data(), bytes.size(),
                                          copy ? AGES_REPLAY_MEMF_COPY : 0u) == AGES_OK);
    if (copy) memset(bytes.data(), 0xAA, bytes.size()); // the player has its own
    uint32_t count = 0;
    // The first call only loads; frame 0's events belong to the first step.
    PW_REQUIRE(lib.api->advance(lib.ctx, p, 0.0) == AGES_OK);
    uint64_t loaded = 0xcbf29ce484222325ull;
    PW_REQUIRE(add_events(lib, w, p, &loaded, &count));
    bool first = true;
    for (double t : times) {
        const double now = player_state(lib, p).time_s;
        const ages_result r = lib.api->advance(lib.ctx, p, t > now ? t - now : 0.0);
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_ENDED);
        Step s = { player_state(lib, p).time_s, 0, 0xcbf29ce484222325ull };
        if (first && t == 0.0) s.events = loaded; // advance(0) clears them again
        first = false;
        PW_REQUIRE(add_events(lib, w, p, &s.events, &count));
        PW_REQUIRE(sample_hash(lib, w, p, &s.sample));
        out.push_back(s);
    }
    PW_REQUIRE(lib.api->destroy_player(lib.ctx, p) == AGES_OK);
    return true;
}

struct Server {
    Lib& lib;
    ages_replay_player p;
    const std::vector<uint8_t>& file;
    Rng rng{5};
    uint32_t served = 0, short_reads = 0;

    // Answers up to `most` of the outstanding requests, in random order. Returns how many.
    uint32_t serve(uint32_t most) {
        uint32_t n = 0;
        lib.api->get_requests(lib.ctx, p, nullptr, 0, &n);
        if (!n) return 0;
        std::vector<ages_replay_read_request> req(n);
        T_CHECK_OK(lib.api->get_requests(lib.ctx, p, req.data(), n, &n));
        uint32_t done = 0;
        while (done < most && !req.empty()) {
            const uint32_t i = rng.below((uint32_t)req.size());
            const ages_replay_read_request q = req[i];
            req.erase(req.begin() + i);
            const uint64_t have = q.offset < file.size() ? file.size() - q.offset : 0;
            const uint64_t give = have < q.size ? have : q.size;
            short_reads += give < q.size;
            static const uint8_t none = 0;
            T_CHECK_OK(lib.api->provide(lib.ctx, p, q.id, give ? file.data() + q.offset : &none, give));
            ++done;
        }
        served += done;
        return done;
    }
};

bool run_requests(Lib& lib, const World& w, const std::vector<double>& times, uint64_t source_size,
                  std::vector<Step>& out) {
    ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_REQUESTS);
    d.source_size = source_size;
    d.buffer_ahead_s = 2.0;
    ages_replay_player p = {};
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    Server server{ lib, p, w.file };
    uint32_t count = 0, starved = 0;
    for (double t : times) {
        Step s = { 0, 0, 0xcbf29ce484222325ull };
        for (int guard = 0;; ++guard) {
            PW_REQUIRE(guard < 10000);
            const double now = player_state(lib, p).time_s;
            const ages_result r = lib.api->advance(lib.ctx, p, t > now ? t - now : 0.0);
            PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_PENDING || r == AGES_REPLAY_ENDED);
            PW_REQUIRE(add_events(lib, w, p, &s.events, &count));
            if (r != AGES_REPLAY_PENDING) break;
            ++starved;
            server.serve(1 + server.rng.below(4));
        }
        // Let read-ahead catch up, so the frame to blend toward is there.
        for (int guard = 0; server.serve(1 + server.rng.below(4)); ++guard) PW_REQUIRE(guard < 10000);
        PW_REQUIRE(lib.api->advance(lib.ctx, p, 0.0) >= 0);
        PW_REQUIRE(add_events(lib, w, p, &s.events, &count));
        s.time_s = player_state(lib, p).time_s;
        PW_REQUIRE(sample_hash(lib, w, p, &s.sample));
        out.push_back(s);
    }
    PW_REQUIRE(starved > 0);
    printf("test_player_sources: %u requests served, %u short, %u starved calls\n", server.served,
           server.short_reads, starved);
    PW_REQUIRE(lib.api->destroy_player(lib.ctx, p) == AGES_OK);
    return true;
}

bool same_steps(const std::vector<Step>& a, const std::vector<Step>& b) {
    PW_REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        PW_REQUIRE(fabs(a[i].time_s - b[i].time_s) < 1e-7);
        PW_REQUIRE(a[i].sample == b[i].sample);
        PW_REQUIRE(a[i].events == b[i].events);
    }
    return true;
}

bool recorded_file() {
    Lib lib;
    lib.open();
    Config cfg;
    cfg.objects = 100;
    cfg.frames = 900;
    World w(lib, cfg);
    w.record();

    // Half-way between frames, so interpolation is part of every sample.
    std::vector<double> times(1, 0.0);
    for (uint32_t f = 1; f + 1 < cfg.frames; f += 2) times.push_back((f + 0.5) / 30.0);
    std::vector<Step> want, copied, pulled, sized;
    PW_REQUIRE(run_memory(lib, w, times, false, want));
    PW_REQUIRE(run_memory(lib, w, times, true, copied));
    PW_REQUIRE(same_steps(want, copied));
    PW_REQUIRE(run_requests(lib, w, times, 0, pulled));
    PW_REQUIRE(same_steps(want, pulled));
    PW_REQUIRE(run_requests(lib, w, times, w.file.size(), sized));
    PW_REQUIRE(same_steps(want, sized));
    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

// A player attached to the recorder follows it; afterwards the file gives the same samples.
bool attached() {
    Lib lib;
    lib.open();
    Config cfg;
    cfg.objects = 100;
    cfg.frames = 600;
    cfg.ring_seconds = 10;
    World w(lib, cfg);
    w.create();
    for (int i = 0; i < 90; ++i) {
        w.step();
        w.drain();
    }
    ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_RECORDER);
    d.recorder = w.rec;
    ages_replay_player p = {};
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    ages_result r = lib.api->jump_to_live(lib.ctx, p);
    for (int i = 0; r == AGES_REPLAY_PENDING && i < 100; ++i) r = lib.api->advance(lib.ctx, p, 0.0);
    PW_REQUIRE(r == AGES_OK);
    std::vector<Step> live;
    std::vector<double> times;
    while (w.frame < cfg.frames) {
        w.step();
        w.drain();
        r = lib.api->advance(lib.ctx, p, 1.0 / 30.0);
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_PENDING);
        const ages_replay_player_state st = player_state(lib, p);
        PW_REQUIRE(st.flags & AGES_REPLAY_PSTATEF_LIVE);
        PW_REQUIRE(us_of(st.time_s) + 33334 >= frame_time_us(w.frame - 1)); // at most a frame behind
        Step s = { st.time_s, 0, 0 };
        PW_REQUIRE(sample_hash(lib, w, p, &s.sample));
        live.push_back(s);
        times.push_back(st.time_s);
    }
    w.finish();
    r = lib.api->advance(lib.ctx, p, 1.0 / 30.0);
    PW_REQUIRE(r >= 0);

    std::vector<Step> file;
    PW_REQUIRE(run_memory(lib, w, times, false, file));
    PW_REQUIRE(file.size() == live.size());
    for (size_t i = 0; i < file.size(); ++i) {
        PW_REQUIRE(fabs(file[i].time_s - live[i].time_s) < 1e-7);
        PW_REQUIRE(file[i].sample == live[i].sample);
    }

    // The recorder goes away under the player.
    PW_REQUIRE(lib.api->destroy_recorder(lib.ctx, w.rec) == AGES_OK);
    PW_REQUIRE(player_state(lib, p).state == AGES_REPLAY_PSTATE_FAILED);
    PW_REQUIRE(lib.api->advance(lib.ctx, p, 0.1) < 0);
    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

// A pull player reading a file that is still being written.
bool following_a_file() {
    Lib lib;
    lib.open();
    Config cfg;
    cfg.objects = 100;
    cfg.frames = 600;
    World w(lib, cfg);
    w.create();
    for (int i = 0; i < 90; ++i) {
        w.step();
        w.drain();
    }
    const ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_REQUESTS);
    ages_replay_player p = {};
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    Server server{ lib, p, w.file };
    ages_result r = lib.api->jump_to_live(lib.ctx, p);
    for (int i = 0; r == AGES_REPLAY_PENDING && i < 1000; ++i) {
        server.serve(100);
        r = lib.api->advance(lib.ctx, p, 0.0);
    }
    PW_REQUIRE(r == AGES_OK);
    uint64_t worst = 0;
    while (w.frame < cfg.frames) {
        w.step();
        w.drain();
        for (int i = 0; i < 4; ++i) server.serve(100);
        r = lib.api->advance(lib.ctx, p, 1.0 / 30.0);
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_PENDING);
        for (int i = 0; i < 4; ++i) server.serve(100);
        const uint64_t at = us_of(player_state(lib, p).time_s), newest = frame_time_us(w.frame - 1);
        const uint64_t behind = newest > at ? newest - at : 0;
        if (behind > worst) worst = behind;
        uint64_t sample = 0;
        PW_REQUIRE(sample_hash(lib, w, p, &sample));
    }
    printf("test_player_sources: at most %.3f s behind a growing file\n", (double)worst / 1e6);
    PW_REQUIRE(server.short_reads > 0);
    PW_REQUIRE(worst <= 1000000 + 33334); // chunk_interval, and the frame that closes it
    w.finish();
    for (int i = 0; i < 200 && player_state(lib, p).state != AGES_REPLAY_PSTATE_ENDED; ++i) {
        for (int k = 0; k < 4; ++k) server.serve(100);
        PW_REQUIRE(lib.api->advance(lib.ctx, p, 0.1) >= 0);
    }
    PW_REQUIRE(player_state(lib, p).state == AGES_REPLAY_PSTATE_ENDED);
    PW_REQUIRE(us_of(player_state(lib, p).time_s) == frame_time_us(cfg.frames - 1));
    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

} // namespace

int main() {
    T_CHECK(recorded_file());
    T_CHECK(attached());
    T_CHECK(following_a_file());
    return t_finish("test_player_sources");
}
