// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionStreamingPolicy.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See stream_policy.hpp for the changes.
#include "epic/stream_policy.hpp"

namespace ages {
namespace stream {

uint32_t policy_op(int32_t current, int32_t wanted)
{
    if (wanted == current) return AGES_STREAM_OP_NONE;
    if (wanted == AGES_STREAM_UNLOADED) return AGES_STREAM_OP_UNLOAD;
    if (current == AGES_STREAM_UNLOADED) return AGES_STREAM_OP_LOAD;
    return wanted == AGES_STREAM_ACTIVATED ? AGES_STREAM_OP_ACTIVATE : AGES_STREAM_OP_DEACTIVATE;
}

}  // namespace stream
}  // namespace ages
