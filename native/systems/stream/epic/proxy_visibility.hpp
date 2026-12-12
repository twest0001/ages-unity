// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/HLOD/HLODRuntimeSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Proxy show/hide rule and warmup counting.
// Changes: proxies are array indices, not objects; a second request in the same
// frame does not count twice; warmup length comes from the world config.
#ifndef AGES_STREAM_EPIC_PROXY_VISIBILITY_HPP
#define AGES_STREAM_EPIC_PROXY_VISIBILITY_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

constexpr uint32_t kProxyWarmupFrames = 5;
constexpr uint32_t kNeverRequested = 0xFFFFFFFFu;

// A proxy is visible while the cell it stands in for is not.
inline bool proxy_visible(bool proxies_enabled, bool source_cell_visible)
{
    return proxies_enabled && !source_cell_visible;
}

// Blocking loads do not wait for warmup.
inline bool should_warmup(bool blocking, uint32_t warmup_frames) { return !blocking && warmup_frames > 0; }

struct WarmupState {
    uint32_t calls_until_ready = 0;
    uint32_t last_requested_frame = kNeverRequested;
};

// Call once per frame while the proxy is wanted ready. True while it still needs
// warmup; a request that skips a frame starts over.
bool prepare_to_warmup(WarmupState* state, uint32_t frame, uint32_t warmup_frames);

}  // namespace stream
}  // namespace ages

#endif
