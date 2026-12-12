// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Own-code services shared with the derived code: linked schemas, curves, the
// calc VM, assets and world lifecycle.
#ifndef AGES_AB_RUNTIME_HPP
#define AGES_AB_RUNTIME_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

/* ---- curves (curves.cpp) --------------------------------------------------- */
float curve_eval_keys(const ages_ab_curve_key* keys, uint32_t count, float x);  // Hermite, clamped ends
float curve_eval(const Context&, uint32_t row_id, float x);                     // x for an unknown row
// value * curve(row, level); row 0 = constant.
float scalable_value(const Context&, const ages_ab_scalable&, float level);
ages_result curves_validate(const void* blob, uint64_t size);

/* ---- schemas (schema.cpp) -------------------------------------------------- */
struct SchemaColumn {
    uint32_t id;
    uint32_t column;
};
struct SchemaLink {
    explicit SchemaLink(Host h) : by_id(h, AGES_MEM_ASSET), order(h, AGES_MEM_ASSET) {}
    const ages_ab_attr_def* attributes = nullptr;
    const ages_ab_meta_rule* rules = nullptr;
    uint32_t count = 0, rule_count = 0;
    bool native_rules = false;      // a meta rule calc needs the main thread
    bool bounded = false;           // some attribute bound reads another attribute
    Array<SchemaColumn> by_id;      // sorted by id
    Array<uint32_t> order;          // columns, bounds before their users
};
ages_result schema_validate(const void* blob, uint64_t size);
// Builds the lookup and evaluation order; false on a bound cycle.
bool schema_link(Host, const uint8_t* blob, SchemaLink& out);
int32_t schema_column(const SchemaLink&, uint32_t attribute);
inline const SchemaLink& schema_of(const Actor& a) { return *static_cast<const SchemaLink*>(a.schema->linked); }
// Clamp to the column's bounds; attribute bounds read `current`.
float schema_clamp(const SchemaLink&, uint32_t column, float value, const float* current);

/* ---- calc programs (calc_vm.cpp) ------------------------------------------- */
ages_result calc_validate(Host, const void* blob, uint64_t size);
struct CalcInput {
    World* world;
    const float* captures;          // one per program capture
    uint32_t capture_count;
    const ages_ab_effect_spec* spec;  // may be null (meta rules without an effect)
    ages_ab_effect effect;
    ages_ab_actor source, target;
    float level, stacks, ability_level, meta, duration, period;
    tags::Span source_tags;         // expanded
    tags::Span target_tags;         // expanded
    tags::Span spec_tags;           // expanded asset + dynamic tags
};
inline const ages_ab_calc_program& calc_program(const Asset& a)
{
    return *reinterpret_cast<const ages_ab_calc_program*>(a.blob);
}
inline const ages_ab_calc_capture* calc_captures(const Asset& a)
{
    return reinterpret_cast<const ages_ab_calc_capture*>(a.blob + calc_program(a).captures.offset);
}
inline bool calc_is_native(const Asset& a) { return (calc_program(a).flags & AGES_AB_CALC_NATIVE) != 0; }
// Native and random programs may only run on the main thread.
bool calc_needs_main(const void* blob);
// False (and a zero result) if a native program is unbound, fails, or is called in RANGE.
bool calc_run(const Asset& calc, const CalcInput&, ages_ab_calc_result* out);

/* ---- assets (assets.cpp) ---------------------------------------------------- */
ages_result assets_register(Context&, const void* blob, uint64_t size);
ages_result assets_unregister(Context&, uint64_t id);
ages_result assets_link_all(Context&, uint32_t flags);
ages_result assets_bind_native(Context&, uint64_t calc, ages_ab_calc_native_fn, void* user);
void assets_destroy(Context&);

/* ---- worlds (world.cpp) ----------------------------------------------------- */
World* world_new(Context&, uint64_t handle, const ages_ab_world_desc&);
void world_destroy_all(World&);
Actor* actor_new(World&, uint64_t handle, const Asset& schema);
void actor_free(World&, Actor*);
// Attribute columns for a schema; values start at the defaults for the level.
bool actor_init_attributes(World&, Actor&);
bool watched(const World&, const Actor&, int32_t kind, uint32_t key);
void api_fill_core(ages_ability_api&);  // api.cpp
ages_result debug_actor(World&, Actor&, const ages_writer* out);  // debug_json.cpp

/* ---- frame (frame.cpp) ------------------------------------------------------ */
ages_result frame_begin(World&, float dt, uint32_t* out_ranges);
ages_result frame_range(World&, uint32_t begin, uint32_t end);
ages_result frame_end(World&);

/* ---- state (state_io.cpp) ---------------------------------------------------- */
ages_result state_save_all(Context&, const ages_writer* out);
ages_result state_load_all(Context&, const void* blob, uint64_t size);

}  // namespace ab
}  // namespace ages

#endif
