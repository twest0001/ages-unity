// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/DemoNetDriver.cpp,
//           Engine/Source/Runtime/Engine/Classes/Engine/DemoNetDriver.h,
//           Engine/Source/Runtime/NetworkReplayStreaming/NetworkReplayStreaming/Public/NetworkReplayStreaming.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// The playback control flow: play frames up to the playhead, hold when starved, end or
// loop, and seek as a resumable task (pick a keyframe, wait for data, load the keyframe
// chain, fast-forward, finalise). It owns no data: a PlaybackSource supplies frames,
// keyframes and a clock, and applies them.
#ifndef AGES_REPLAY_PLAYBACK_HPP
#define AGES_REPLAY_PLAYBACK_HPP

#include "ages/ages_replay.h"

#include <stdint.h>

namespace ages {
namespace replay {

// Two read positions: the one being played, and the one a seek builds up out of sight.
#define AGES_REPLAY_LANE_PLAY 0
#define AGES_REPLAY_LANE_SEEK 1

// Which events apply_frame delivers.
#define AGES_REPLAY_APPLY_ALL_EVENTS  0 // normal playback
#define AGES_REPLAY_APPLY_KEPT_EVENTS 1 // fast-forward: only KEEP_ON_SEEK, flagged
#define AGES_REPLAY_APPLY_NO_EVENTS   2 // fast-forward over frames already played once

#define AGES_REPLAY_STEP_MORE 3 // seek_load_step: another call is needed

struct PlaybackSource {
    // AGES_OK once the header and index are loaded; AGES_REPLAY_PENDING until then.
    virtual ages_result ready() = 0;
    virtual uint64_t first_time_us() const = 0; // keyframe 0
    virtual uint64_t last_time_us() const = 0;  // end of the data known so far
    virtual bool live() const = 0;              // still being written
    virtual uint64_t follow_lag_us() const = 0; // how far behind the newest data following may stay
    virtual ages_result refresh() = 0;          // look for new data: AGES_OK or PENDING

    virtual int32_t keyframe_at_or_before(uint64_t t_us) const = 0; // -1 if none
    virtual int32_t newest_keyframe() const = 0;
    virtual uint64_t keyframe_time_us(int32_t keyframe) const = 0;

    // The next unapplied frame of a lane. AGES_OK: *t_us is its time. PENDING: its data has
    // been asked for and *t_us is the earliest time it can have. NOT_FOUND: no known data.
    virtual ages_result next_frame_time(int lane, uint64_t* t_us) = 0;
    // Applies the frame next_frame_time just reported and moves past it.
    virtual ages_result apply_frame(int lane, int events) = 0;
    // AGES_OK when every frame <= t_us of the play lane can be applied without waiting.
    virtual ages_result frames_ready(uint64_t t_us) = 0;

    virtual ages_result seek_begin(int32_t keyframe) = 0; // start an empty state on the seek lane
    virtual ages_result seek_load_step() = 0;   // one keyframe of the chain: OK done, STEP_MORE, PENDING
    // Report the differences and make the seek state current. silent: objects that survive
    // are not reported (the state is only being rebuilt).
    virtual ages_result seek_commit(bool silent) = 0;
    virtual void seek_abort() = 0;
    virtual void skip_commit() = 0;             // a skip on the play lane finished: report survivors as changed

    virtual uint64_t now_ns() const = 0;

protected:
    ~PlaybackSource() = default;
};

#define AGES_REPLAY_SEEK_REFRESH 0u // jump to live: waiting for the newest data
#define AGES_REPLAY_SEEK_PICK    1u // choose the keyframe
#define AGES_REPLAY_SEEK_CHAIN   2u // loading the keyframe chain
#define AGES_REPLAY_SEEK_FORWARD 3u // fast-forwarding to the target

struct SeekTask {
    bool active = false;
    bool to_live = false;
    uint32_t phase = AGES_REPLAY_SEEK_PICK;
    double target_s = 0.0;      // as requested
    uint64_t target_us = 0;     // clamped; valid after PICK
    uint64_t applied_us = 0;    // newest frame in the seek state
    bool suppress = false;      // events up to played_us were already delivered
    uint64_t played_us = 0;
    uint64_t started_ns = 0;    // jump to live: when the wait for new data began
    bool play_all = false;      // deliver every event passed, not only the kept ones
    bool silent = false;        // rebuilding the state at the playhead (after a hot-swap)
    bool then_active = false;   // a seek to run once the rebuild is done
    bool then_to_live = false;
    double then_target_s = 0.0;
};

struct Playback {
    // configuration
    bool loop = false;
    uint64_t max_ff_ns = 0;       // fast-forward budget per call, 0 = unlimited
    uint64_t buffer_ahead_us = 0; // live sources: how early to look for new data

    // state
    bool has_source = false;
    bool loaded = false;          // the first keyframe has been applied
    bool ended = false;
    bool waiting = false;
    bool looped = false;          // the last advance wrapped
    bool following = false;       // stay at the live edge
    ages_result failure = AGES_OK;
    double playhead_s = 0.0;
    uint64_t applied_us = 0;      // newest frame applied to the current state
    SeekTask seek;
};

uint64_t playback_us(double seconds);                     // rounded, clamped to >= 0
uint32_t playback_state(const Playback& p);               // AGES_REPLAY_PSTATE_*
void playback_start(Playback& p);                         // a source was set: load keyframe 0
void playback_reset(Playback& p);                         // back to "no source"
// A source was set on a player whose playhead, flags and pending seek were restored from
// saved state: rebuild the state at the playhead without reporting it, then resume.
void playback_restore(Playback& p);
// The rebuild playback_restore() set up, run on its own: a seek that was waiting stays pending.
ages_result playback_rebuild(Playback& p, PlaybackSource& s);
void playback_fail(Playback& p, PlaybackSource& s, ages_result why);

// AGES_OK, AGES_REPLAY_PENDING, AGES_REPLAY_ENDED or a failure (which is sticky).
ages_result playback_advance(Playback& p, PlaybackSource& s, double dt_s);
ages_result playback_seek(Playback& p, PlaybackSource& s, double time_s);
ages_result playback_jump_to_live(Playback& p, PlaybackSource& s);

} // namespace replay
} // namespace ages

#endif // AGES_REPLAY_PLAYBACK_HPP
