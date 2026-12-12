// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedInputSubsystemInterface.cpp
//           (QueryMapKeyInContextSet), Public/InputMappingQuery.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences: the mappings tested are the active profile's with the player's
// overrides applied, and a context that is not applied is AGES_ERR_NOT_FOUND.

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {

ages_result query_map_key(const State& s, const Player& p, uint32_t context_id, uint32_t action_id, uint32_t key_id,
                          uint32_t blocking_mask, ages_input_issue* out, uint32_t capacity, uint32_t* out_count,
                          int32_t* out_mappable)
{
    *out_count = 0;
    *out_mappable = 0;
    const ActionAsset* action = find_action(s, action_id);
    const ages_input_key_desc* key = find_key(s, key_id);
    if (!action || !key) return AGES_ERR_NOT_FOUND;

    uint32_t found = 0;
    bool mappable = true;
    auto report = [&](uint32_t issue, uint32_t in_context, uint32_t by_action) {
        if (found < capacity) out[found] = ages_input_issue{issue, in_context, by_action, 0};
        ++found;
        if (issue & blocking_mask) mappable = false;
    };

    // A key whose value type differs from the action's. A button on a 1D axis
    // (paired W and S) is intended and not reported.
    const int32_t wanted = action->header->value_type;
    if (wanted != key->value_type &&
        !(wanted == AGES_INPUT_VALUE_AXIS1 && key->value_type == AGES_INPUT_VALUE_BOOL)) {
        const uint32_t issue =
            key->value_type < wanted ? AGES_INPUT_ISSUE_TYPE_PROMOTION : AGES_INPUT_ISSUE_TYPE_DEMOTION;
        // Upstream adds the type issue without letting it block.
        if (found < capacity) out[found] = ages_input_issue{issue, 0, 0, 0};
        ++found;
    }

    // Applied contexts, highest priority first; equal priorities keep their order.
    Array<uint32_t> sorted(s.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < p.contexts.size(); ++i) {
        uint32_t at = sorted.size();
        while (at > 0 && p.contexts[sorted[at - 1]].priority < p.contexts[i].priority) --at;
        if (!sorted.insert(at, i)) return AGES_ERR_OUT_OF_MEMORY;
    }

    enum Stage { kPre, kMain, kPost };
    Stage stage = kPre;
    const bool consumes = (action->header->flags & AGES_INPUT_ACTION_CONSUME_INPUT) != 0;
    Array<uint32_t> keys(s.host, AGES_MEM_TEMP);
    if (!keys.resize(AGES_INPUT_MAX_REMAPS + 1)) return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t order : sorted) {
        const ContextAsset* c = find_context(s, p.contexts[order].context_id);
        if (!c) continue;
        if (stage == kMain) stage = kPost;
        else if (stage == kPre && c->id == context_id) stage = kMain;

        const ages_input_profile_def* range = &c->profiles[0];
        for (uint32_t i = 1; i < c->header->profile_count; ++i)
            if (c->profiles[i].profile_id == p.profile_id) range = &c->profiles[i];

        for (uint32_t i = 0; i < range->mapping_count; ++i) {
            const ages_input_mapping_def& m = c->mappings[range->first_mapping + i];
            const uint32_t n = resolve_keys(s, p, *c, range->first_mapping, range->mapping_count, m, keys.data(),
                                            keys.size());
            const ActionAsset* other = find_action(s, m.action_id);
            if (!other) continue;
            for (uint32_t k = 0; k < n; ++k) {
                if (keys[k] != key_id) continue;
                uint32_t issue = 0;
                if (stage == kPre && (other->header->flags & AGES_INPUT_ACTION_CONSUME_INPUT))
                    issue = AGES_INPUT_ISSUE_HIDDEN;
                else if (stage == kPost && consumes)
                    issue = AGES_INPUT_ISSUE_HIDES;
                else if (stage == kMain)
                    issue = AGES_INPUT_ISSUE_SAME_CONTEXT;
                if (other->header->flags & AGES_INPUT_ACTION_RESERVE_ALL) issue = AGES_INPUT_ISSUE_RESERVED;
                if (issue) report(issue, c->id, m.action_id);
            }
        }
    }

    if (stage == kPre) return AGES_ERR_NOT_FOUND;
    *out_count = found;
    *out_mappable = mappable ? 1 : 0;
    return found > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace input
}  // namespace ages
