// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundFrontend/Public/MetasoundTrigger.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundFrontend/Private/MetasoundTrigger.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0 (lead contract, docs/systems/audiograph/DESIGN.md section 6):
//  - TArray<int32> TriggeredFrames -> a fixed array of AGES_AG_MAX_TRIGGERS_PER_SLOT
//    frames, so a trigger lives in an instance arena, never allocates, and is a
//    trivially copyable, pointer-free value (saved as raw bytes across a hot swap).
//    When full, TriggerFrame drops the latest frame and counts it in `dropped`.
//  - The FOperatorSettings constructors become init(block_frames, ...); the
//    sample rate member is gone (no 5.9 method reads it).
//  - Algo::LowerBound/UpperBound become local binary searches with the same results.
//  - ensureMsgf on a negative frame becomes a silent ignore (no logging on the
//    audio thread); LexToString and AssignRawParameter are not ported (the
//    runtime's command queue calls trigger_frame instead).
//  - Names follow our style: Metasound::FTrigger -> ages::ag::Trigger.
#ifndef AGES_AG_EPIC_TRIGGER_HPP
#define AGES_AG_EPIC_TRIGGER_HPP

#include <stdint.h>

#include "ages/ages_audiograph.h"

namespace ages {
namespace ag {

// Sample-accurate trigger value. A trigger owned by an op is advanced by that op
// at the start of its execute (advance_block); triggers owned by the runtime
// (graph inputs, literals) are advanced after the block (DESIGN section 6.3).
struct Trigger {
    static constexpr int32_t kCapacity = (int32_t)AGES_AG_MAX_TRIGGERS_PER_SLOT;

    int32_t frames[kCapacity]; // sorted ascending; [0, count) valid
    int32_t count;
    int32_t block_frames;
    int32_t last_index_in_block; // number of frames < block_frames
    int32_t has_trigger;         // 0/1 (bool in 5.9)
    uint32_t dropped;            // frames refused because the array was full
    uint32_t _pad0;

    void init(int32_t in_block_frames, bool should_trigger)
    {
        count = 0;
        block_frames = in_block_frames;
        last_index_in_block = 0;
        has_trigger = 0;
        dropped = 0;
        _pad0 = 0;
        if (should_trigger) trigger_frame(0);
    }

    void init_at(int32_t in_block_frames, int32_t frame_to_trigger)
    {
        init(in_block_frames, false);
        trigger_frame(frame_to_trigger);
    }

    void trigger_frame(int32_t frame_to_trigger)
    {
        if (frame_to_trigger < 0) return;
        const int32_t at = lower_bound(frame_to_trigger);
        if (count == kCapacity) {
            ++dropped;
            if (at == kCapacity) return; // the new frame is the latest: drop it
            --count;                      // drop the current latest frame instead
        }
        for (int32_t i = count; i > at; --i) frames[i] = frames[i - 1];
        frames[at] = frame_to_trigger;
        ++count;
        if (frame_to_trigger < block_frames) update_last_trigger_index_in_block();
        has_trigger = 1;
    }

    void advance_block() { advance(block_frames); }

    void advance(int32_t num_frames)
    {
        if (!has_trigger) return;
        const int32_t num_to_remove = lower_bound(num_frames);
        if (num_to_remove) {
            for (int32_t i = num_to_remove; i < count; ++i) frames[i - num_to_remove] = frames[i];
            count -= num_to_remove;
        }
        if (count > 0) {
            for (int32_t i = 0; i < count; ++i) frames[i] -= num_frames;
        } else {
            has_trigger = 0;
        }
        update_last_trigger_index_in_block();
    }

    int32_t num() const { return count; }
    int32_t num_triggered_in_block() const { return last_index_in_block; }
    int32_t operator[](int32_t index) const { return frames[index]; }
    int32_t first() const { return count ? frames[0] : -1; }
    int32_t last() const { return count ? frames[count - 1] : -1; }
    bool is_triggered() const { return has_trigger != 0; }
    bool is_triggered_in_block() const { return last_index_in_block > 0; }
    explicit operator bool() const { return is_triggered_in_block(); }

    void reset()
    {
        count = 0;
        last_index_in_block = 0;
        has_trigger = 0;
    }

    void remove_after(int32_t starting_frame)
    {
        if (starting_frame <= 0) {
            reset();
        } else if (count > 0) {
            const int32_t beginning = upper_bound(starting_frame);
            if (count - beginning > 0) {
                count = beginning;
                update_last_trigger_index_in_block();
                has_trigger = count > 0;
            }
        }
    }

    // 5.9 ExecuteBlock: pre(begin, end) for frames before the first trigger in the
    // block, then on(begin, end) from each trigger to the next one (or the block end).
    template <typename Pre, typename On>
    void execute_block(Pre pre, On on) const
    {
        execute_frames(block_frames, last_index_in_block, pre, on);
    }

    // 5.9 LookAhead: the same over the next `num_frames` frames.
    template <typename Pre, typename On>
    void look_ahead(int32_t num_frames, Pre pre, On on) const
    {
        if (num_frames > 0) execute_frames(num_frames, lower_bound(num_frames), pre, on);
    }

private:
    template <typename Pre, typename On>
    void execute_frames(int32_t num_frames, int32_t last_trigger_index, Pre pre, On on) const
    {
        if (last_trigger_index <= 0) {
            pre(0, num_frames);
            return;
        }
        if (frames[0] > 0) pre(0, frames[0]);
        const int32_t next_to_last = last_trigger_index - 1;
        for (int32_t i = 0; i < next_to_last; ++i) on(frames[i], frames[i + 1]);
        on(frames[next_to_last], num_frames);
    }

    // First index whose frame is >= value (Algo::LowerBound).
    int32_t lower_bound(int32_t value) const
    {
        int32_t lo = 0, hi = count;
        while (lo < hi) {
            const int32_t mid = lo + (hi - lo) / 2;
            if (frames[mid] < value) lo = mid + 1; else hi = mid;
        }
        return lo;
    }

    // First index whose frame is > value (Algo::UpperBound).
    int32_t upper_bound(int32_t value) const
    {
        int32_t lo = 0, hi = count;
        while (lo < hi) {
            const int32_t mid = lo + (hi - lo) / 2;
            if (frames[mid] <= value) lo = mid + 1; else hi = mid;
        }
        return lo;
    }

    void update_last_trigger_index_in_block() { last_index_in_block = lower_bound(block_frames); }
};

static_assert(sizeof(Trigger) == 4 * (Trigger::kCapacity + 6), "Trigger is a flat POD value");

} // namespace ag
} // namespace ages

#endif
