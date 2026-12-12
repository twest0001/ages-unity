// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/IKRetargetChainMapping.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: names in, index pairs out; existing mappings are not kept (the caller
// builds the list it wants from the result).

#include "epic/retarget/chain_mapping.hpp"

#include "src/util.hpp"

namespace ages {
namespace retarget {

void auto_map_chains(const char* const* source, uint32_t source_count, const char* const* target,
                     uint32_t target_count, int32_t mode, ages_chain_pair* out)
{
    for (uint32_t t = 0; t < target_count; ++t) {
        int32_t found = -1;
        if (mode == AGES_CHAIN_MAP_FUZZY) {
            float best = 0.2f;
            for (uint32_t s = 0; s < source_count; ++s) {
                const float score = name_similarity(target[t], source[s]);
                if (score > best) {
                    best = score;
                    found = int32_t(s);
                }
            }
        } else {
            for (uint32_t s = 0; s < source_count && found < 0; ++s)
                if (name_distance(target[t], source[s]) == 0) found = int32_t(s);
        }
        out[t] = {int32_t(t), found};
    }
}

}  // namespace retarget
}  // namespace ages
