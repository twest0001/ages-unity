// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Effect, aggregator and definition entry points implemented in epic/src (derived
// code). Own code sees definitions only as opaque blobs and calls these.
#ifndef AGES_AB_IFACE_EFFECTS_HPP
#define AGES_AB_IFACE_EFFECTS_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

/* ---- definitions (epic/src/defs_validate.cpp) ------------------------------ */
// Structure checks of an EFFECT or ABILITY blob (header already checked).
ages_result def_validate(Host, int32_t kind, const void* blob, uint64_t size);
// What assets_link needs to resolve; `lookup` returns the blob that will be
// linked (pending or current) for an id of the given kind, or null.
struct LinkEnv {
    Context* ctx;
    const tags::Dictionary* dict;
    const uint8_t* (*lookup)(const LinkEnv&, uint64_t id, int32_t kind);
    bool (*has_curve_row)(const LinkEnv&, uint32_t row);
    bool (*has_attribute)(const LinkEnv&, uint32_t attribute);  // in any schema
    void* user;
};
// Resolve references and build the kind's link data; logs each problem.
bool def_link(const LinkEnv&, const Asset&, const uint8_t* blob, void** out_linked);
void def_link_free(Host, int32_t kind, void* linked);

/* ---- effects (epic/src/active_effects.cpp) --------------------------------- */
// Extra context for library-internal applications.
struct ApplyExtra {
    uint64_t parent = 0;           // remove with this effect
    int32_t parent_stacks = -1;
    const ActiveEffect* copy_tags_from = nullptr;  // capture source tags from this spec
};
ages_ab_apply_result effects_apply(World&, const ages_ab_effect_spec&, const ApplyExtra& extra = ApplyExtra());
// stacks < 0 = all. `expired` selects the OnComplete lists. False if stale.
bool effects_remove(World&, uint64_t effect, int32_t stacks, bool expired);
bool effects_matches(const World&, const ActiveEffect&, const ages_ab_effect_filter&);
uint32_t effects_remove_matching(World&, Actor&, const ages_ab_effect_filter&, int32_t stacks);
void effects_set_level(World&, ActiveEffect&, float level);
void effects_set_inhibited(World&, ActiveEffect&, bool inhibited);
void effects_shift_time(World&, ActiveEffect&, float seconds);
void effects_info(const World&, const ActiveEffect&, ages_ab_effect_info*);
float effects_time_remaining(const World&, const ActiveEffect&);  // -1 infinite
// Longest remaining time (and its duration) among effects granting any of
// `owning` (cooldowns). -1 infinite; false if none.
bool effects_cooldown(const World&, const Actor&, tags::Span owning, float* remaining, float* duration);
// Timers up to `now`: periodic executions and duration expiry, in time order.
void effects_advance(World&, Actor&, double now);
// Ongoing and removal requirements after tag changes.
void effects_tags_changed(World&, Actor&, const tags::CountChange*, uint32_t n);
void effects_run_deferred(World&, Actor&, const DeferredItem&);
// Re-read source captures and magnitudes and update the aggregator mods
// (dependency changed, level changed, definition relinked).
void effects_refresh(World&, ActiveEffect&);
// Cross-actor live captures, before RANGE. MAIN.
void effects_refresh_live_sources(World&, Actor&);
// Attributes of this actor changed: update effects that read them live (own
// effects and, in MAIN, effects on other actors).
void effects_attributes_changed(World&, Actor&, const uint32_t* columns, uint32_t n);
// Around an assets_link that replaces definitions: prepare while the old blobs
// are still there, then rebuild every live effect against the new ones.
void effects_relink_prepare(World&);
void effects_relink(World&);
void effects_mark_changed(World&, uint64_t def);  // load: the saved CRC differs
// Free the effects of an actor being destroyed (no events, no hooks).
void effects_destroy_all(World&, Actor&);
// Move the handles an actor freed inside RANGE to the collect list.
void effect_collect_freed(World&, Actor&);
// Free removed effects and their handles. MAIN, with nothing on the stack
// (end of every public mutator and of frame_end).
void effects_collect(World&);
// Rebuild tags, mods, dependents and timers from loaded effects.
void effects_rebuild(World&);
/* ---- effect storage (src/effect_pool.cpp) --------------------------------- */
// Effects are allocated by the block and reused, array storage included, so that
// applying one normally allocates nothing and those made together sit together.
ActiveEffect* effect_pool_take(World&);  // null when out of memory
void effect_pool_give(World&, ActiveEffect*);
void effect_pool_destroy(World&);

// Modifiers a spec would apply, for cost checks (Track B).
struct PreviewMod {
    uint32_t attribute;
    int32_t op;
    float magnitude;
};
bool effects_preview(World&, const ages_ab_effect_spec&, Array<PreviewMod>& out);

// Replicated form of one effect for Track C: the AEFF per-effect fields minus
// local handles (source actor, parent, children, grants). Deterministic bytes.
bool effects_net_write(const World&, const ActiveEffect&, BlobWriter&);
// Client: create (existing == 0) or update a replicated effect in place. No
// authority, immunity, stacking, chance or custom gates, no follow-up effects,
// no grants. Sets kEffectReplicated. Returns the handle, 0 on bad data.
uint64_t effects_net_read(World&, Actor&, uint64_t existing, BlobReader&);

// AEFF chunk body.
bool effects_save(const World&, BlobWriter&);
ages_result effects_load(World&, BlobReader&);

/* ---- aggregator (epic/src/aggregator.cpp) ----------------------------------- */
// Current value of a column from its base value and mods.
float aggregator_evaluate(const World&, const Actor&, uint32_t column, float base);
uint32_t aggregator_describe(const World&, const Actor&, uint32_t column, ages_ab_mod_info* out, uint32_t capacity);
// A modifier executed on a base value (instant and periodic).
float exec_mod_on_base(float base, int32_t op, float magnitude);

/* ---- look-ahead for walks over many actors -------------------------------- */
inline void prefetch_lines(const void* p, size_t bytes)
{
    const char* c = static_cast<const char*>(p);
    for (size_t at = 0; at < bytes; at += 64) __builtin_prefetch(c + at);
}

// Each effect and its data are separate blocks: while actor `i` is handled,
// start loading those of the actors after it.
inline void prefetch_effects(const World& w, uint32_t i)
{
    if (i + 6 < w.actors.size() && w.actors[i + 6]) __builtin_prefetch(w.actors[i + 6]->effects.data());
    if (i + 4 < w.actors.size() && w.actors[i + 4])
        for (const ActiveEffect* e : w.actors[i + 4]->effects) prefetch_lines(e, sizeof(ActiveEffect));
    if (i + 2 < w.actors.size() && w.actors[i + 2])
        for (const ActiveEffect* e : w.actors[i + 2]->effects) __builtin_prefetch(e->data.data());
}

}  // namespace ab
}  // namespace ages

#endif
