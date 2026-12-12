// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal runtime structs of ages_ability (DESIGN section 3.2) and the runtime
// calls shared by own code (src/) and derived code (epic/src/). Never crosses the ABI.
//
// Threading: MAIN code may touch anything. RANGE code (frame_advance_range) may
// only touch the actor it advances: events go to Actor::events, cross-actor work
// to Actor::deferred, freed handles to Actor::freed_effects.
#ifndef AGES_AB_IFACE_WORLD_HPP
#define AGES_AB_IFACE_WORLD_HPP

#include "ages/ages_ability.h"
#include "ages/ages_ability_calc.h"
#include "ages/core/core.hpp"
#include "ages/tags_iface.hpp"

namespace ages {
namespace ab {

struct Context;
struct World;
struct Actor;
struct ActiveEffect;
// One attribute modifier of an active effect on its target. A column's
// aggregator is the actor's mods with that column, in the order they were added
// (evaluated by epic/src/aggregator.cpp).
struct AggMod {
    const ActiveEffect* effect;
    uint32_t modifier;  // index into the definition's modifiers
    int32_t op;
    int32_t channel;
    float magnitude;    // stack-adjusted
    uint32_t column;    // schema column it modifies
};
struct Journal;     // owned by Track C (net)

inline constexpr uint32_t kNone = 0xFFFFFFFFu;

struct Asset {
    uint64_t id = 0;
    int32_t kind = 0;
    uint32_t crc = 0;            // of the linked blob
    uint8_t* blob = nullptr;     // linked image; null until the first successful link
    uint64_t size = 0;
    uint8_t* pending = nullptr;  // registered since the last link
    uint64_t pending_size = 0;
    void* linked = nullptr;      // per-kind data built by assets_link
};

struct CurveRow {
    uint32_t row_id;
    uint32_t count;
    const ages_ab_curve_key* keys;  // into a linked CURVES blob
};

struct NativeCalc {
    uint64_t id;
    ages_ab_calc_native_fn fn;
    void* user;
};

/* ---- per-actor records ---------------------------------------------------- */
struct TagCount {
    uint32_t tag;
    int32_t count;
};

struct Watch {
    int32_t kind;  // AGES_AB_WATCH_*
    uint32_t key;
    int32_t count;
};

struct CueCount {
    uint32_t tag;
    int32_t count;
};

// An effect on another actor that reads one of this actor's attributes live.
struct Dependent {
    uint64_t effect;
};

// Owned by Track B (abilities); B adds fields. Plain data only.
struct Grant {
    uint64_t handle;
    const Asset* def;
    uint64_t source_object;
    uint64_t net_id;
    uint64_t granted_by_effect;  // 0 = granted directly
    float level;
    int32_t input_id;
    int32_t active_count;
    uint32_t flags;              // AGES_AB_GRANT_*
    uint32_t input_pressed;
    uint32_t removal_policy;     // for effect grants (AGES_AB_GRANTED_ABILITY_*)
    ages_tag_set dynamic_tags;
    uint32_t lock;               // > 0 while an operation holds the grant: removal waits
};

// Owned by Track B.
struct Activation {
    uint64_t handle;
    uint64_t grant;
    ages_ab_pkey pkey;
    int32_t mode;                // AGES_AB_ACTMODE_*
    uint32_t flags;              // AGES_AB_ACTIVATION_*
    double start_time;
    double auto_end_time;        // < 0 none
    ages_ab_gameplay_event trigger;
    uint32_t* tags;              // host memory: [owned tags][block tags] added at activation
    uint32_t owned_count, blocked_count;
};

// One active effect. `data` holds [src explicit tags][src expanded tags][magnitude
// values][captured attribute values] in one allocation (floats stored as bits).
// The first cache line holds what walks over an actor's effects read: applying
// another effect (handle, definition, flags), evaluating attributes (definition;
// the data only for mods with tag requirements) and the frame's timers (flags,
// duration, period, start and next period). Batch walks then load one line per
// effect. The effect pool (src/effect_pool.cpp) places effects on 64-byte
// boundaries.
struct ActiveEffect {
    explicit ActiveEffect(Host h) : data(h), children(h), grants(h) {}
    uint64_t handle = 0;
    const Asset* def = nullptr;
    uint32_t flags = 0;             // kEffect*
    float duration = -1.0f;         // -1 infinite
    float period = 0.0f;
    // Captured source tags: [actor + spec, explicit][the same with parents][actor only, explicit].
    uint32_t src_explicit = 0, src_expanded = 0, src_actor = 0;
    double start_time = 0;          // when the current duration started
    double next_period = 0;         // absolute time of the next periodic execution
    uint32_t mags = 0, caps = 0;
    // ---- second cache line
    Array<uint32_t> data;
    double period_origin = 0;
    uint64_t period_count = 0;      // executions scheduled from period_origin
    uint64_t frame_stamp = 0;       // frame of frame_execs
    uint32_t frame_execs = 0;       // periodic executions this frame (catch-up cap)
    int32_t parent_stacks = -1;     // stacks to remove when the parent is removed
    // ---- the rest
    ages_ab_effect_spec spec = {};  // stack_count is the current stack count
    uint64_t start_seq = 0;         // world frame counter when applied
    uint64_t order_seq = 0;         // when its mods were last added (rebuild order)
    uint64_t parent = 0;            // effect that applied this one (removed with it)
    Array<uint64_t> children;       // conditional effects to remove with this one
    Array<uint64_t> grants;         // granted ability handles (Track B)

    tags::Span source_explicit() const { return tags::Span{data.data(), src_explicit}; }
    tags::Span source_expanded() const { return tags::Span{data.data() + src_explicit, src_expanded}; }
    tags::Span source_actor() const { return tags::Span{data.data() + src_explicit + src_expanded, src_actor}; }
    uint32_t tag_words() const { return src_explicit + src_expanded + src_actor; }
    float* mag_values() { return reinterpret_cast<float*>(data.data() + tag_words()); }
    const float* mag_values() const { return reinterpret_cast<const float*>(data.data() + tag_words()); }
    float* captured() { return mag_values() + mags; }
    const float* captured() const { return mag_values() + mags; }
};

inline constexpr uint32_t kEffectInhibited = 1u;
inline constexpr uint32_t kEffectPredicted = 2u;
inline constexpr uint32_t kEffectRemoving = 4u;    // removal in progress / handle not yet freed
inline constexpr uint32_t kEffectLiveSource = 8u;  // reads the source actor live
inline constexpr uint32_t kEffectReplicated = 16u; // client copy: only the server expires, ticks or removes it
inline constexpr uint32_t kEffectTemporary = 32u;  // instant spec being executed, not in the list
inline constexpr uint32_t kEffectLiveTarget = 64u; // reads the target actor live

/* ---- deferred work (run in frame_end, in actor-id order) ------------------ */
inline constexpr int32_t kDeferApply = 1;          // apply `spec`; a = parent effect, i = parent stacks
inline constexpr int32_t kDeferExecute = 2;        // a = effect: periodic execution needing the main thread
inline constexpr int32_t kDeferRemoveEffect = 3;   // a = effect, i = stacks
inline constexpr int32_t kDeferAbilityBase = 100;  // Track B kinds start here
inline constexpr int32_t kDeferNetBase = 200;      // Track C kinds start here

struct DeferredItem {
    int32_t kind;
    int32_t i;
    uint64_t actor;
    uint64_t a, b;
    ages_ab_effect_spec spec;
};

struct Actor {
    explicit Actor(Host h)
        : base(h), current(h), mods(h), dirty(h), loose(h), blocked_loose(h), effects(h), grants(h),
          activations(h), watches(h), cues(h), dependents(h), changes(h), changes_work(h), events(h), deferred(h),
          freed_effects(h), scratch(h)
    {
        tags.init(h);
        blocked.init(h);
    }
    uint64_t handle = 0;
    const Asset* schema = nullptr;
    uint64_t user = 0, net_id = 0, owner_peer = 0;
    int32_t role = AGES_AB_ROLE_AUTHORITY;
    float level = 1.0f;
    uint32_t flags = 0;
    Array<float> base, current;       // schema column order
    Array<AggMod> mods;               // every attribute mod, in the order added (one block per actor)
    Array<uint8_t> dirty;             // per column
    uint32_t dirty_count = 0;
    Array<TagCount> loose;            // tags_add_loose and activation-owned tags (saved)
    Array<TagCount> blocked_loose;    // blocked-ability tags not from effects (saved)
    tags::CountContainer tags;        // loose + effect-granted
    tags::CountContainer blocked;     // blocked ability tags, all sources
    Array<ActiveEffect*> effects;     // application order
    Array<Grant> grants;              // grant order (Track B)
    Array<Activation> activations;    // Track B
    Array<Watch> watches;
    Array<CueCount> cues;
    Array<Dependent> dependents;
    Array<tags::CountChange> changes;  // tag changes not yet processed
    Array<tags::CountChange> changes_work;
    Array<ages_ab_event> events;       // RANGE output
    Array<DeferredItem> deferred;
    Array<uint64_t> freed_effects;     // handles to free in frame_end
    Array<uint32_t> scratch;
    int32_t activation_inhibit = 0;
    uint32_t cascade = 0;              // deferred items run this frame
    uint32_t processing_tags = 0;
    uint32_t flushing = 0;
    uint64_t order_seq = 0;            // ActiveEffect::order_seq source
    uint64_t net_seq = 0;              // Track C: replication dirty stamp
    uint32_t flush_hold = 0;           // Track C: while non-zero attr_flush leaves columns dirty
    double next_due = __builtin_inf();  // earliest activation timer (Track B)
};

struct World {
    World(Context* c, Host h)
        : ctx(c), actor_ids(h), actors(h), effect_ids(h), effects(h), grant_ids(h), grant_owner(h),
          activation_ids(h), activation_owner(h), events(h), queue(h), graveyard(h), temps(h), effect_blocks(h),
          spare_effects(h), host(h)
    {
    }
    Context* ctx;
    uint64_t handle = 0;
    ages_ab_world_desc desc = {};
    double time = 0;
    double frame_time = 0;             // target time of the open frame
    uint64_t frame_seq = 0;
    Rng rng;
    HandlePool actor_ids;
    Array<Actor*> actors;              // by slot index
    HandlePool effect_ids;
    Array<ActiveEffect*> effects;      // by slot index
    HandlePool grant_ids;              // Track B
    Array<uint64_t> grant_owner;       // grant slot -> actor handle
    HandlePool activation_ids;         // Track B
    Array<uint64_t> activation_owner;
    Array<ages_ab_event> events;
    uint32_t event_seq = 0;
    Array<DeferredItem> queue;         // frame_end work
    int32_t in_frame = 0;              // between frame_begin and frame_end
    int32_t in_range = 0;              // RANGE jobs may be running
    uint32_t depth = 0;                // recursion guard for immediate cascades
    Journal* net = nullptr;            // Track C
    Array<uint64_t> graveyard;         // effects removed in MAIN, freed when depth is 0
    Array<ActiveEffect*> temps;        // scratch specs for instant effects, by depth
    uint32_t temps_used = 0;
    Array<void*> effect_blocks;        // raw allocations; every effect not in `temps` lives in one
    Array<ActiveEffect*> spare_effects;  // unused ones, taken from the back
    Host host;
};

struct Context {
    Context(Host h) : host(h), assets(h, AGES_MEM_ASSET), world_ids(h), worlds(h), natives(h), curves(h, AGES_MEM_ASSET) {}
    Host host;
    Array<Asset*> assets;              // sorted by id
    HandlePool world_ids;
    Array<World*> worlds;              // by slot index
    Array<NativeCalc> natives;
    Array<CurveRow> curves;            // every linked row, sorted by row_id
    bool linked = false;               // a link succeeded since the last register
    uint64_t saved_size = 0;           // bytes of the last state blob
    tags::Dictionary dict;             // views the linked TAGS asset
    const Asset* tags_asset = nullptr;
    const Asset* cue_routes = nullptr;

    const Asset* find(uint64_t id) const;             // linked or not
    const Asset* find(uint64_t id, int32_t kind) const;  // linked only
};

inline void logf(const Context& ctx, int32_t level, const char* fmt, ...) AGES_PRINTF_ATTR(3, 4);
inline void logf(const Context& ctx, int32_t level, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    ctx.host.vlogf(level, "ability", fmt, args);
    va_end(args);
}

/* ---- lookup (null for a stale or foreign id) ------------------------------ */
World* world_from(ages_plugin_ctx* ctx, ages_ab_world world);
Actor* actor_from(World&, uint64_t actor);
ActiveEffect* effect_from(World&, uint64_t effect);

/* ---- events (src/events.cpp) ----------------------------------------------- */
// Zeroed record with kind, actor and user filled in.
ages_ab_event make_event(const Actor&, int32_t kind);
// Appends to the actor's buffer inside RANGE, else to the world queue.
void emit(World&, Actor&, const ages_ab_event&);
// Queue work for frame_end (RANGE) or the current MAIN drain.
void defer(World&, Actor&, const DeferredItem&);
// MAIN: run every queued item (and those they create) in order.
void run_queue(World&);

/* ---- tags on actors (src/tags_actor.cpp) ----------------------------------- */
// delta on the actor's tag container; `loose` also records it for saving.
// Emits TAG_CHANGED and queues the change; call actor_tags_process() when the
// operation is complete.
void actor_tags_add(World&, Actor&, uint32_t tag, int32_t delta, bool loose);
void actor_blocked_add(World&, Actor&, uint32_t tag, int32_t delta, bool loose);
// Runs reactions to queued tag changes: effect requirements, ability triggers,
// attribute recompute.
void actor_tags_process(World&, Actor&);
// Sorted unique ids of a tag set (for Span use); returns the count.
uint32_t sorted_ids(const ages_tag_set&, uint32_t out[AGES_TAG_SET_MAX]);

/* ---- attributes (src/attributes.cpp) --------------------------------------- */
int32_t attr_index(const Actor&, uint32_t attribute);   // -1 if the schema lacks it
float attr_current(const Actor&, uint32_t attribute);   // 0 if missing
void attr_mark_dirty(Actor&, uint32_t column);
void attr_mark_all_dirty(Actor&);
// Re-evaluate dirty columns in dependency order, clamp, emit ATTRIBUTE_CHANGED and
// update dependent effects. `cause` is the effect handle for events (or 0).
void attr_flush(World&, Actor&, uint64_t cause);
// Set a base value (clamped); recompute happens on attr_flush.
void attr_set_base(World&, Actor&, uint32_t column, float value, uint64_t cause);
// An executed modifier on a base value: apply op, clamp, run meta rules, flush.
// Returns false if the actor lacks the attribute.
bool attr_execute(World&, Actor&, uint32_t attribute, int32_t op, float magnitude, uint64_t cause,
                  const ActiveEffect* effect);

}  // namespace ab
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : c(h) {}
    ages::ab::Context c;
};

#endif
