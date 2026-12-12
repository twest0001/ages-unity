// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hooks the core calls into abilities. Track B replaces abilities_stub.cpp with
// its implementation (derived code in epic/src/abilities.*) and deletes the stub.
#ifndef AGES_AB_IFACE_ABILITIES_HPP
#define AGES_AB_IFACE_ABILITIES_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

class JsonWriter;

// The effect was newly applied (not inhibited yet): grant its abilities and
// record the handles in ActiveEffect::grants. May run in MAIN only.
void abl_on_effect_grants(World&, Actor&, ActiveEffect&);
// The effect is being removed: apply the grants' removal policies.
void abl_on_effect_removed(World&, Actor&, ActiveEffect&);
// Cancel activations whose ability tags have any of `with` (empty = all) and
// none of `without`. In RANGE the implementation must defer().
void abl_cancel_with_tags(World&, Actor&, tags::Span with, tags::Span without, Activation* ignore);
// Significant tag changes (count crossed 0), for triggers. Defer activations.
void abl_on_tags_changed(World&, Actor&, const tags::CountChange*, uint32_t n);
// Per-actor timers (auto-end) inside frame_advance_range; defer cross-actor work.
// Returns the next due time (+inf if none).
double abl_advance_actor(World&, Actor&, double now);
void abl_run_deferred(World&, Actor&, const DeferredItem&);  // kind >= kDeferAbilityBase
void abl_actor_destroy(World&, Actor&);                      // before the actor is freed
void abl_api_fill(ages_ability_api&);
// AGRN and AACV chunks: save writes whole chunks; load gets each chunk with the
// reader positioned at its payload and returns AGES_ERR_NOT_FOUND if not its tag.
bool abl_state_save(const World&, BlobWriter&);
ages_result abl_state_load(World&, BlobReader&, const ages_state_chunk&);
// Adds "grants" and "activations" members to the actor's debug object.
void abl_debug_json(const World&, const Actor&, JsonWriter&);
// Net path (Track C): start an activation locally under `pkey` (may be zero).
void abl_activate_local(World&, Actor&, Grant&, ages_ab_pkey pkey, const ages_ab_gameplay_event* trigger,
                        ages_ab_activate_result* out);

}  // namespace ab
}  // namespace ages

#endif
