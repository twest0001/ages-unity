// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Public/Retargeter/IKRetargetChainMapping.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: names in, index pairs out.

#ifndef AGES_EPIC_RETARGET_CHAIN_MAPPING_HPP
#define AGES_EPIC_RETARGET_CHAIN_MAPPING_HPP

#include "ages/ages_retarget.h"
#include "ages/epic/ages_retarget_defs.h"

namespace ages {
namespace retarget {

// One pair per target chain, in target order. `mode` is AGES_CHAIN_MAP_*.
void auto_map_chains(const char* const* source, uint32_t source_count, const char* const* target,
                     uint32_t target_count, int32_t mode, ages_chain_pair* out);

}  // namespace retarget
}  // namespace ages

#endif
