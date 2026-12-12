// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/ReplayHelper.h, Engine/Source/Runtime/Engine/Private/ReplayHelper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// The frame envelope of a DATA chunk: the writer here, FrameIterator / RecordIterator
// (declared in replay_internal.hpp) in replay_frame.cpp.
#ifndef AGES_REPLAY_FRAME_HPP
#define AGES_REPLAY_FRAME_HPP

#include "replay_internal.hpp"

namespace ages {
namespace replay {

// One frame being appended to a chunk buffer. begin_frame_envelope writes a header with
// empty size and count; the records are appended to the same buffer; end_frame_envelope
// patches both.
struct FrameEnvelope {
    uint64_t at;
};
bool begin_frame_envelope(Buf& out, FrameEnvelope* env, uint32_t segment_index, uint64_t time_us, uint32_t tick);
bool end_frame_envelope(Buf& out, const FrameEnvelope& env, uint32_t record_count);

} // namespace replay
} // namespace ages

#endif
