// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/PCGPointOperationElementBase.h, PCGTimeSlicedElementBase.h,
//   Public/PCGContext.h, Private/PCGElement.cpp, Private/PCGSettings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// What every node element shares: settings and inputs, publishing, selectors,
// settings validation and the time-sliced per-point loop.
#ifndef AGES_PCG_EPIC_NODES_COMMON_HPP
#define AGES_PCG_EPIC_NODES_COMMON_HPP

#include <stddef.h>

#include "ages/ages_pcg_nodes.h"
#include "epic/data/data.hpp"
#include "epic/data/spatial.hpp"
#include "epic/random/random.hpp"

namespace ages {
namespace pcg {
namespace nodes {

/* ---- constants -------------------------------------------------------------- */
// Pin and attribute names are ages_name_id values; this is the same hash at
// compile time, so pin tables need no static constructors.
constexpr uint32_t name_hash(const char* s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= static_cast<uint8_t>(*s++);
        h *= 16777619u;
    }
    return h;
}

constexpr uint32_t kChunk = 4096;  // points per slice of a splittable node

inline double units_per_meter(const ages_space& s) { return s.meters_per_unit > 0 ? 1.0 / s.meters_per_unit : 1.0; }
inline double units_per_cm(const ages_space& s) { return units_per_meter(s) * 0.01; }

/* ---- context ---------------------------------------------------------------- */
template <class T>
const T& settings(const TaskCtx& ctx)
{
    return *static_cast<const T*>(ctx.settings);
}
inline Frame frame_of(const TaskCtx& ctx) { return Frame::from_space(*ctx.space); }
inline uint32_t item_count(const TaskCtx& ctx, uint32_t pin)
{
    return pin < ctx.input_count ? ctx.inputs[pin].count : 0;
}
inline const Data* item(const TaskCtx& ctx, uint32_t pin, uint32_t i) { return ctx.inputs[pin].items[i]; }

Step fail(TaskCtx& ctx, const char* message);       // reports an error, returns Step::Error
void warn(TaskCtx& ctx, const char* message);
inline Step out_of_memory(TaskCtx& ctx) { return fail(ctx, "out of memory"); }

// Publishes a new item, freeing it if the sink refuses it.
bool publish(TaskCtx& ctx, uint32_t out_pin, Data* d);

/* ---- creation --------------------------------------------------------------- */
// A new point item with `n` default points and matching attribute rows.
PointData* new_points(TaskCtx& ctx, uint32_t n);
// A new output item for data derived from the current cell.
inline void init_seed_quantum(TaskCtx& ctx, PcgData* d) { d->seed_quantum = ctx.cell->seed_quantum; }

/* ---- the cell ---------------------------------------------------------------- */
// Inside the generator box and owned by the cell.
bool point_in_cell(const CellInfo& cell, const ages_space& space, const Vec3& host_position);

/* ---- spatial inputs as points ------------------------------------------------ */
// A point view of a spatial input: the item itself, or a temporary sampling of it.
struct PointsRef {
    const PointData* data = nullptr;
    PointData* owned = nullptr;
};
// False (with `data` null) for non-spatial data, which is skipped with a warning.
// Sets *failed on a real error.
bool to_points(TaskCtx& ctx, const Data* d, PointsRef* out, bool* failed);
void release(PointsRef& ref);

/* ---- selectors -------------------------------------------------------------- */
// The selector at a settings string offset; `fallback` when unset or empty.
bool read_selector(const Strings& strings, uint32_t offset, const Selector& fallback, Selector* out);

/* ---- lists ------------------------------------------------------------------- */
inline bool list_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Calls fn(const char*) for every entry of a comma separated list, skipping empty
// ones: entries are trimmed, or split at white space too, or taken as written.
// False when fn does, or when an entry is too long.
enum : uint32_t { LIST_AS_WRITTEN = 0, LIST_TRIM, LIST_SPLIT_SPACE };
template <class F>
bool each_listed(const char* text, uint32_t mode, F fn)
{
    char entry[256];
    while (text && *text) {
        const char* end = text;
        while (*end && *end != ',' && !(mode == LIST_SPLIT_SPACE && list_space(*end))) ++end;
        const char *a = text, *b = end;
        if (mode == LIST_TRIM) {
            while (a < b && list_space(*a)) ++a;
            while (b > a && list_space(b[-1])) --b;
        }
        const size_t n = size_t(b - a);
        if (n >= sizeof entry) return false;
        if (n) {
            for (size_t i = 0; i < n; ++i) entry[i] = a[i];
            entry[n] = 0;
            if (!fn(static_cast<const char*>(entry))) return false;
        }
        text = *end ? end + 1 : end;
    }
    return true;
}

/* ---- text -------------------------------------------------------------------- */
// The original compares strings without case; only ASCII is folded here.
inline char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
int compare_no_case(const char* a, const char* b);
bool contains_no_case(const char* text, const char* part);
// '*' is any run of characters, '?' any one.
bool matches_wildcard(const char* text, const char* pattern);

/* ---- constants in the settings section --------------------------------------- */
// Type 0 reads as the double 0, the original's default constant.
bool read_constant(const Strings& strings, const ages_pcg_constant& c, Value* out);
bool check_constant(const Strings& strings, const ages_pcg_constant& c, DiagSink& diag, const char* field);

/* ---- settings validation ----------------------------------------------------- */
bool bad_setting(DiagSink& diag, const char* field);
bool check_enum(DiagSink& diag, uint32_t value, uint32_t max, const char* field);
bool check_finite(DiagSink& diag, const double* values, uint32_t n, const char* field);
bool check_finite(DiagSink& diag, const float* values, uint32_t n, const char* field);
bool check_vec(DiagSink& diag, const ages_pcg_dvec3& v, const char* field);
bool check_selector(const Strings& strings, uint32_t offset, DiagSink& diag, const char* field);
// An array in the settings section; null with a diagnostic when out of range.
const void* check_array(const Strings& strings, uint64_t offset, uint64_t count, uint64_t stride, uint32_t align,
                        DiagSink& diag, const char* field);
bool no_settings(const void*, const Strings&, DiagSink&);
float no_influence(const void*, const ages_space&);

/* ---- time-sliced per-point loop ----------------------------------------------
 * Used by nodes that map each input item to one output item with the same points
 * (optionally dropping some). Op provides:
 *
 *   static constexpr bool kFilter;  // points with keep[i] == 0 are dropped
 *   // May `range` run concurrently on disjoint ranges of one item?
 *   static bool parallel(TaskCtx&, const PointData* in);
 *   // Prepare `out` (a clone of the input): allocate every column written.
 *   static bool prepare(TaskCtx&, const PointData* in, PointData* out);
 *   static bool range(TaskCtx&, const PointData* in, PointData* out, uint8_t* keep,
 *                     uint32_t begin, uint32_t end);
 */
struct MapItem {
    PointData* owned_in;
    const PointData* in;
    PointData* out;
    uint8_t* keep;
    uint32_t first_slice, slices;
    uint32_t failed;
};
struct MapState : TaskState {
    ages::Array<MapItem> items;
};

typedef bool (*MapPrepareFn)(TaskCtx&, const PointData*, PointData*);
typedef bool (*MapRangeFn)(TaskCtx&, const PointData*, PointData*, uint8_t*, uint32_t, uint32_t);
typedef bool (*MapParallelFn)(TaskCtx&, const PointData*);
struct MapOps {
    bool filter;
    MapParallelFn parallel;
    MapPrepareFn prepare;
    MapRangeFn range;
};
Step map_prepare(TaskCtx& ctx, const MapOps& ops);
Step map_slice(TaskCtx& ctx, uint32_t slice, const MapOps& ops);
Step map_finish(TaskCtx& ctx, const MapOps& ops);

template <class Op>
struct MapNode {
    static MapOps ops() { return MapOps{Op::kFilter, &Op::parallel, &Op::prepare, &Op::range}; }
    static Step prepare(TaskCtx& ctx) { return map_prepare(ctx, ops()); }
    static Step slice(TaskCtx& ctx, uint32_t i) { return map_slice(ctx, i, ops()); }
    static Step finish(TaskCtx& ctx) { return map_finish(ctx, ops()); }
};

/* ---- registration ------------------------------------------------------------ */
void add_modifier_nodes(NodeRegistry& r);  // point_mods.cpp
void add_pair_nodes(NodeRegistry& r);      // point_pairs.cpp
void add_spatial_nodes(NodeRegistry& r);   // spatial_ops.cpp
void add_spline_nodes(NodeRegistry& r);    // spline_sampler.cpp
void add_raycast_nodes(NodeRegistry& r);   // world_raycast.cpp
void add_volume_mesh_nodes(NodeRegistry& r);  // volume_mesh_sampler.cpp
void add_attribute_nodes(NodeRegistry& r);    // attribute_nodes.cpp
void add_tag_flow_nodes(NodeRegistry& r);     // tag_flow_nodes.cpp
void add_maths_nodes(NodeRegistry& r);        // maths_nodes.cpp
void add_io_nodes(NodeRegistry& r);
void add_sampler_nodes(NodeRegistry& r);
void add_point_nodes(NodeRegistry& r);
void add_spawner_nodes(NodeRegistry& r);

constexpr PinSpec pin_in(const char* label, uint32_t mask, uint32_t flags = 0)
{
    return PinSpec{name_hash(label), AGES_PCG_PIN_IN, mask, flags};
}
constexpr PinSpec pin_out(const char* label, uint32_t mask)
{
    return PinSpec{name_hash(label), AGES_PCG_PIN_OUT, mask, 0};
}

template <uint32_t N>
NodeKind make_kind(int32_t kind, const char* name, uint32_t flags, const PinSpec (&pins)[N])
{
    NodeKind k = {};
    k.kind = kind;
    k.version = 1;
    k.flags = flags;
    k.pins = pins;
    k.pin_count = N;
    k.name = name;
    k.validate = &no_settings;
    k.influence = &no_influence;
    return k;
}

// The usual point node: "In" (spatial, sampled to points) and "Out".
constexpr PinSpec kPointPins[] = {pin_in("In", AGES_PCG_DATA_SPATIAL), pin_out("Out", AGES_PCG_DATA_POINT)};

// A node over the time-sliced per-point loop.
template <class Op, class Settings>
NodeKind map_kind(int32_t kind, const char* name, uint32_t flags, const Settings& defaults,
                  bool (*validate)(const void*, const Strings&, DiagSink&))
{
    NodeKind k = make_kind(kind, name, flags, kPointPins);
    k.settings_size = sizeof(Settings);
    k.default_settings = &defaults;
    k.validate = validate;
    k.prepare = &MapNode<Op>::prepare;
    k.run_slice = &MapNode<Op>::slice;
    k.finish = &MapNode<Op>::finish;
    return k;
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages

#endif
