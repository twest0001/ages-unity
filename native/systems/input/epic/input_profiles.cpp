// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/UserSettings/EnhancedInputUserSettings.cpp
//           (GetPlayerMappedKeysForRebuildControlMappings, QueryPlayerMappedKeys,
//           DoesMappingPassQueryOptions)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {

uint32_t device_class(const State& s, uint32_t key_id)
{
    const ages_input_key_desc* key = find_key(s, key_id);
    return key ? key->flags & (AGES_INPUT_KEY_GAMEPAD | AGES_INPUT_KEY_TOUCH | AGES_INPUT_KEY_GESTURE) : 0u;
}

uint32_t resolve_keys(const State& s, const Player& p, const ContextAsset& context, uint32_t profile_mappings_first,
                      uint32_t profile_mappings_count, const ages_input_mapping_def& mapping, uint32_t* out,
                      uint32_t capacity)
{
    uint32_t n = 0;
    auto emit = [&](uint32_t key_id) {
        if (key_id != AGES_INPUT_NONE && n < capacity) out[n++] = key_id;
    };
    if (mapping.name_id == AGES_INPUT_NONE || p.remaps.empty()) {
        emit(mapping.key_id);
        return n;
    }

    const uint32_t cls = device_class(s, mapping.key_id);
    const uint32_t self = uint32_t(&mapping - context.mappings);
    uint32_t slot = 0;
    uint32_t defaults = 0;
    for (uint32_t i = profile_mappings_first; i < profile_mappings_first + profile_mappings_count; ++i) {
        const ages_input_mapping_def& other = context.mappings[i];
        if (other.name_id != mapping.name_id || device_class(s, other.key_id) != cls) continue;
        if (i < self) ++slot;
        ++defaults;
    }

    uint32_t key_id = mapping.key_id;
    for (const ages_input_remap& r : p.remaps) {
        if (r.profile_id == p.profile_id && r.name_id == mapping.name_id && r.device_class == cls &&
            r.slot == int32_t(slot))
            key_id = r.key_id;
    }
    emit(key_id);

    if (slot == 0) {  // keys the player added past the defaults
        for (const ages_input_remap& r : p.remaps) {
            if (r.profile_id == p.profile_id && r.name_id == mapping.name_id && r.device_class == cls &&
                r.slot >= int32_t(defaults))
                emit(r.key_id);
        }
    }
    return n;
}

}  // namespace input
}  // namespace ages
