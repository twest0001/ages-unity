// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/Input/{UIActionRouterTypes.cpp,CommonUIActionRouterBase.cpp,CommonUITypes.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Functions shared by the input_*.cpp files.
#ifndef AGES_UIFLOW_INPUT_INTERNAL_HPP
#define AGES_UIFLOW_INPUT_INTERNAL_HPP

#include "../src/uiflow_catalog.hpp"

namespace ages {
namespace uiflow {

constexpr uint32_t kMaxInputTags = 64;  // filter reasons, locks, held keys

// Whether the action's mapping for `type` lists `key` (any type's keys fire a
// binding; for gamepads the current family's entries replace the common ones).
// Returns the first matching entry, or null.
const ages_uiflow_key_def* find_key(const Catalog& catalog, const ages_uiflow_action_def& action, int32_t type,
                                    uint32_t family_id, uint32_t key_id);
// The entry shown for `type`: the first one that applies, or null.
const ages_uiflow_key_def* shown_key(const Catalog& catalog, const ages_uiflow_action_def& action, int32_t type,
                                     uint32_t family_id);
// 0 for a press; otherwise the seconds the binding must be held on this entry.
float hold_time_of(const Binding& binding, const ages_uiflow_key_def& key);

struct Candidate {
    uint64_t binding;
    uint32_t group;  // 0 = persistent, then one per receiving screen
};
// The bindings that can take input now, in dispatch order.
bool collect(Context& ctx, const Player& player, Array<Candidate>& out);

// Device activity of `type` (UE: SetCurrentInputType).
void set_input_type(Context& ctx, Player& player, int32_t type);
bool input_filtered(const Player& player, int32_t type);

}  // namespace uiflow
}  // namespace ages

#endif
