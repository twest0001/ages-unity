// AGES: derived from Unreal Engine 5.9.0 source, release branch commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/SmartObjects/Source/SmartObjectsModule/Public/SmartObjectRuntime.h
//           Engine/Plugins/Runtime/SmartObjects/Source/SmartObjectsModule/Private/SmartObjectRuntime.cpp
//           Engine/Plugins/Runtime/SmartObjects/Source/SmartObjectsModule/Private/SmartObjectSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Slot claim model: Free -> Claimed -> InUse -> Free, the rules for who may
// move a slot between those states, and the order in which a find rejects
// candidates (object enabled, slot tags, slot state).

#pragma once

#include <stdint.h>

#include "ages/ages_sobj.h"
#include "../../../epic/tags/tag_match.hpp"

namespace ages {
namespace sobj {

struct SlotRuntime {
    uint32_t state;   // AGES_SOBJ_SLOT_*
    uint32_t _pad0;
    uint64_t user;    // id of the claim that owns the slot, 0 when free
    uint64_t claimer; // host data stored with the claim
};

inline void slot_reset(SlotRuntime& slot)
{
    slot.state = AGES_SOBJ_SLOT_FREE;
    slot._pad0 = 0;
    slot.user = 0;
    slot.claimer = 0;
}

inline bool can_be_claimed(const SlotRuntime& slot, bool object_enabled)
{
    return object_enabled && slot.state == AGES_SOBJ_SLOT_FREE;
}

inline bool slot_claim(SlotRuntime& slot, bool object_enabled, uint64_t user, uint64_t claimer)
{
    if (!can_be_claimed(slot, object_enabled))
        return false;
    slot.state = AGES_SOBJ_SLOT_CLAIMED;
    slot.user = user;
    slot.claimer = claimer;
    return true;
}

// Only the user holding a Claimed slot can start using it, and only while the
// object is enabled.
inline bool slot_occupy(SlotRuntime& slot, bool object_enabled, uint64_t user)
{
    if (!object_enabled || slot.state != AGES_SOBJ_SLOT_CLAIMED || slot.user != user)
        return false;
    slot.state = AGES_SOBJ_SLOT_IN_USE;
    return true;
}

// Release by the owning user, from Claimed or InUse.
inline bool slot_release(SlotRuntime& slot, uint64_t user)
{
    if (slot.state != AGES_SOBJ_SLOT_CLAIMED && slot.state != AGES_SOBJ_SLOT_IN_USE)
        return false;
    if (slot.user != user)
        return false;
    slot_reset(slot);
    return true;
}

// Abort every claimed or used slot (object disabled or destroyed). `aborted` is
// called with (slot index, claim id, claimer) before each slot is freed.
template <class Aborted>
inline void abort_all(SlotRuntime* slots, uint32_t count, const Aborted& aborted)
{
    for (uint32_t i = 0; i < count; ++i) {
        SlotRuntime& slot = slots[i];
        if (slot.state == AGES_SOBJ_SLOT_CLAIMED || slot.state == AGES_SOBJ_SLOT_IN_USE) {
            aborted(i, slot.user, slot.claimer);
            slot_reset(slot);
        }
    }
}

// Does this slot pass the request filter? Distance is checked by the caller.
template <class IsA>
inline bool slot_matches(const ages_sobj_query& query,
                         const SlotRuntime& slot,
                         const ages_sobj_tags& slot_tags,
                         const ages_sobj_tags& object_tags,
                         bool object_enabled,
                         const IsA& is_a)
{
    if (!object_enabled)
        return false;
    const ages::tags::TagSet set = { slot_tags.ids, slot_tags.count, object_tags.ids, object_tags.count };
    if (!ages::tags::matches_query(set,
                                   query.require_all.ids, query.require_all.count,
                                   query.require_any.ids, query.require_any.count,
                                   query.exclude.ids, query.exclude.count,
                                   is_a))
        return false;
    return (query.state_mask & slot.state) != 0;
}

} // namespace sobj
} // namespace ages
