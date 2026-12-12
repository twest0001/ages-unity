// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGCreatePoints.cpp, PCGCreatePointsGrid.cpp,
//   PCGMergeElement.cpp, PCGDataFromActor.cpp, PCGUserParameterGet.cpp, PCGReroute.cpp,
//   Private/PCGInputOutputSettings.cpp, Public/Elements/PCGCreatePoints.h, PCGCreatePointsGrid.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Graph input and output, sources, parameters, point generators, merge and reroute.
#include "epic/nodes/common.hpp"
#include "epic/nodes/merge.hpp"

namespace ages {
namespace pcg {
namespace nodes {

// Appends `inputs` into one point item; empty ones are skipped. Tags are united
// and data-domain attributes come from the first. Without `merge_attributes` a
// merge of two or more items has no attributes at all, while a single item keeps
// its own.
PointData* merge_points(TaskCtx& ctx, const PointData* const* inputs, uint32_t n, bool merge_attributes)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < n; ++i) used += inputs[i]->points.size() != 0;
    const bool drop = !merge_attributes && used > 1;
    PointData* out = new_points(ctx, 0);
    if (!out) return nullptr;
    bool ok = true, first = true;
    for (uint32_t i = 0; ok && i < n; ++i) {
        const PointData* in = inputs[i];
        if (!in->points.size()) continue;
        if (first && !drop) ok = data_inherit(out, in);
        first = false;
        for (uint32_t t = 0; t < in->tags.count; ++t) out->tags.add(in->tags.ids[t]);
        ok = ok && out->points.append(in->points) &&
             (drop || out->elements.append(in->elements, 0, in->points.size(), out->frame));
    }
    if (ok && drop) ok = out->elements.set_rows(out->points.size());
    if (!ok) {
        data_free(out);
        return nullptr;
    }
    return out;
}

namespace {

// Outputs hashed by content, so an unchanged result keeps downstream cache hits.
constexpr uint32_t kGenerated = NODE_CONTENT_CRC;

/* ---- INPUT, OUTPUT, REROUTE --------------------------------------------------- */
constexpr PinSpec kInputPins[] = {pin_out("In", AGES_PCG_DATA_VOLUME)};
constexpr PinSpec kOutputPins[] = {pin_in("In", AGES_PCG_DATA_ANY)};
constexpr PinSpec kPassPins[] = {pin_in("In", AGES_PCG_DATA_ANY), pin_out("Out", AGES_PCG_DATA_ANY)};

// The generator box, restricted to the cell being generated.
Step run_input(TaskCtx& ctx, uint32_t)
{
    const Frame frame = frame_of(ctx);
    VolumeData* v = volume_data_new(*ctx.host, frame);
    if (!v) return out_of_memory(ctx);
    init_seed_quantum(ctx, v);
    v->transform = frame.to_c(ctx.cell->generator_transform);
    v->half_extents = frame.scale_to_c(ctx.cell->generator_half_extents);
    v->steepness = 1.0f;
    v->clip = ctx.cell->cell_box;
    return publish(ctx, 0, v) ? Step::Done : out_of_memory(ctx);
}

Step run_output(TaskCtx&, uint32_t) { return Step::Done; }

Step run_reroute(TaskCtx& ctx, uint32_t)
{
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i)
        if (!ctx.out->publish(0, ctx.inputs[0].items[i])) return out_of_memory(ctx);
    return Step::Done;
}

/* ---- GET_SOURCES -------------------------------------------------------------- */
constexpr PinSpec kAnyOutPins[] = {pin_out("Out", AGES_PCG_DATA_ANY)};

const ages_pcg_get_sources_settings kGetSourcesDefaults = {AGES_PCG_DATA_SPATIAL, AGES_PCG_TAGS_ALL, 0, {},
                                                           AGES_PCG_GETSRC_PER_SOURCE};

bool validate_get_sources(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_get_sources_settings*>(p);
    return check_enum(diag, s.tag_mode, AGES_PCG_TAGS_NONE, "tag_mode") &&
           check_enum(diag, s.output_mode, AGES_PCG_GETSRC_MERGE_POINTS, "output_mode") &&
           check_enum(diag, s.tag_count, AGES_PCG_MAX_SOURCE_TAGS, "tag_count");
}

bool source_matches(const ages_pcg_get_sources_settings& s, const Data* d)
{
    if (!d || !(data_kind(d) & s.kind_mask)) return false;
    const uint32_t n = s.tag_count < AGES_PCG_MAX_SOURCE_TAGS ? s.tag_count : AGES_PCG_MAX_SOURCE_TAGS;
    if (s.tag_mode == AGES_PCG_TAGS_NONE || n == 0) return true;
    uint32_t found = 0;
    for (uint32_t i = 0; i < n; ++i) found += d->tags.has(s.tags[i]) ? 1u : 0u;
    return s.tag_mode == AGES_PCG_TAGS_ANY ? found > 0 : found == n;
}

Step run_get_sources(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_get_sources_settings>(ctx);
    const CellInfo& cell = *ctx.cell;
    const PointData** points = ctx.scratch->alloc<const PointData*>(cell.source_count ? cell.source_count : 1);
    if (!points) return out_of_memory(ctx);
    uint32_t n = 0;
    for (uint32_t i = 0; i < cell.source_count; ++i) {
        Data* d = cell.sources[i].data;
        if (!source_matches(s, d)) continue;
        if (s.output_mode == AGES_PCG_GETSRC_MERGE_POINTS && is_points(d)) points[n++] = as_points(d);
        else if (!ctx.out->publish(0, d)) return out_of_memory(ctx);
    }
    if (n) {
        PointData* merged = merge_points(ctx, points, n, true);
        if (!merged || !publish(ctx, 0, merged)) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- GET_PARAM ---------------------------------------------------------------- */
constexpr PinSpec kParamOutPins[] = {pin_out("Out", AGES_PCG_DATA_PARAM)};
const ages_pcg_get_param_settings kGetParamDefaults = {0, 0};

Step run_get_param(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_get_param_settings>(ctx);
    const ParamValue* param = nullptr;
    for (uint32_t i = 0; i < ctx.cell->param_count && !param; ++i)
        if (ctx.cell->params[i].name_id == s.param_name) param = &ctx.cell->params[i];
    if (!param || !param->value || !attr_type_valid(param->type)) {
        warn(ctx, "the graph has no parameter of that name");
        return Step::Done;
    }
    ParamData* d = param_data_new(*ctx.host, frame_of(ctx));
    if (!d) return out_of_memory(ctx);
    const uint32_t name = s.output_name ? s.output_name : s.param_name;
    const Value value = value_load(param->type, param->value);
    if (!d->elements.set_rows(1) || d->elements.create(name, param->type, value) < 0) {
        data_free(d);
        return out_of_memory(ctx);
    }
    d->last = selector_attribute(name);
    return publish(ctx, 0, d) ? Step::Done : out_of_memory(ctx);
}

/* ---- CREATE_POINTS ------------------------------------------------------------ */
constexpr PinSpec kPointOutPins[] = {pin_out("Out", AGES_PCG_DATA_POINT)};
const ages_pcg_create_points_settings kCreatePointsDefaults = {0, 0, AGES_PCG_SPACE_WORLD, 0, 0};

bool validate_create_points(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_create_points_settings*>(p);
    if (!check_enum(diag, s.coordinate_space, AGES_PCG_SPACE_CELL, "coordinate_space")) return false;
    if (!s.point_count) return true;
    const void* a = check_array(strings, s.points_offset, s.point_count, sizeof(ages_pcg_point), 8, diag, "points");
    if (!a) return false;
    const auto* points = static_cast<const ages_pcg_point*>(a);
    for (uint32_t i = 0; i < s.point_count; ++i) {
        const ages_pcg_point& q = points[i];
        if (!check_finite(diag, &q.transform.rot.x, 4, "points") || !check_vec(diag, q.transform.pos, "points") ||
            !check_vec(diag, q.transform.scale, "points") || !check_vec(diag, q.bounds_min, "points") ||
            !check_vec(diag, q.bounds_max, "points"))
            return false;
    }
    return true;
}

Step run_create_points(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_create_points_settings>(ctx);
    const Frame frame = frame_of(ctx);
    const auto* src = static_cast<const ages_pcg_point*>(
        s.point_count && s.point_count <= (1u << 20)
            ? ctx.strings->data(s.points_offset, uint64_t(s.point_count) * sizeof(ages_pcg_point), 8)
            : nullptr);
    if (s.point_count && !src) return fail(ctx, "points array is out of range");

    Xform space = xform_identity();
    if (s.coordinate_space == AGES_PCG_SPACE_GENERATOR) {
        space = ctx.cell->generator_transform;
        space.scale = v3s(1.0);
    } else if (s.coordinate_space == AGES_PCG_SPACE_CELL) {
        space.pos = box_center(ctx.cell->bounds);
    }

    PointData* out = new_points(ctx, 0);
    if (!out) return out_of_memory(ctx);
    for (uint32_t i = 0; i < s.point_count; ++i) {
        const ages_pcg_point& q = src[i];
        Point p;
        p.transform = q.transform;
        p.bounds_min = q.bounds_min;
        p.bounds_max = q.bounds_max;
        p.color = Vec4{q.color[0], q.color[1], q.color[2], q.color[3]};
        p.density = q.density;
        p.steepness = q.steepness;
        p.seed = q.seed;
        if (s.coordinate_space != AGES_PCG_SPACE_WORLD) p.transform = xcompose(space, p.transform);
        if (p.seed == 0) {
            const Vec3 at = s.coordinate_space == AGES_PCG_SPACE_WORLD ? p.transform.pos : q.transform.pos;
            p.seed = seed_from_position(frame.to_c(at), ctx.cell->seed_quantum);
        }
        if (s.cull_outside_volume && !point_in_cell(*ctx.cell, *ctx.space, p.transform.pos)) continue;
        if (!out->points.push(p)) {
            data_free(out);
            return out_of_memory(ctx);
        }
    }
    if (!out->elements.set_rows(out->points.size())) {
        data_free(out);
        return out_of_memory(ctx);
    }
    return publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
}

/* ---- CREATE_POINTS_GRID ------------------------------------------------------- */
const ages_pcg_create_points_grid_settings kGridDefaults = {
    {5.0, 5.0, 0.5}, {1.0, 1.0, 1.0}, 0.5f, AGES_PCG_SPACE_WORLD, 1, 0, AGES_PCG_POINTPOS_CELL_CENTER, 0};

bool validate_grid(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_create_points_grid_settings*>(p);
    return check_enum(diag, s.coordinate_space, AGES_PCG_SPACE_CELL, "coordinate_space") &&
           check_enum(diag, s.point_position, AGES_PCG_POINTPOS_CELL_CORNERS, "point_position") &&
           check_vec(diag, s.grid_extents, "grid_extents") && check_vec(diag, s.cell_size, "cell_size") &&
           check_finite(diag, &s.point_steepness, 1, "point_steepness");
}

Step run_grid(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_create_points_grid_settings>(ctx);
    const Frame frame = frame_of(ctx);
    PointData* out = new_points(ctx, 0);
    if (!out) return out_of_memory(ctx);

    const Vec3 cell = s.cell_size;  // canonical
    Vec3 extents = s.grid_extents;
    int64_t count[3] = {0, 0, 0};
    const bool usable = cell.x > 0 && cell.y > 0 && cell.z > 0 && extents.x >= 0 && extents.y >= 0 && extents.z >= 0 &&
                        dfinite(extents.x + extents.y + extents.z + cell.x + cell.y + cell.z);
    for (int a = 0; usable && a < 3; ++a) {
        count[a] = to_i32((2.0 * comp(extents, a)) / comp(cell, a));
        const bool narrow = comp(extents, a) < comp(cell, a) / 2.0;
        if (s.point_position == AGES_PCG_POINTPOS_CELL_CORNERS) {
            ++count[a];
            if (narrow) at(extents, a) = 0.0;
        } else {
            if (narrow) ++count[a];
            const double half = comp(cell, a) / 2.0;
            at(extents, a) = dfloor(comp(extents, a) / half) * half;
        }
    }

    int64_t total = 0;
    if (count[0] > 0 && count[1] > 0 && count[2] > 0) {
        if (count[0] > AGES_PCG_MAX_POINTS_PER_DATA || count[1] > AGES_PCG_MAX_POINTS_PER_DATA / count[0] ||
            count[2] > AGES_PCG_MAX_POINTS_PER_DATA / (count[0] * count[1])) {
            data_free(out);
            return fail(ctx, "the grid has too many points");
        }
        total = count[0] * count[1] * count[2];
    }

    Xform space = xform_identity();
    if (s.coordinate_space == AGES_PCG_SPACE_GENERATOR) {
        space = ctx.cell->generator_transform;
        space.scale = v3s(1.0);
    } else if (s.coordinate_space == AGES_PCG_SPACE_CELL) {
        space.pos = box_center(ctx.cell->bounds);
    }

    Point p = default_point();
    p.steepness = s.point_steepness;
    if (s.set_points_bounds) {
        p.bounds_max = frame.scale_to_h(cell * 0.5);
        p.bounds_min = -p.bounds_max;
    }
    const double centre = s.point_position == AGES_PCG_POINTPOS_CELL_CENTER ? 0.5 : 0.0;
    for (int64_t i = 0; i < total; ++i) {
        const int64_t ix[3] = {i % count[0], (i / count[0]) % count[1], i / (count[0] * count[1])};
        Vec3 local;
        for (int a = 0; a < 3; ++a) {
            double c = double(ix[a]) + centre;
            if (comp(extents, a) < comp(cell, a) / 2.0) c = 0.0;
            at(local, a) = comp(cell, a) * c - comp(extents, a);
        }
        Xform t = xform_identity();
        t.pos = frame.to_h(local);
        if (s.coordinate_space != AGES_PCG_SPACE_WORLD) t = xcompose(space, t);
        if (s.cull_outside_volume && !point_in_cell(*ctx.cell, *ctx.space, t.pos)) continue;
        p.transform = t;
        p.seed = seed_from_position(frame.to_c(t.pos), ctx.cell->seed_quantum);
        if (!out->points.push(p)) {
            data_free(out);
            return out_of_memory(ctx);
        }
    }
    if (!out->elements.set_rows(out->points.size())) {
        data_free(out);
        return out_of_memory(ctx);
    }
    return publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
}

/* ---- MERGE -------------------------------------------------------------------- */
constexpr PinSpec kMergePins[] = {pin_in("In", AGES_PCG_DATA_POINT), pin_out("Out", AGES_PCG_DATA_POINT)};
const ages_pcg_merge_settings kMergeDefaults = {1, 0};

Step run_merge(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_merge_settings>(ctx);
    const uint32_t items = item_count(ctx, 0);
    PointsRef* refs = ctx.scratch->alloc<PointsRef>(items ? items : 1);
    const PointData** points = ctx.scratch->alloc<const PointData*>(items ? items : 1);
    if (!refs || !points) return out_of_memory(ctx);
    uint32_t n = 0, used = 0;  // sampled items, and those with points
    bool failed = false;
    for (uint32_t i = 0; i < items && !failed; ++i) {
        if (to_points(ctx, item(ctx, 0, i), &refs[n], &failed)) {
            if (refs[n].data->points.size()) points[used++] = refs[n].data;
            ++n;
        }
    }
    PointData* out = nullptr;
    if (!failed && used) out = merge_points(ctx, points, used, s.merge_attributes != 0);
    for (uint32_t i = 0; i < n; ++i) release(refs[i]);
    if (failed || (used && !out)) return out_of_memory(ctx);
    return !out || publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
}

}  // namespace

void add_io_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_INPUT, "Input", kGenerated, kInputPins);
    k.run_slice = &run_input;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_OUTPUT, "Output", 0, kOutputPins);
    k.run_slice = &run_output;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_REROUTE, "Reroute", 0, kPassPins);
    k.run_slice = &run_reroute;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_GET_SOURCES, "GetSources", kGenerated, kAnyOutPins);
    k.settings_size = sizeof kGetSourcesDefaults;
    k.default_settings = &kGetSourcesDefaults;
    k.validate = &validate_get_sources;
    k.run_slice = &run_get_sources;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_GET_PARAM, "GetParam", kGenerated, kParamOutPins);
    k.settings_size = sizeof kGetParamDefaults;
    k.default_settings = &kGetParamDefaults;
    k.run_slice = &run_get_param;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_CREATE_POINTS, "CreatePoints", kGenerated, kPointOutPins);
    k.settings_size = sizeof kCreatePointsDefaults;
    k.default_settings = &kCreatePointsDefaults;
    k.validate = &validate_create_points;
    k.run_slice = &run_create_points;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_CREATE_POINTS_GRID, "CreatePointsGrid", kGenerated, kPointOutPins);
    k.settings_size = sizeof kGridDefaults;
    k.default_settings = &kGridDefaults;
    k.validate = &validate_grid;
    k.run_slice = &run_grid;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_MERGE, "Merge", 0, kMergePins);
    k.settings_size = sizeof kMergeDefaults;
    k.default_settings = &kMergeDefaults;
    k.run_slice = &run_merge;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
