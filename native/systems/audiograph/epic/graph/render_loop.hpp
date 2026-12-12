// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGenerator/Private/MetasoundGenerator.cpp
//           (FMetasoundGenerator::OnGenerateAudio, FillWithBuffer)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The overflow TArray is a fixed block in the caller's memory with a read
//    position, so frames are served from it instead of being removed from it.
//  - The block (inputs, execute, finished check, interleave, post execute) is the
//    caller's: this keeps the loop and the overflow and finish rules.
//  - FinishSample / bIsFinishTriggered become a count of real frames per block
//    (`overflow_valid`); a finished graph yields silent blocks.
//  - Counted in frames, not interleaved samples; no render timing or analyzers.
#ifndef AGES_AG_EPIC_RENDER_LOOP_HPP
#define AGES_AG_EPIC_RENDER_LOOP_HPP

#include <stdint.h>

namespace ages {
namespace ag {

// Fill `frames` frames: first what is left of the previous block, then whole blocks.
// Blocks provides:
//   int32_t& position();      next unread frame of the current block
//   int32_t block_frames();
//   int32_t valid_frames();   frames of the current block that are real audio
//   void next();              execute the next block and set position() to 0
//   void serve(int32_t from, int32_t count, uint32_t at);  frames [from, from+count)
//                             of the current block go to output frame `at`
// Returns the frames of real audio written (the rest of the request is silence).
template <class Blocks>
uint32_t generate(Blocks& blocks, uint32_t frames)
{
    uint32_t written = 0, real = 0;
    while (written < frames) {
        if (blocks.position() >= blocks.block_frames()) blocks.next();
        const int32_t from = blocks.position();
        uint32_t count = (uint32_t)(blocks.block_frames() - from);
        if (count > frames - written) count = frames - written;
        blocks.serve(from, (int32_t)count, written);
        const int32_t valid = blocks.valid_frames();
        if (from < valid) real += (uint32_t)(valid - from) < count ? (uint32_t)(valid - from) : count;
        blocks.position() = from + (int32_t)count;
        written += count;
    }
    return real;
}

} // namespace ag
} // namespace ages

#endif
