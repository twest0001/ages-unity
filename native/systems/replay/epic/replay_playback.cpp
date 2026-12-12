// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/DemoNetDriver.cpp,
//           Engine/Source/Runtime/Engine/Classes/Engine/DemoNetDriver.h,
//           Engine/Source/Runtime/NetworkReplayStreaming/NetworkReplayStreaming/Public/NetworkReplayStreaming.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "replay_playback.hpp"

namespace ages {
namespace replay {

namespace {

constexpr uint64_t kEndMarginUs = 10000;              // a seek stops 10 ms short of the end
constexpr uint64_t kLiveWaitNs = 15000000000ull;      // jump to live gives up waiting after 15 s
constexpr uint64_t kNoLimit = ~0ull;

double seconds_of(uint64_t us) { return (double)us / 1e6; }

ages_result fail(Playback& p, PlaybackSource& s, ages_result why)
{
    playback_fail(p, s, why);
    return why;
}

bool out_of_time(const Playback& p, const PlaybackSource& s, uint64_t deadline_ns)
{
    // A rebuild is not sliced: until it is done there is no state for the host to sample.
    return p.max_ff_ns != 0 && !p.seek.silent && s.now_ns() >= deadline_ns;
}

void finish_seek(Playback& p, uint64_t playhead_us)
{
    p.seek.active = false;
    p.loaded = true;
    p.ended = false;
    p.waiting = false;
    p.playhead_s = seconds_of(playhead_us);
}

// Short skip: the target lies in the current keyframe interval and its data is at hand, so
// the current state is fast-forwarded without loading a keyframe.
ages_result skip_forward(Playback& p, PlaybackSource& s, uint64_t target_us)
{
    for (;;) {
        uint64_t t = 0;
        ages_result r = s.next_frame_time(AGES_REPLAY_LANE_PLAY, &t);
        if (r == AGES_ERR_NOT_FOUND || r == AGES_REPLAY_PENDING) break;
        if (r != AGES_OK) return fail(p, s, r);
        if (t > target_us) break;
        r = s.apply_frame(AGES_REPLAY_LANE_PLAY, AGES_REPLAY_APPLY_KEPT_EVENTS);
        if (r != AGES_OK) return fail(p, s, r);
        p.applied_us = t;
    }
    s.skip_commit();
    finish_seek(p, target_us);
    return AGES_OK;
}

// The seek task. Runs as far as data and the time budget allow; PENDING means call again.
ages_result seek_step(Playback& p, PlaybackSource& s)
{
    SeekTask& k = p.seek;
    ages_result r = s.ready();
    if (r != AGES_OK) return r > 0 ? r : fail(p, s, r);
    const uint64_t deadline = p.max_ff_ns != 0 ? s.now_ns() + p.max_ff_ns : 0;

    if (k.phase == AGES_REPLAY_SEEK_REFRESH) {
        if (!s.live()) { // nothing to jump to
            k.to_live = false;
            p.following = false;
            if (p.loaded) {
                k.active = false;
                return AGES_OK;
            }
            k.phase = AGES_REPLAY_SEEK_PICK;
        } else {
            if (k.started_ns == 0) k.started_ns = s.now_ns();
            r = s.refresh();
            if (r < 0) return fail(p, s, r);
            if (r == AGES_REPLAY_PENDING && s.now_ns() - k.started_ns < kLiveWaitNs) return r;
            k.phase = AGES_REPLAY_SEEK_PICK;
        }
    }

    if (k.phase == AGES_REPLAY_SEEK_PICK) {
        const uint64_t first = s.first_time_us();
        const uint64_t last = s.last_time_us();
        int32_t kf;
        if (k.silent) { // exactly the playhead: no clamp, every event already delivered
            uint64_t t = playback_us(p.playhead_s);
            if (t < first) t = first; // a ring may have dropped it
            k.target_us = t;
            kf = s.keyframe_at_or_before(t);
        } else if (k.to_live) {
            k.target_us = kNoLimit;
            kf = s.newest_keyframe();
        } else {
            const uint64_t latest = last > first + kEndMarginUs ? last - kEndMarginUs : first;
            uint64_t t = playback_us(k.target_s);
            if (t < first) t = first;
            if (t > latest) t = latest;
            k.target_us = t;
            kf = s.keyframe_at_or_before(t);
        }
        if (kf < 0) return fail(p, s, AGES_ERR_CORRUPT_DATA);

        k.suppress = k.silent;
        k.played_us = k.silent ? k.target_us : 0;
        const uint64_t now = playback_us(p.playhead_s);
        // No keyframe between the playhead and the target: the frames in between are the
        // only difference.
        if (p.loaded && !k.silent && !k.to_live && k.target_us >= now &&
            kf <= s.keyframe_at_or_before(now)) {
            if (p.max_ff_ns == 0) {
                r = s.frames_ready(k.target_us);
                if (r < 0) return fail(p, s, r);
                if (r == AGES_OK) return skip_forward(p, s, k.target_us);
            }
            k.suppress = true; // through the keyframe instead: don't repeat events
            k.played_us = now;
        }
        r = s.seek_begin(kf);
        if (r != AGES_OK) return fail(p, s, r);
        k.applied_us = s.keyframe_time_us(kf);
        k.phase = AGES_REPLAY_SEEK_CHAIN;
    }

    // Load the checkpoint chain: the full keyframe first, then each delta in order.
    while (k.phase == AGES_REPLAY_SEEK_CHAIN) {
        r = s.seek_load_step();
        if (r < 0) return fail(p, s, r);
        if (r == AGES_REPLAY_PENDING) return r;
        if (r == AGES_OK) k.phase = AGES_REPLAY_SEEK_FORWARD;
        if (out_of_time(p, s, deadline)) return AGES_REPLAY_PENDING;
    }

    // Fast-forward from the keyframe to the target.
    for (;;) {
        uint64_t t = 0;
        r = s.next_frame_time(AGES_REPLAY_LANE_SEEK, &t);
        if (r == AGES_ERR_NOT_FOUND) break;
        if (r == AGES_REPLAY_PENDING) {
            if (t > k.target_us) break;
            return r;
        }
        if (r != AGES_OK) return fail(p, s, r);
        if (t > k.target_us) break;
        const int events = k.play_all                      ? AGES_REPLAY_APPLY_ALL_EVENTS
                           : k.suppress && t <= k.played_us ? AGES_REPLAY_APPLY_NO_EVENTS
                                                            : AGES_REPLAY_APPLY_KEPT_EVENTS;
        r = s.apply_frame(AGES_REPLAY_LANE_SEEK, events);
        if (r != AGES_OK) return fail(p, s, r);
        k.applied_us = t;
        if (out_of_time(p, s, deadline)) return AGES_REPLAY_PENDING;
    }

    // Finalise.
    r = s.seek_commit(k.silent);
    if (r != AGES_OK) return fail(p, s, r);
    p.applied_us = k.applied_us;
    if (!k.silent) {
        finish_seek(p, k.to_live ? k.applied_us : k.target_us);
        return AGES_OK;
    }
    // The rebuild keeps the playhead and flags; a seek that was waiting runs now.
    const SeekTask done = k;
    p.seek = SeekTask();
    // Keep the exact playhead; it only moves if a ring dropped what was there.
    if (done.target_us != playback_us(p.playhead_s)) p.playhead_s = seconds_of(done.target_us);
    p.loaded = true;
    if (!done.then_active) return AGES_OK;
    p.seek.active = true;
    p.seek.to_live = done.then_to_live;
    p.seek.target_s = done.then_target_s;
    p.seek.phase = done.then_to_live ? AGES_REPLAY_SEEK_REFRESH : AGES_REPLAY_SEEK_PICK;
    return seek_step(p, s);
}

// play_all: playback starts here (load, loop), so every event up to the target is delivered.
ages_result queue_seek(Playback& p, PlaybackSource& s, double target_s, bool to_live, bool play_all = false)
{
    if (p.seek.active && p.seek.silent) { // finish rebuilding first, then seek
        p.seek.then_active = true;
        p.seek.then_to_live = to_live;
        p.seek.then_target_s = target_s;
        return seek_step(p, s);
    }
    if (p.seek.active && p.seek.phase >= AGES_REPLAY_SEEK_CHAIN) s.seek_abort(); // the new one replaces it
    p.seek = SeekTask();
    p.seek.active = true;
    p.seek.to_live = to_live;
    p.seek.target_s = target_s;
    p.seek.play_all = play_all;
    p.seek.phase = to_live ? AGES_REPLAY_SEEK_REFRESH : AGES_REPLAY_SEEK_PICK;
    return seek_step(p, s);
}

} // namespace

uint64_t playback_us(double seconds)
{
    if (!(seconds > 0.0)) return 0;
    if (seconds > 1e12) seconds = 1e12;
    return (uint64_t)(seconds * 1e6 + 0.5);
}

uint32_t playback_state(const Playback& p)
{
    if (p.failure != AGES_OK) return AGES_REPLAY_PSTATE_FAILED;
    if (!p.has_source) return AGES_REPLAY_PSTATE_NO_SOURCE;
    if (!p.loaded) return AGES_REPLAY_PSTATE_LOADING;
    if (p.seek.active) return AGES_REPLAY_PSTATE_SEEKING;
    if (p.ended) return AGES_REPLAY_PSTATE_ENDED;
    return p.waiting ? AGES_REPLAY_PSTATE_WAITING_DATA : AGES_REPLAY_PSTATE_PLAYING;
}

void playback_start(Playback& p)
{
    playback_reset(p);
    p.has_source = true;
    p.seek.active = true;
    p.seek.play_all = true;
    p.seek.phase = AGES_REPLAY_SEEK_PICK;
}

void playback_reset(Playback& p)
{
    p.has_source = false; // the configuration stays
    p.loaded = false;
    p.ended = false;
    p.waiting = false;
    p.looped = false;
    p.following = false;
    p.failure = AGES_OK;
    p.playhead_s = 0.0;
    p.applied_us = 0;
    p.seek = SeekTask();
}

void playback_restore(Playback& p)
{
    const SeekTask pending = p.seek;
    p.has_source = true;
    p.failure = AGES_OK;
    p.seek = SeekTask();
    p.seek.active = true;
    if (!p.loaded) { // nothing was applied yet: just load, at the seek's target if there was one
        p.seek.play_all = !pending.active || (!pending.to_live && pending.target_s <= 0.0);
        if (pending.active) {
            p.seek.to_live = pending.to_live;
            p.seek.target_s = pending.target_s;
            p.seek.phase = pending.to_live ? AGES_REPLAY_SEEK_REFRESH : AGES_REPLAY_SEEK_PICK;
        }
        return;
    }
    p.seek.silent = true;
    p.seek.then_active = pending.active;
    p.seek.then_to_live = pending.to_live;
    p.seek.then_target_s = pending.target_s;
}

ages_result playback_rebuild(Playback& p, PlaybackSource& s)
{
    if (p.failure != AGES_OK || !p.seek.active || !p.seek.silent) return AGES_OK;
    const SeekTask waiting = p.seek;
    p.seek.then_active = false; // not yet: its changes belong to a call of the host's
    const ages_result r = seek_step(p, s);
    if (r < 0) return r;
    if (!waiting.then_active) return r;
    if (r != AGES_OK) {
        p.seek.then_active = true;
        return r;
    }
    p.seek = SeekTask();
    p.seek.active = true;
    p.seek.to_live = waiting.then_to_live;
    p.seek.target_s = waiting.then_target_s;
    p.seek.phase = waiting.then_to_live ? AGES_REPLAY_SEEK_REFRESH : AGES_REPLAY_SEEK_PICK;
    return AGES_OK;
}

void playback_fail(Playback& p, PlaybackSource& s, ages_result why)
{
    if (p.seek.active && p.seek.phase >= AGES_REPLAY_SEEK_CHAIN) s.seek_abort();
    p.seek = SeekTask();
    p.failure = why;
}

ages_result playback_advance(Playback& p, PlaybackSource& s, double dt_s)
{
    if (!(dt_s >= 0.0) || dt_s > 1e12) return AGES_ERR_INVALID_ARG;
    if (p.failure != AGES_OK) return p.failure;
    if (!p.has_source) return AGES_ERR_STATE;
    p.looped = false;
    ages_result r;
    if (p.seek.active) {
        const bool rebuild = p.seek.silent && !p.seek.then_active;
        r = seek_step(p, s);
        // Rebuilding after a hot-swap is not a seek the host asked for: this call still advances.
        if (!rebuild || r != AGES_OK || p.seek.active || !(dt_s > 0.0)) return r;
    }

    // A memory ring dropped what was at the playhead: go to the oldest data left.
    if (playback_us(p.playhead_s) < s.first_time_us())
        return queue_seek(p, s, seconds_of(s.first_time_us()), false);
    // A source still being written: look for more once the playhead gets near the end.
    if (s.live() && playback_us(p.playhead_s + dt_s) + p.buffer_ahead_us >= s.last_time_us()) {
        r = s.refresh();
        if (r < 0) return fail(p, s, r);
    }

    double target_s = p.playhead_s + dt_s;
    if (p.following && dt_s > 0.0 && s.live()) {
        const uint64_t last = s.last_time_us();
        const uint64_t lag = s.follow_lag_us();
        if (last > lag && last - lag > playback_us(target_s)) target_s = seconds_of(last - lag);
    }
    const uint64_t target_us = playback_us(target_s);

    // Apply every frame up to the target.
    uint64_t t = 0;
    for (;;) {
        r = s.next_frame_time(AGES_REPLAY_LANE_PLAY, &t);
        if (r != AGES_OK) break;
        if (t > target_us) break;
        r = s.apply_frame(AGES_REPLAY_LANE_PLAY, AGES_REPLAY_APPLY_ALL_EVENTS);
        if (r != AGES_OK) return fail(p, s, r);
        p.applied_us = t;
    }
    if (r < 0 && r != AGES_ERR_NOT_FOUND) return fail(p, s, r);

    const bool starved = (r == AGES_REPLAY_PENDING && t <= target_us) ||
                         (r == AGES_ERR_NOT_FOUND && s.live() && target_us > s.last_time_us());
    if (starved) { // hold at the last data we have
        const uint64_t have = r == AGES_ERR_NOT_FOUND ? s.last_time_us() : p.applied_us;
        if (seconds_of(have) > p.playhead_s) p.playhead_s = seconds_of(have);
        p.waiting = true;
        p.ended = false;
        return AGES_REPLAY_PENDING;
    }
    p.waiting = false;

    if (r == AGES_ERR_NOT_FOUND && !s.live() && target_us >= s.last_time_us()) { // the end
        p.playhead_s = seconds_of(s.last_time_us());
        if (p.loop && dt_s > 0.0) {
            p.looped = true;
            return queue_seek(p, s, seconds_of(s.first_time_us()), false, true);
        }
        p.ended = true;
        return AGES_REPLAY_ENDED;
    }
    p.ended = false;
    p.playhead_s = target_s;
    return AGES_OK;
}

ages_result playback_seek(Playback& p, PlaybackSource& s, double time_s)
{
    if (time_s != time_s) return AGES_ERR_INVALID_ARG;
    if (p.failure != AGES_OK) return p.failure;
    if (!p.has_source) return AGES_ERR_STATE;
    p.looped = false;
    p.following = false;
    return queue_seek(p, s, time_s, false);
}

ages_result playback_jump_to_live(Playback& p, PlaybackSource& s)
{
    if (p.failure != AGES_OK) return p.failure;
    if (!p.has_source) return AGES_ERR_STATE;
    p.looped = false;
    p.following = true;
    return queue_seek(p, s, p.playhead_s, true);
}

} // namespace replay
} // namespace ages
