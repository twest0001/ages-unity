// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Calls between the ability C entry points (src/abilities_api.cpp), the record
// storage (src/grants.cpp) and the ability rules (epic/src). Own header: the
// rules are derived code, their declarations are not.
#ifndef AGES_AB_ABILITIES_IFACE_HPP
#define AGES_AB_ABILITIES_IFACE_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

// Grant::flags beyond the ABI's AGES_AB_GRANT_ACTIVATE_ONCE and
// AGES_AB_GRANT_PENDING_REMOVE (remove once no activation is left).
inline constexpr uint32_t kGrantClearPending = 0x200u;  // remove as soon as unlocked
inline constexpr uint32_t kGrantFromEffect = 0x400u;    // granted_by_effect is set

// DeferredItem::kind for abilities.
inline constexpr int32_t kDeferPassive = kDeferAbilityBase + 0;    // a = grant
inline constexpr int32_t kDeferTagTrigger = kDeferAbilityBase + 1; // a = tag, i = new count
inline constexpr int32_t kDeferAutoEnd = kDeferAbilityBase + 2;    // a = activation
inline constexpr int32_t kDeferCancel = kDeferAbilityBase + 3;     // spec tag sets: with / without; b = ignore

/* ---- records (src/grants.cpp) ---------------------------------------------- */
// Pointers are into per-actor arrays: they are invalid after any insert or erase
// on that actor. Keep handles, look up again.
Grant* grant_find(World&, uint64_t grant, Actor** out_actor);
Activation* activation_find(World&, uint64_t activation, Actor** out_actor);
uint64_t grant_insert(World&, Actor&, const Grant& proto);  // 0 = out of memory
void grant_erase(World&, Actor&, uint64_t grant);
// Takes proto.tags (host memory); frees it on failure.
uint64_t activation_insert(World&, Actor&, const Activation& proto);
void activation_erase(World&, Actor&, uint64_t activation);
// World time an operation happens at (the frame's target time inside a frame).
inline double ability_now(const World& w) { return w.in_frame ? w.frame_time : w.time; }

/* ---- rules (epic/src/ability_rules.cpp, abilities.cpp) ---------------------- */
struct GiveParams {
    const Asset* def = nullptr;
    uint64_t source_object = 0;
    uint64_t granted_by_effect = 0;
    uint32_t removal_policy = 0;
    float level = 1.0f;
    int32_t input_id = -1;
    uint32_t flags = 0;  // AGES_AB_GRANT_ACTIVATE_ONCE
    ages_tag_set dynamic_tags = {};
};
// Grant an ability: emits ABILITY_GRANTED, runs activate-once and passive
// activation (deferred when `defer_activation`). 0 if nothing was granted.
uint64_t abilities_give(World&, Actor&, const GiveParams&, bool defer_activation);
void abilities_clear(World&, uint64_t grant, bool remove_on_end);
// Whether the grant could activate right now (no trigger event).
void abilities_check(World&, Actor&, const Grant&, ages_ab_can_activate* out, uint32_t* out_fail_tag);
void abilities_try(World&, const ages_ab_activate_req&, ages_ab_activate_result* out);
int32_t abilities_commit_one(World&, uint64_t activation, uint32_t flags);  // AGES_AB_ACT_*
bool abilities_end_one(World&, uint64_t activation, bool cancelled);        // false if stale
// Empty `with` matches every ability. `ignore` = 0 for none.
void abilities_cancel_matching(World&, uint64_t actor, tags::Span with, tags::Span without, uint64_t ignore);
void abilities_input(World&, uint64_t actor, int32_t input_id, bool pressed);
uint32_t abilities_event(World&, const ages_ab_gameplay_event&);  // abilities triggered
// Net path (Track C): mirror an activation the server started. Owned, block and
// cancel tags, the active count and ABILITY_ACTIVATED only: no CanActivate,
// commit, effects or auto end. Returns the activation handle, or 0.
uint64_t abl_activate_remote(World&, Actor&, Grant&, ages_ab_pkey pkey, const ages_ab_gameplay_event* trigger);
// Net path (Track C): the server asked this client to try a local-only or
// predicted ability (ClientTryActivateAbility): the client's own TryActivate.
void abl_client_try_activate(World&, Actor&, Grant&, const ages_ab_gameplay_event* trigger,
                             ages_ab_activate_result* out);

}  // namespace ab
}  // namespace ages

#endif
