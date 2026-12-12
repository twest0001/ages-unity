// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_seek.cpp - 300 random seeks over a recorded session: the image equals the shadow log,
// slots of surviving objects stay, the change list is the difference, KEEP_ON_SEEK events of
// the skipped frames arrive exactly once, and a player with a tiny fast-forward budget ends in
// the same state over several calls (AGES own code, MIT).
#include "player_world.hpp"

namespace {

using namespace pw;

struct Seeker {
    ages_replay_player p = {};
    View view;
    uint64_t sliced = 0; // seeks that needed more than one call
    Seeker(Lib& l, const World& w) : view(l, w, p) {}
};

bool open_player(Lib& lib, const World& w, Seeker& s, double budget_ms) {
    ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_MEMORY);
    d.max_fast_forward_ms = budget_ms;
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &s.p) == AGES_OK);
    s.view.player = s.p;
    PW_REQUIRE(lib.api->set_source_memory(lib.ctx, s.p, w.file.data(), w.file.size(), 0) == AGES_OK);
    ages_result r = lib.api->advance(lib.ctx, s.p, 0.0);
    for (int i = 0; r == AGES_REPLAY_PENDING && i < 100000; ++i) r = lib.api->advance(lib.ctx, s.p, 0.0);
    PW_REQUIRE(r == AGES_OK);
    PW_REQUIRE(s.view.follow(0, true));
    return s.view.image_is(0);
}

// The index of the last keyframe at or before t.
size_t keyframe_of(const std::vector<double>& keys, uint64_t t_us) {
    size_t k = 0;
    while (k + 1 < keys.size() && us_of(keys[k + 1]) <= t_us) ++k;
    return k;
}

bool seek_one(Lib& lib, const World& w, Seeker& s, double target, uint32_t first_frame, uint32_t f) {
    ages_result r = lib.api->seek(lib.ctx, s.p, target);
    int calls = 1;
    while (r == AGES_REPLAY_PENDING) {
        PW_REQUIRE(player_state(lib, s.p).state == AGES_REPLAY_PSTATE_SEEKING);
        PW_REQUIRE(changes_of(lib, s.p).empty());
        r = lib.api->advance(lib.ctx, s.p, 0.0);
        PW_REQUIRE(++calls < 100000);
    }
    s.sliced += calls > 1;
    PW_REQUIRE(r == AGES_OK);
    const ages_replay_player_state st = player_state(lib, s.p);
    PW_REQUIRE(st.state == AGES_REPLAY_PSTATE_PLAYING);
    PW_REQUIRE(frame_of(us_of(st.time_s)) == f);
    PW_REQUIRE(st.segment_index == (f >= w.cfg.frames / 2 ? 1u : 0u));
    PW_REQUIRE(s.view.follow(f, false));
    PW_REQUIRE(s.view.image_is(f));

    // Exactly the kept events of the frames passed through, flagged.
    std::vector<uint32_t> want, got;
    for (uint32_t i = 0; i < w.events.size(); ++i)
        if (w.events[i].keep && w.events[i].frame >= first_frame && w.events[i].frame <= f) want.push_back(i);
    std::vector<Delivered> ev;
    PW_REQUIRE(events_of(lib, s.p, w, ev));
    for (const Delivered& e : ev) {
        PW_REQUIRE(e.flags == AGES_REPLAY_EVOUTF_FAST_FORWARD);
        got.push_back(e.serial);
    }
    std::sort(got.begin(), got.end());
    PW_REQUIRE(got == want);
    return true;
}

// Plays a few frames after a seek.
bool play_on(Lib& lib, const World& w, Seeker& s, uint32_t steps) {
    for (uint32_t i = 0; i < steps; ++i) {
        const uint32_t before = (uint32_t)s.view.frame;
        const ages_result r = lib.api->advance(lib.ctx, s.p, 1.0 / 30.0);
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_ENDED);
        const uint32_t f = frame_of(us_of(player_state(lib, s.p).time_s));
        PW_REQUIRE(f >= before && f <= before + 2);
        if (f != before) PW_REQUIRE(s.view.follow(f, f == before + 1));
        PW_REQUIRE(s.view.image_is(f));
        std::vector<Delivered> ev;
        PW_REQUIRE(events_of(lib, s.p, w, ev));
        size_t want = 0;
        for (const Ev& e : w.events) want += e.frame > before && e.frame <= f;
        PW_REQUIRE(ev.size() == want);
        for (const Delivered& e : ev) PW_REQUIRE(e.flags == 0 && w.events[e.serial].frame > before);
    }
    return true;
}

bool run() {
    Lib lib;
    lib.open();
    Config cfg;
    World w(lib, cfg);
    w.record();

    Seeker a(lib, w), b(lib, w);
    PW_REQUIRE(open_player(lib, w, a, 0.0));
    PW_REQUIRE(open_player(lib, w, b, 0.05));

    uint32_t n = 0;
    PW_REQUIRE(lib.api->get_keyframe_times(lib.ctx, a.p, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<double> keys(n);
    PW_REQUIRE(lib.api->get_keyframe_times(lib.ctx, a.p, keys.data(), n, &n) == AGES_OK);
    PW_REQUIRE(n > 30);

    const double end = player_state(lib, a.p).duration_s;
    Rng rng(99);
    uint32_t short_skips = 0, backward = 0;
    for (uint32_t i = 0; i < 300; ++i) {
        const double now = player_state(lib, a.p).time_s;
        double target;
        switch (i % 6) {
        case 0: target = rng.below(120000) / 1000.0; break;                 // anywhere
        case 1: target = now - rng.below(8000) / 1000.0; break;             // back
        case 2: target = now; break;                                        // same time
        case 3: target = end + (rng.below(200) - 100.0) / 1000.0; break;    // at and past the end
        case 4: target = now + rng.below(1500) / 1000.0; break;             // short, forward
        default: target = 60.0 + (rng.below(8000) - 4000.0) / 1000.0; break; // around the segment
        }
        uint64_t t = us_of(target);
        if (t > us_of(end) - 10000) t = us_of(end) - 10000;
        const uint32_t f = frame_of(t);
        const uint32_t shown = (uint32_t)a.view.frame;
        const bool skip = t >= us_of(now) && keyframe_of(keys, t) <= keyframe_of(keys, us_of(now));
        const size_t k = keyframe_of(keys, t);
        const uint32_t first = skip ? shown + 1 : k == 0 ? 0 : frame_of(us_of(keys[k])) + 1;
        short_skips += skip;
        backward += t < us_of(now);

        PW_REQUIRE(seek_one(lib, w, a, target, first, f));
        PW_REQUIRE(seek_one(lib, w, b, target, first, f));
        PW_REQUIRE(player_state(lib, a.p).time_s == player_state(lib, b.p).time_s);
        if (i % 4 == 0) {
            const uint32_t steps = 1 + rng.below(5);
            PW_REQUIRE(play_on(lib, w, a, steps));
            PW_REQUIRE(play_on(lib, w, b, steps));
        }
    }
    PW_REQUIRE(short_skips > 30 && backward > 50);
    PW_REQUIRE(a.sliced == 0);
    PW_REQUIRE(b.sliced > 20); // the budget did cut seeks into pieces
    printf("test_seek: %u short skips, %u backward, %llu seeks sliced\n", short_skips, backward,
           (unsigned long long)b.sliced);

    // A seek issued while another is pending replaces it.
    ages_result r = lib.api->seek(lib.ctx, b.p, 110.0);
    PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_PENDING);
    uint32_t f = frame_of(us_of(7.5));
    PW_REQUIRE(lib.api->seek(lib.ctx, a.p, 7.5) == AGES_OK);
    r = lib.api->seek(lib.ctx, b.p, 7.5);
    for (int i = 0; r == AGES_REPLAY_PENDING && i < 100000; ++i) r = lib.api->advance(lib.ctx, b.p, 0.0);
    PW_REQUIRE(r == AGES_OK);
    PW_REQUIRE(frame_of(us_of(player_state(lib, b.p).time_s)) == f);

    uint32_t len = 0;
    char name[32];
    PW_REQUIRE(lib.api->get_text(lib.ctx, a.p, AGES_REPLAY_TEXT_SEGMENT_NAME, 1, name, sizeof name, &len) == AGES_OK);
    PW_REQUIRE(strcmp(name, "round two") == 0);
    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

} // namespace

int main() {
    T_CHECK(run());
    return t_finish("test_seek");
}
