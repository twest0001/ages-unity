// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_player.cpp - the playback state machine against a scripted frame source: load,
// advance, starvation, end and loop, short skips, keyframe seeks, the fast-forward budget,
// replaced seeks, event suppression and following a live source. Then a recorded 120 s session
// played frame by frame against the recorder's shadow log.
#include "player_world.hpp"
#include "replay_playback.hpp"

using namespace ages::replay;

namespace {

constexpr uint64_t kStep = 100000;   // one frame every 0.1 s
constexpr uint64_t kFirst = 1000000; // starting at 1 s
constexpr int kPerKey = 20;          // a keyframe every 2 s

// Frame i is at kFirst + i * kStep. Keyframe k holds frames 0 .. k * kPerKey. A lane's
// position is the index of its next frame.
struct Script final : PlaybackSource {
    int frames = 101;        // known frames
    int available = 1000000; // frames whose bytes have arrived
    bool is_open = true;
    bool is_live = false;
    uint64_t lag = 0;
    int pos[2] = {0, 0};
    int chain_left = 0;
    // what happened
    int events[1000] = {}; // times frame i delivered its events (kept ones when fast-forwarded)
    int silent_commits = 0;
    int applied = 0, begins = 0, commits = 0, aborts = 0, skips = 0, refreshes = 0;
    mutable uint64_t clock = 0;

    static uint64_t time_of(int i) { return kFirst + (uint64_t)i * kStep; }

    ages_result ready() override { return is_open ? AGES_OK : AGES_REPLAY_PENDING; }
    uint64_t first_time_us() const override { return kFirst; }
    uint64_t last_time_us() const override { return time_of(frames - 1); }
    bool live() const override { return is_live; }
    uint64_t follow_lag_us() const override { return lag; }
    ages_result refresh() override { ++refreshes; return AGES_OK; }
    int32_t keyframe_at_or_before(uint64_t t) const override
    {
        if (t < kFirst) return -1;
        const int32_t k = (int32_t)((t - kFirst) / (kStep * kPerKey));
        return k < newest_keyframe() ? k : newest_keyframe();
    }
    int32_t newest_keyframe() const override { return (frames - 1) / kPerKey; }
    uint64_t keyframe_time_us(int32_t k) const override { return time_of(k * kPerKey); }
    ages_result next_frame_time(int lane, uint64_t* t) override
    {
        if (pos[lane] >= frames) return AGES_ERR_NOT_FOUND;
        *t = time_of(pos[lane]);
        return pos[lane] < available ? AGES_OK : AGES_REPLAY_PENDING;
    }
    ages_result apply_frame(int lane, int ev) override
    {
        if (ev != AGES_REPLAY_APPLY_NO_EVENTS) ++events[pos[lane]];
        ++pos[lane];
        ++applied;
        return AGES_OK;
    }
    ages_result frames_ready(uint64_t t) override
    {
        return available >= frames || time_of(available) > t ? AGES_OK : AGES_REPLAY_PENDING;
    }
    ages_result seek_begin(int32_t k) override
    {
        ++begins;
        pos[AGES_REPLAY_LANE_SEEK] = k * kPerKey + 1;
        chain_left = k % 3 + 1;
        return AGES_OK;
    }
    ages_result seek_load_step() override { return --chain_left > 0 ? AGES_REPLAY_STEP_MORE : AGES_OK; }
    ages_result seek_commit(bool silent) override
    {
        ++commits;
        silent_commits += silent ? 1 : 0;
        pos[0] = pos[1];
        return AGES_OK;
    }
    void seek_abort() override { ++aborts; }
    void skip_commit() override { ++skips; }
    uint64_t now_ns() const override { return clock += 1000; }
};

// The play lane holds exactly the frames up to the playhead.
bool consistent(const Playback& p, const Script& s)
{
    const uint64_t t = playback_us(p.playhead_s);
    const int next = s.pos[0];
    return next >= 1 && Script::time_of(next - 1) <= t && (next >= s.frames || Script::time_of(next) > t);
}

void load(Playback& p, Script& s)
{
    playback_start(p);
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_LOADING);
    T_CHECK_OK(playback_advance(p, s, 0.0));
}

void test_load_and_advance()
{
    Script s;
    Playback p;
    T_CHECK(playback_advance(p, s, 0.1) == AGES_ERR_STATE);
    s.is_open = false;
    playback_start(p);
    T_CHECK(playback_advance(p, s, 0.0) == AGES_REPLAY_PENDING);
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_LOADING);
    s.is_open = true;
    T_CHECK_OK(playback_advance(p, s, 0.0));
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_PLAYING);
    T_CHECK(p.playhead_s == 1.0 && s.pos[0] == 1 && s.commits == 1);
    T_CHECK(playback_advance(p, s, -1.0) == AGES_ERR_INVALID_ARG);

    // 1/60 s steps land on every frame.
    for (int i = 0; i < 6 * 60; ++i) {
        T_CHECK_OK(playback_advance(p, s, 1.0 / 60.0));
        T_CHECK(consistent(p, s));
    }
    T_CHECK(playback_us(p.playhead_s) == 7000000 && s.pos[0] == 61);
    for (int i = 1; i < 61; ++i) T_CHECK(s.events[i] == 1);

    // The end.
    T_CHECK(playback_advance(p, s, 100.0) == AGES_REPLAY_ENDED);
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_ENDED);
    T_CHECK(playback_us(p.playhead_s) == s.last_time_us() && s.pos[0] == 101);
    T_CHECK(playback_advance(p, s, 0.1) == AGES_REPLAY_ENDED);
}

void test_starve_and_loop()
{
    Script s;
    Playback p;
    load(p, s);
    s.available = 31; // frames up to 4.0 s
    T_CHECK_OK(playback_advance(p, s, 2.0));
    T_CHECK(playback_advance(p, s, 2.0) == AGES_REPLAY_PENDING);
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_WAITING_DATA);
    T_CHECK(playback_us(p.playhead_s) == 4000000 && s.pos[0] == 31);
    T_CHECK(playback_advance(p, s, 1.0) == AGES_REPLAY_PENDING && playback_us(p.playhead_s) == 4000000);
    s.available = 1000;
    T_CHECK_OK(playback_advance(p, s, 1.0));
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_PLAYING && consistent(p, s));

    p.loop = true;
    T_CHECK_OK(playback_advance(p, s, 100.0));
    T_CHECK(p.looped && p.playhead_s == 1.0 && s.pos[0] == 1);
    T_CHECK_OK(playback_advance(p, s, 0.5));
    T_CHECK(!p.looped);
}

void test_seek()
{
    Script s;
    Playback p;
    load(p, s);

    // Short skip: same keyframe interval, no keyframe load.
    T_CHECK_OK(playback_seek(p, s, 2.5));
    T_CHECK(s.skips == 1 && s.begins == 1 && s.pos[0] == 16 && p.playhead_s == 2.5);
    // Forward across a keyframe, then backward: through the keyframes.
    T_CHECK_OK(playback_seek(p, s, 8.05));
    T_CHECK(s.begins == 2 && s.pos[0] == 71 && consistent(p, s));
    T_CHECK_OK(playback_seek(p, s, 3.2));
    T_CHECK(s.begins == 3 && s.pos[0] == 23 && consistent(p, s));
    // Clamping: before the start, and 10 ms short of the end.
    T_CHECK_OK(playback_seek(p, s, -5.0));
    T_CHECK(p.playhead_s == 1.0 && s.pos[0] == 1);
    T_CHECK_OK(playback_seek(p, s, 1000.0));
    T_CHECK(playback_us(p.playhead_s) == s.last_time_us() - 10000 && s.pos[0] == 100);
    T_CHECK(playback_seek(p, s, (double)__builtin_nan("")) == AGES_ERR_INVALID_ARG);

    // A budget of 1.5 us with a 1 us clock: one unit of work per call.
    p.max_ff_ns = 1500;
    int calls = 1;
    ages_result r = playback_seek(p, s, 6.9);
    while (r == AGES_REPLAY_PENDING) {
        T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_SEEKING);
        r = playback_advance(p, s, 0.0);
        ++calls;
    }
    T_CHECK_OK(r);
    T_CHECK(calls > 5 && s.pos[0] == 60 && consistent(p, s));

    // A new seek replaces the one in progress.
    const int aborts = s.aborts;
    T_CHECK(playback_seek(p, s, 2.0) == AGES_REPLAY_PENDING);
    r = playback_seek(p, s, 9.0);
    T_CHECK(s.aborts == aborts + 1);
    while (r == AGES_REPLAY_PENDING) r = playback_advance(p, s, 0.0);
    T_CHECK(r == AGES_OK && p.playhead_s == 9.0 && consistent(p, s));

    // Missing data: the seek waits and finishes from advance(0).
    p.max_ff_ns = 0;
    s.available = 0;
    T_CHECK(playback_seek(p, s, 4.0) == AGES_REPLAY_PENDING);
    T_CHECK(playback_advance(p, s, 0.0) == AGES_REPLAY_PENDING);
    s.available = 1000;
    T_CHECK_OK(playback_advance(p, s, 0.0));
    T_CHECK(p.playhead_s == 4.0 && consistent(p, s));
}

void test_events_not_repeated()
{
    Script s;
    Playback p;
    p.max_ff_ns = 1000000000; // a budget rules the short skip out
    load(p, s);
    T_CHECK_OK(playback_advance(p, s, 0.5));
    const int skips = s.skips;
    T_CHECK_OK(playback_seek(p, s, 2.5)); // same interval, through keyframe 0
    T_CHECK(s.skips == skips && consistent(p, s));
    for (int i = 1; i <= 15; ++i) T_CHECK(s.events[i] == 1);
}

void test_follow_live()
{
    Script s;
    s.is_live = true;
    s.frames = 51; // to 6 s
    Playback p;
    load(p, s);
    T_CHECK_OK(playback_jump_to_live(p, s));
    T_CHECK(playback_us(p.playhead_s) == s.last_time_us() && s.pos[0] == 51 && s.refreshes > 0);
    s.frames = 71; // the writer got ahead
    T_CHECK_OK(playback_advance(p, s, 0.1));
    T_CHECK(playback_us(p.playhead_s) == s.last_time_us() && s.pos[0] == 71);
    T_CHECK(playback_advance(p, s, 0.1) == AGES_REPLAY_PENDING);
    T_CHECK(playback_state(p) == AGES_REPLAY_PSTATE_WAITING_DATA);

    // With an allowed lag of one chunk the playhead stays at most that far behind.
    s.lag = 1000000;
    for (int i = 0; i < 200; ++i) {
        if (i % 10 == 9) s.frames += 10;
        playback_advance(p, s, 0.1);
        T_CHECK(s.last_time_us() - playback_us(p.playhead_s) <= s.lag);
    }
    T_CHECK_OK(playback_seek(p, s, 2.0)); // a seek stops following
    T_CHECK_OK(playback_advance(p, s, 0.1));
    T_CHECK(playback_us(p.playhead_s) == 2100000);
}

// A player restored from saved state rebuilds silently, then runs the seek it was in.
void test_restore()
{
    Script s;
    Playback p;
    load(p, s);
    T_CHECK_OK(playback_advance(p, s, 3.5));
    Playback q; // what a state blob restores
    q.loaded = true;
    q.playhead_s = p.playhead_s;
    q.seek.active = true;
    q.seek.target_s = 8.0;
    Script s2;
    s2.available = 0;
    playback_restore(q);
    T_CHECK(playback_advance(q, s2, 0.0) == AGES_REPLAY_PENDING);
    T_CHECK(playback_seek(q, s2, 7.0) == AGES_REPLAY_PENDING); // waits for the rebuild
    s2.available = 1000;
    T_CHECK_OK(playback_advance(q, s2, 0.0));
    T_CHECK(s2.silent_commits == 1 && s2.commits == 2 && q.playhead_s == 7.0 && consistent(q, s2));
    for (int i = 0; i <= 35; ++i) T_CHECK(s2.events[i] == 0); // up to 4.5 s: delivered before

    // Without a waiting seek, the call that finishes the rebuild also advances.
    Playback r;
    r.loaded = true;
    r.playhead_s = p.playhead_s;
    Script s3;
    playback_restore(r);
    T_CHECK_OK(playback_advance(r, s3, 0.1));
    T_CHECK(s3.silent_commits == 1 && fabs(r.playhead_s - (p.playhead_s + 0.1)) < 1e-9 && consistent(r, s3));
}

// 120 s, 200 objects, churn, events, markers: at every call the live set, every channel value,
// the change lists and the events equal the log.
bool play_session(uint32_t record_flags)
{
    pw::Lib lib;
    lib.open();
    pw::Config cfg;
    cfg.flags = record_flags;
    pw::World w(lib, cfg);
    w.record();

    const ages_replay_player_desc d = pw::player_desc(AGES_REPLAY_SOURCE_MEMORY);
    ages_replay_player p = {};
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p, w.file.data(), w.file.size(), 0) == AGES_OK);

    uint32_t markers = 0;
    PW_REQUIRE(lib.api->get_markers(lib.ctx, p, "test", nullptr, 0, &markers) == AGES_ERR_BUFFER_TOO_SMALL);
    PW_REQUIRE(markers == w.markers);

    pw::View view(lib, w, p);
    std::vector<uint32_t> times(w.events.size(), 0);
    std::vector<pw::Delivered> ev;
    uint32_t last_event_frame = 0, calls = 0, between = 0;
    ages_result r = lib.api->advance(lib.ctx, p, 0.0);
    for (;;) {
        PW_REQUIRE(r == AGES_OK || r == AGES_REPLAY_ENDED);
        const ages_replay_player_state s = pw::player_state(lib, p);
        const uint32_t f = pw::frame_of(pw::us_of(s.time_s));
        PW_REQUIRE((int64_t)f >= view.frame && (int64_t)f <= view.frame + 1);
        if ((int64_t)f != view.frame) {
            PW_REQUIRE(view.follow(f, true));
        } else {
            PW_REQUIRE(pw::changes_of(lib, p).empty());
        }
        PW_REQUIRE(view.image_is(f));
        // Loading keyframe 0 applies no frame, so there is no tick until frame 1.
        PW_REQUIRE(s.tick == f || (f == 0 && s.tick == 0xFFFFFFFFu));
        PW_REQUIRE(pw::events_of(lib, p, w, ev));
        for (const pw::Delivered& e : ev) {
            PW_REQUIRE(e.flags == 0);
            ++times[e.serial];
            PW_REQUIRE(w.events[e.serial].frame >= last_event_frame);
            last_event_frame = w.events[e.serial].frame;
        }
        // Half-way between two frames transforms are blended, except into a teleport.
        if (pw::us_of(s.time_s) != pw::frame_time_us(f) && f + 1 < cfg.frames && calls % 7 == 0) {
            ++between;
            const std::vector<pw::Rec>& next = w.shadow[f + 1];
            const float alpha = (float)(pw::us_of(s.time_s) - pw::frame_time_us(f)) /
                                (float)(pw::frame_time_us(f + 1) - pw::frame_time_us(f));
            size_t j = 0;
            for (const pw::Rec& now : w.shadow[f]) {
                while (j < next.size() && next[j].key < now.key) ++j;
                const int64_t h = view.find(now.key);
                PW_REQUIRE(h >= 0);
                ages_transform tr;
                ages_view out = {};
                out.data = &tr;
                out.stride = sizeof tr;
                out.count = 1;
                PW_REQUIRE(lib.api->sample_channel(lib.ctx, p, now.cls, pw::kChTr, &view.held[(size_t)h].slot, 1,
                                                   &out) == AGES_OK);
                float x = now.tr[0];
                if (j < next.size() && next[j].key == now.key && !next[j].teleport) x += (next[j].tr[0] - x) * alpha;
                PW_REQUIRE(fabsf(tr.pos.x - x) < 1e-3f);
            }
        }
        if (r == AGES_REPLAY_ENDED) break;
        r = lib.api->advance(lib.ctx, p, 1.0 / 60.0);
        PW_REQUIRE(++calls < cfg.frames * 2 + 100);
    }
    PW_REQUIRE((uint32_t)view.frame == cfg.frames - 1);
    PW_REQUIRE(pw::player_state(lib, p).state == AGES_REPLAY_PSTATE_ENDED);
    PW_REQUIRE(between > 100);
    for (uint32_t t : times) PW_REQUIRE(t == 1);

    PW_REQUIRE(lib.api->destroy_player(lib.ctx, p) == AGES_OK);
    lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

} // namespace

int main()
{
    test_load_and_advance();
    test_starve_and_loop();
    test_seek();
    test_events_not_repeated();
    test_follow_live();
    test_restore();
    T_CHECK(play_session(AGES_REPLAY_RECF_DELTA_KEYFRAMES));
    T_CHECK(play_session(0));
    return t_finish("test_player");
}
