// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/ReplayHelper.h, Engine/Source/Runtime/Engine/Private/ReplayHelper.cpp,
//           Engine/Source/Runtime/Engine/Public/ReplayTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// When a keyframe is due, whether it is full or delta, what a delta must list, and the
// resumable writer of the keyframe image.
#ifndef AGES_REPLAY_KEYFRAME_POLICY_HPP
#define AGES_REPLAY_KEYFRAME_POLICY_HPP

#include "replay_internal.hpp"

namespace ages {
namespace replay {

static const uint32_t kKeyframeDefaultFullEvery = 6u;
static const uint32_t kKeyframeMaxFullEvery = 64u; // longest chain a reader accepts

// Plain data: saved with the recorder's hot-swap state.
struct KeyframePolicy {
    uint64_t interval_us;
    uint64_t last_time_us;
    uint32_t full_every;      // 1 = every keyframe is full
    uint32_t next_index;
    uint32_t chain_length;    // keyframes since (and including) the last full one
    uint32_t base_full_index;
    uint32_t requested;       // a keyframe is wanted at the next commit
    uint32_t requested_full;

    void init(uint64_t interval, uint32_t every, bool allow_delta);
    void request(bool full);
    bool due(uint64_t time_us) const;
    uint32_t next_kind() const;                  // AGES_REPLAY_KEYF_*
    // Index, base and chain bookkeeping after the keyframe was written.
    void written(uint64_t time_us, uint32_t kind);
};

// Delta bookkeeping. note_despawn runs before a committed object leaves the image;
// reset_keyframe_tracking after a keyframe was written.
bool note_despawn(Image& img, uint32_t slot);
void reset_keyframe_tracking(Image& img);

// Writes the keyframe image in slices of at most `max_items` objects or oids. The image
// must not change between begin() and done().
struct KeyframeWriter {
    uint32_t phase;
    uint32_t next;            // next item of the current phase
    uint32_t kind;

    ages_result begin(const Image& img, uint32_t kind_, const ages_replay_keyframe_prefix& prefix,
                      uint32_t segment_index, const char* segment_name, Buf& out);
    ages_result step(const Image& img, Buf& out, uint32_t max_items);
    bool done() const;
};

} // namespace replay
} // namespace ages

#endif
