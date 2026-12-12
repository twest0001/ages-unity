// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGStaticMeshSpawner.cpp,
//   Private/MeshSelectors/PCGMeshSelectorWeighted.cpp, PCGMeshSelectorByAttribute.cpp,
//   PCGMeshSelectorWeightedByCategory.cpp, Private/InstanceDataPackers/PCGInstanceDataPackerByAttribute.cpp,
//   PCGInstanceDataPackerBase.cpp, Private/Elements/PCGDebugElement.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Spawners (mesh and prefab) and the debug node: they emit spawn batches.
#include <algorithm>

#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr PinSpec kPins[] = {pin_in("In", AGES_PCG_DATA_SPATIAL), pin_out("Out", AGES_PCG_DATA_POINT)};
constexpr PinSpec kDebugPins[] = {pin_in("In", AGES_PCG_DATA_SPATIAL), pin_out("Out", AGES_PCG_DATA_SPATIAL)};

/* ---- settings ------------------------------------------------------------------ */
const ages_pcg_spawner_settings kSpawnerDefaults = {0, 0, 0, AGES_PCG_MESHSEL_WEIGHTED, AGES_PCG_NONE, 0, 1, 0, 1, 0};

bool validate_spawner(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_spawner_settings*>(p);
    if (!check_enum(diag, s.selector, AGES_PCG_MESHSEL_WEIGHTED_BY_CATEGORY, "selector") ||
        !check_enum(diag, s.packer_count, AGES_PCG_MAX_CUSTOM_FLOATS, "packer_count") ||
        !check_selector(strings, s.attribute_sel, diag, "attribute_sel"))
        return false;
    if (s.entry_count) {
        const auto* e = static_cast<const ages_pcg_spawn_entry*>(
            check_array(strings, s.entries_offset, s.entry_count, sizeof(ages_pcg_spawn_entry), 8, diag, "entries"));
        if (!e) return false;
        for (uint32_t i = 0; i < s.entry_count; ++i) {
            if (!check_vec(diag, e[i].local_bounds.min, "local_bounds") ||
                !check_vec(diag, e[i].local_bounds.max, "local_bounds"))
                return false;
        }
    }
    if (s.packer_count) {
        const auto* sel = static_cast<const uint32_t*>(
            check_array(strings, s.packer_offset, s.packer_count, sizeof(uint32_t), 4, diag, "packer"));
        if (!sel) return false;
        for (uint32_t i = 0; i < s.packer_count; ++i)
            if (!check_selector(strings, sel[i], diag, "packer")) return false;
    }
    return true;
}

/* ---- selection ------------------------------------------------------------------ */
struct Weighted {  // entries of one category (or all of them), cumulative weights
    uint32_t category;
    uint32_t count;
    uint32_t* entries;
    int32_t* cumulative;
};

struct Spawner {
    const ages_pcg_spawner_settings* s;
    const ages_pcg_spawn_entry* entries;
    const uint32_t* packer;
    Weighted* groups;
    uint32_t group_count;
    ages::Array<uint64_t> loose_assets;  // by-attribute assets that no entry lists
};

bool make_group(TaskCtx& ctx, const Spawner& sp, uint32_t category, const uint32_t* categories, Weighted* g)
{
    const uint32_t n = sp.s->entry_count;
    g->category = category;
    g->count = 0;
    g->entries = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    g->cumulative = ctx.scratch->alloc<int32_t>(n ? n : 1);
    if (!g->entries || !g->cumulative) return false;
    int64_t total = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const ages_pcg_spawn_entry& e = sp.entries[i];
        if (e.weight <= 0 || (categories && categories[i] != category)) continue;
        total += e.weight;
        if (total > INT32_MAX) break;
        g->entries[g->count] = i;
        g->cumulative[g->count++] = static_cast<int32_t>(total);
    }
    return true;
}

bool build_groups(TaskCtx& ctx, Spawner* sp)
{
    const uint32_t n = sp->s->entry_count;
    sp->groups = ctx.scratch->alloc<Weighted>(n ? n : 1);
    if (!sp->groups) return false;
    if (sp->s->selector == AGES_PCG_MESHSEL_WEIGHTED) {
        sp->group_count = 1;
        return make_group(ctx, *sp, 0, nullptr, &sp->groups[0]);
    }
    if (sp->s->selector != AGES_PCG_MESHSEL_WEIGHTED_BY_CATEGORY) return true;
    uint32_t* categories = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    if (!categories) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const char* text = ctx.strings->at(sp->entries[i].category);
        categories[i] = ctx.strings->intern(text ? text : "");
    }
    for (uint32_t i = 0; i < n; ++i) {
        bool seen = false;
        for (uint32_t g = 0; g < sp->group_count && !seen; ++g) seen = sp->groups[g].category == categories[i];
        if (!seen && !make_group(ctx, *sp, categories[i], categories, &sp->groups[sp->group_count++])) return false;
    }
    return true;
}

// The weighted pick on the point's own stream, or -1.
int32_t pick_entry(const Weighted& g, int32_t node_seed, int32_t point_seed)
{
    if (!g.count) return -1;
    RandomStream stream(compute_seed(node_seed, point_seed));
    const int32_t pick = stream.rand_range(0, g.cumulative[g.count - 1] - 1);
    uint32_t i = 0;
    while (i < g.count && g.cumulative[i] <= pick) ++i;
    return i < g.count ? static_cast<int32_t>(g.entries[i]) : -1;
}

struct Choice {
    uint32_t entry;  // AGES_PCG_NONE: no instance for this point
    uint32_t point;
    uint64_t asset;
};

bool choose(TaskCtx& ctx, Spawner& sp, const PointData* in, Choice* out)
{
    const auto& s = *sp.s;
    const uint32_t n = in->points.size();
    for (uint32_t i = 0; i < n; ++i) out[i] = Choice{AGES_PCG_NONE, i, 0};

    Selector sel = selector_none();
    const AccessTarget target = access(static_cast<const PcgData*>(in));
    if (s.selector != AGES_PCG_MESHSEL_WEIGHTED) {
        if (!read_selector(*ctx.strings, s.attribute_sel, selector_none(), &sel) || !sel.valid()) {
            warn(ctx, "the selector needs an attribute");
            return true;
        }
        sel = selector_resolve(sel, in->last, nullptr);
        const int32_t type = selector_type(target, sel);
        const bool ok = s.selector == AGES_PCG_MESHSEL_BY_ATTRIBUTE
                            ? type == AGES_PCG_ATTR_ASSET
                            : type == AGES_PCG_ATTR_STRING || type == AGES_PCG_ATTR_NAME;
        if (!ok) {
            warn(ctx, "the selection attribute is missing or has the wrong type");
            return true;
        }
    }

    for (uint32_t i = 0; i < n; ++i) {
        int32_t entry = -1;
        uint64_t asset = 0;
        Value v;
        if (s.selector == AGES_PCG_MESHSEL_WEIGHTED) {
            entry = pick_entry(sp.groups[0], ctx.seed, in->points.seed.get(i));
        } else if (!selector_read(target, sel, i, &v)) {
            continue;
        } else if (s.selector == AGES_PCG_MESHSEL_BY_ATTRIBUTE) {
            asset = v.u;
            if (!asset) continue;
            for (uint32_t e = 0; e < s.entry_count && entry < 0; ++e)
                if (sp.entries[e].asset_id == asset) entry = static_cast<int32_t>(e);
            if (entry < 0) {
                uint32_t k = 0;
                while (k < sp.loose_assets.size() && sp.loose_assets[k] != asset) ++k;
                if (k == sp.loose_assets.size() && !sp.loose_assets.push(asset)) return false;
                entry = static_cast<int32_t>(s.entry_count + k);
            }
        } else {
            const uint32_t category = static_cast<uint32_t>(v.u);
            for (uint32_t g = 0; g < sp.group_count; ++g) {
                if (sp.groups[g].category != category) continue;
                entry = pick_entry(sp.groups[g], ctx.seed, in->points.seed.get(i));
                break;
            }
        }
        if (entry < 0) continue;
        out[i].entry = static_cast<uint32_t>(entry);
        out[i].asset = asset ? asset : sp.entries[entry].asset_id;
    }
    return true;
}

/* ---- packing --------------------------------------------------------------------- */
uint32_t packing_width(int32_t type)
{
    switch (type) {
    case AGES_PCG_ATTR_BOOL:
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_F64:
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64: return 1;
    case AGES_PCG_ATTR_VEC2: return 2;
    case AGES_PCG_ATTR_VEC3:
    case AGES_PCG_ATTR_EULER: return 3;
    case AGES_PCG_ATTR_VEC4:
    case AGES_PCG_ATTR_QUAT: return 4;
    default: return 0;
    }
}

struct Packed {
    Selector selector;
    uint32_t width;
};

bool packed_selector(TaskCtx& ctx, uint32_t offset, const PointData* in, Selector* out)
{
    if (!read_selector(*ctx.strings, offset, selector_none(), out) || !out->valid()) return false;
    *out = selector_resolve(*out, in->last, nullptr);
    return true;
}

// One layout for every input, so merged batches agree.
uint32_t packing_layout(TaskCtx& ctx, const Spawner& sp, const PointsRef* inputs, uint32_t n, Packed* layout)
{
    uint32_t total = 0;
    for (uint32_t k = 0; k < sp.s->packer_count; ++k) {
        layout[k] = Packed{selector_none(), 0};
        for (uint32_t i = 0; i < n && !layout[k].width; ++i) {
            Selector sel;
            if (!packed_selector(ctx, sp.packer[k], inputs[i].data, &sel)) continue;
            layout[k].width = packing_width(selector_type(access(inputs[i].data), sel));
            layout[k].selector = sel;
        }
        if (!layout[k].width) warn(ctx, "a packed attribute is missing or can't be packed");
        total += layout[k].width;
    }
    return total;
}

void pack(TaskCtx& ctx, const Spawner& sp, const PointData* in, const Packed* layout, uint32_t point, float* out)
{
    const AccessTarget target = access(static_cast<const PcgData*>(in));
    uint32_t at_float = 0;
    for (uint32_t k = 0; k < sp.s->packer_count; ++k) {
        const uint32_t width = layout[k].width;
        if (!width) continue;
        Selector sel;
        Value v;
        const bool ok = packed_selector(ctx, sp.packer[k], in, &sel) && selector_read(target, sel, point, &v) &&
                        packing_width(v.type) == width;
        for (uint32_t a = 0; a < width; ++a)
            out[at_float++] = !ok ? 0.0f : static_cast<float>(width == 1 ? value_number(v) : v.d[a]);
    }
}

/* ---- spawning -------------------------------------------------------------------- */
Step spawn_one(TaskCtx& ctx, Spawner& sp, const PointData* in, uint32_t input, int32_t batch_kind,
               const Packed* layout, uint32_t floats)
{
    const auto& s = *sp.s;
    const uint32_t n = in->points.size();
    Choice* choices = ctx.scratch->alloc<Choice>(n ? n : 1);
    uint32_t* indices = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    if (!choices || !indices || !choose(ctx, sp, in, choices)) return out_of_memory(ctx);

    // Output points: all of them, or only the selected ones when they are named.
    uint32_t selected = 0;
    for (uint32_t i = 0; i < n; ++i)
        if (choices[i].entry != AGES_PCG_NONE) indices[selected++] = i;
    PointData* out = s.out_attribute_name ? point_data_gather(in, indices, selected) : point_data_clone(in);
    if (!out) return out_of_memory(ctx);
    int32_t column = -1;
    if (s.out_attribute_name) {
        column = out->elements.create(s.out_attribute_name, AGES_PCG_ATTR_ASSET, value_asset(0));
        if (column < 0) {
            data_free(out);
            return out_of_memory(ctx);
        }
        out->last = selector_attribute(s.out_attribute_name);
    }
    for (uint32_t k = 0; k < selected; ++k) {
        const Choice& c = choices[indices[k]];
        const uint32_t row = s.out_attribute_name ? k : indices[k];
        bool ok = column < 0 || out->elements.set(column, row, value_asset(c.asset), out->frame);
        if (ok && s.apply_bounds_to_points && c.entry < s.entry_count) {
            const ages_pcg_dbox& b = sp.entries[c.entry].local_bounds;
            ok = out->points.bounds_min.set(row, b.min, out->points.size()) &&
                 out->points.bounds_max.set(row, b.max, out->points.size());
        }
        if (!ok) {
            data_free(out);
            return out_of_memory(ctx);
        }
    }
    if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    if (!selected) return Step::Done;

    // One batch per entry, in entry order.
    Choice* by_entry = ctx.scratch->alloc<Choice>(selected);
    ages_pcg_dtransform* transforms = ctx.scratch->alloc<ages_pcg_dtransform>(selected);
    int32_t* seeds = ctx.scratch->alloc<int32_t>(selected);
    float* custom = floats ? ctx.scratch->alloc<float>(uint64_t(selected) * floats) : nullptr;
    if (!by_entry || !transforms || !seeds || (floats && !custom)) return out_of_memory(ctx);
    for (uint32_t k = 0; k < selected; ++k) by_entry[k] = choices[indices[k]];
    std::sort(by_entry, by_entry + selected, [](const Choice& a, const Choice& b) {
        return a.entry != b.entry ? a.entry < b.entry : a.point < b.point;
    });

    for (uint32_t first = 0; first < selected;) {
        const uint32_t entry = by_entry[first].entry;
        uint32_t count = 0;
        for (uint32_t k = first; k < selected && by_entry[k].entry == entry; ++k, ++count) {
            const uint32_t point = by_entry[k].point;
            transforms[count] = in->points.transform.get(point);
            seeds[count] = in->points.seed.get(point);
            if (floats) pack(ctx, sp, in, layout, point, custom + uint64_t(count) * floats);
        }
        SpawnInstances batch = {};
        batch.entry_index = entry;
        batch.sub_index = s.merge_inputs ? 0 : input;
        batch.asset_id = by_entry[first].asset;
        batch.kind = batch_kind;
        batch.count = count;
        batch.custom_float_count = floats;
        batch.transforms = transforms;
        batch.custom = custom;
        batch.seeds = seeds;
        if (entry < s.entry_count) batch.local_bounds = sp.entries[entry].local_bounds;
        if (!ctx.spawn->add_batch(batch)) return fail(ctx, "could not add a spawn batch");
        first += count;
    }
    return Step::Done;
}

Step run_spawner(TaskCtx& ctx, int32_t batch_kind)
{
    const auto& s = settings<ages_pcg_spawner_settings>(ctx);
    Spawner sp = {};
    sp.s = &s;
    sp.loose_assets.init(*ctx.host, AGES_MEM_TEMP);
    if (s.entry_count) {
        sp.entries = static_cast<const ages_pcg_spawn_entry*>(
            s.entry_count <= (1u << 20)
                ? ctx.strings->data(s.entries_offset, uint64_t(s.entry_count) * sizeof(ages_pcg_spawn_entry), 8)
                : nullptr);
        if (!sp.entries) return fail(ctx, "spawn entries are out of range");
    }
    if (s.packer_count) {
        sp.packer = static_cast<const uint32_t*>(
            s.packer_count <= AGES_PCG_MAX_CUSTOM_FLOATS
                ? ctx.strings->data(s.packer_offset, uint64_t(s.packer_count) * sizeof(uint32_t), 4)
                : nullptr);
        if (!sp.packer) return fail(ctx, "packed attribute list is out of range");
    }
    if (!build_groups(ctx, &sp)) return out_of_memory(ctx);

    const uint32_t items = item_count(ctx, 0);
    PointsRef* refs = ctx.scratch->alloc<PointsRef>(items ? items : 1);
    Packed* layout = ctx.scratch->alloc<Packed>(s.packer_count ? s.packer_count : 1);
    if (!refs || !layout) return out_of_memory(ctx);
    uint32_t n = 0;
    bool failed = false;
    for (uint32_t i = 0; i < items && !failed; ++i)
        if (to_points(ctx, item(ctx, 0, i), &refs[n], &failed)) ++n;

    Step step = failed ? out_of_memory(ctx) : Step::Done;
    const uint32_t floats = failed ? 0 : packing_layout(ctx, sp, refs, n, layout);
    if (floats > AGES_PCG_MAX_CUSTOM_FLOATS) step = fail(ctx, "too many custom floats per instance");
    for (uint32_t i = 0; i < n && step == Step::Done; ++i)
        step = spawn_one(ctx, sp, refs[i].data, i, batch_kind, layout, floats);
    for (uint32_t i = 0; i < n; ++i) release(refs[i]);
    return step;
}

Step run_mesh_spawner(TaskCtx& ctx, uint32_t) { return run_spawner(ctx, AGES_PCG_BATCH_INSTANCES); }
Step run_prefab_spawner(TaskCtx& ctx, uint32_t) { return run_spawner(ctx, AGES_PCG_BATCH_PREFABS); }

/* ---- DEBUG ------------------------------------------------------------------------ */
const ages_pcg_debug_settings kDebugDefaults = {AGES_PCG_DEBUGCOLOR_DENSITY, AGES_PCG_NONE, 1.0f, 0};

bool validate_debug(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_debug_settings*>(p);
    return check_enum(diag, s.color_mode, AGES_PCG_DEBUGCOLOR_ATTRIBUTE, "color_mode") &&
           check_selector(strings, s.color_sel, diag, "color_sel") &&
           check_finite(diag, &s.point_scale, 1, "point_scale");
}

// Boxes as transforms of the unit cube; the custom floats are an RGBA colour.
bool debug_batch(TaskCtx& ctx, const PointData* in)
{
    const auto& s = settings<ages_pcg_debug_settings>(ctx);
    const uint32_t n = in->points.size();
    if (!n) return true;
    ages_pcg_dtransform* transforms = ctx.scratch->alloc<ages_pcg_dtransform>(n);
    float* colors = ctx.scratch->alloc<float>(uint64_t(n) * 4);
    int32_t* seeds = ctx.scratch->alloc<int32_t>(n);
    if (!transforms || !colors || !seeds) return false;

    Selector sel = selector_none();
    if (s.color_mode == AGES_PCG_DEBUGCOLOR_ATTRIBUTE &&
        read_selector(*ctx.strings, s.color_sel, selector_property(PROP_DENSITY), &sel))
        sel = selector_resolve(sel, in->last, nullptr);
    const AccessTarget target = access(static_cast<const PcgData*>(in));

    for (uint32_t i = 0; i < n; ++i) {
        const Point p = in->points.get(i);
        Xform t = p.transform;
        t.pos = xpoint(p.transform, (p.bounds_min + p.bounds_max) * 0.5);
        t.scale = p.transform.scale * (p.bounds_max - p.bounds_min) * double(s.point_scale);
        transforms[i] = t;
        seeds[i] = p.seed;
        float* c = colors + uint64_t(i) * 4;
        c[0] = c[1] = c[2] = p.density;
        c[3] = 1.0f;
        if (s.color_mode == AGES_PCG_DEBUGCOLOR_COLOR) {
            c[0] = float(p.color.x);
            c[1] = float(p.color.y);
            c[2] = float(p.color.z);
            c[3] = float(p.color.w);
        } else if (s.color_mode == AGES_PCG_DEBUGCOLOR_ATTRIBUTE) {
            Value v;
            if (!sel.valid() || !selector_read(target, sel, i, &v)) continue;
            const uint32_t width = attr_vector_width(v.type);
            if (width) {
                for (uint32_t a = 0; a < 3; ++a) c[a] = a < width ? float(v.d[a]) : 0.0f;
                if (width == 4) c[3] = float(v.d[3]);
            } else {
                c[0] = c[1] = c[2] = float(value_number(v));
            }
        }
    }
    SpawnInstances batch = {};
    batch.kind = AGES_PCG_BATCH_DEBUG;
    batch.count = n;
    batch.custom_float_count = 4;
    batch.transforms = transforms;
    batch.custom = colors;
    batch.seeds = seeds;
    batch.local_bounds = ages_pcg_dbox{{-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}};
    return ctx.spawn->add_batch(batch);
}

Step run_debug(TaskCtx& ctx, uint32_t)
{
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        PointsRef ref;
        bool failed = false;
        if (to_points(ctx, item(ctx, 0, i), &ref, &failed)) failed = !debug_batch(ctx, ref.data);
        release(ref);
        if (failed || !ctx.out->publish(0, ctx.inputs[0].items[i])) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_spawner_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_MESH_SPAWNER, "MeshSpawner", NODE_USES_SEED | NODE_SPAWNER | NODE_NO_CACHE,
                           kPins);
    k.settings_size = sizeof kSpawnerDefaults;
    k.default_settings = &kSpawnerDefaults;
    k.validate = &validate_spawner;
    k.run_slice = &run_mesh_spawner;
    r.add(k);

    k.kind = AGES_PCG_NODE_PREFAB_SPAWNER;
    k.name = "PrefabSpawner";
    k.run_slice = &run_prefab_spawner;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_DEBUG, "Debug", NODE_SPAWNER | NODE_NO_CACHE, kDebugPins);
    k.settings_size = sizeof kDebugDefaults;
    k.default_settings = &kDebugDefaults;
    k.validate = &validate_debug;
    k.run_slice = &run_debug;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
