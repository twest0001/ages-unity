// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGCopyPoints.cpp, PCGDistance.cpp and their
//   Public/Elements headers
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Nodes that combine a Source and a Target set of points: copy points, distance.
// Both work directly on host-space transforms (their maths has no handedness).
#include "epic/data/point_index.hpp"
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr PinSpec kPairPins[] = {pin_in("Source", AGES_PCG_DATA_SPATIAL), pin_in("Target", AGES_PCG_DATA_SPATIAL),
                                 pin_out("Out", AGES_PCG_DATA_POINT)};

// The spatial items of one pin as points, in scratch memory.
struct PinPoints {
    PointsRef* refs;
    uint32_t count;
};
bool pin_points(TaskCtx& ctx, uint32_t pin, PinPoints* out)
{
    const uint32_t items = item_count(ctx, pin);
    out->refs = ctx.scratch->alloc<PointsRef>(items ? items : 1);
    out->count = 0;
    if (!out->refs) return false;
    bool failed = false;
    for (uint32_t i = 0; i < items && !failed; ++i)
        if (to_points(ctx, item(ctx, pin, i), &out->refs[out->count], &failed)) ++out->count;
    return !failed;
}
void release_all(PinPoints& p)
{
    for (uint32_t i = 0; i < p.count; ++i) release(p.refs[i]);
    p.count = 0;
}

Step pass_through(TaskCtx& ctx, const PinPoints& sources)
{
    for (uint32_t i = 0; i < sources.count; ++i) {
        PointData* out = point_data_clone(sources.refs[i].data);
        if (!out || !publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- COPY_POINTS -------------------------------------------------------------- */
const ages_pcg_copy_points_settings kCopyDefaults = {AGES_PCG_INHERIT_RELATIVE, 1, AGES_PCG_INHERIT_RELATIVE, 1,
                                                     AGES_PCG_INHERIT_RELATIVE, AGES_PCG_INHERIT_RELATIVE,
                                                     AGES_PCG_ATTRINHERIT_SOURCE_FIRST, AGES_PCG_TAGINHERIT_BOTH,
                                                     1, 0, 0, 0};

// Matching by attribute exists only in the original's GPU path and is ignored.
bool validate_copy(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_copy_points_settings*>(p);
    return check_enum(diag, s.rotation_inheritance, AGES_PCG_INHERIT_TARGET, "rotation_inheritance") &&
           check_enum(diag, s.scale_inheritance, AGES_PCG_INHERIT_TARGET, "scale_inheritance") &&
           check_enum(diag, s.color_inheritance, AGES_PCG_INHERIT_TARGET, "color_inheritance") &&
           check_enum(diag, s.seed_inheritance, AGES_PCG_INHERIT_TARGET, "seed_inheritance") &&
           check_enum(diag, s.attribute_inheritance, AGES_PCG_ATTRINHERIT_NONE, "attribute_inheritance") &&
           check_enum(diag, s.tag_inheritance, AGES_PCG_TAGINHERIT_TARGET, "tag_inheritance");
}

constexpr uint64_t kMaxCopies = 1u << 24;

bool copy_attributes(const ages_pcg_copy_points_settings& s, const PointData* source, const PointData* target,
                     const uint32_t* source_rows, const uint32_t* target_rows, uint32_t n, PointData* out)
{
    const uint32_t mode = s.attribute_inheritance;
    if (mode == AGES_PCG_ATTRINHERIT_NONE) return out->elements.set_rows(n);

    bool from_source = true;
    const bool source_has = source->elements.column_count() != 0, target_has = target->elements.column_count() != 0;
    if (mode == AGES_PCG_ATTRINHERIT_TARGET_ONLY) from_source = false;
    else if (mode == AGES_PCG_ATTRINHERIT_SOURCE_FIRST) from_source = source_has || !target_has;
    else if (mode == AGES_PCG_ATTRINHERIT_TARGET_FIRST) from_source = !target_has && source_has;

    const PointData* root = from_source ? source : target;
    const PointData* other = from_source ? target : source;
    // Tags are set by the caller; data-domain attributes follow the root.
    if (!data_inherit(out, root)) return false;
    if (!out->elements.gather_from(root->elements, from_source ? source_rows : target_rows, n)) return false;
    if (mode == AGES_PCG_ATTRINHERIT_SOURCE_FIRST || mode == AGES_PCG_ATTRINHERIT_TARGET_FIRST)
        return out->elements.merge_columns(other->elements, from_source ? target_rows : source_rows, false);
    return true;
}

PointData* copy_pair(TaskCtx& ctx, const PointData* source, const PointData* target)
{
    const auto& s = settings<ages_pcg_copy_points_settings>(ctx);
    const uint32_t ns = source->points.size(), nt = target->points.size();
    const uint32_t n = ns * nt;
    PointData* out = new_points(ctx, 0);
    uint32_t* source_rows = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    uint32_t* target_rows = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    bool ok = out && source_rows && target_rows;
    for (uint32_t i = 0; ok && i < ns; ++i) {
        const Point a = source->points.get(i);
        for (uint32_t j = 0; ok && j < nt; ++j) {
            const Point b = target->points.get(j);
            Xform from = a.transform, onto = b.transform;
            if (s.rotation_inheritance == AGES_PCG_INHERIT_TARGET) from.rot = xform_identity().rot;
            if (s.rotation_inheritance == AGES_PCG_INHERIT_SOURCE && !s.apply_target_rotation_to_positions)
                onto.rot = xform_identity().rot;
            if (s.scale_inheritance == AGES_PCG_INHERIT_TARGET) from.scale = v3(1, 1, 1);
            if (s.scale_inheritance == AGES_PCG_INHERIT_SOURCE && !s.apply_target_scale_to_positions)
                onto.scale = v3(1, 1, 1);

            Point p = a;  // bounds, density and steepness come from the source
            p.transform = Xform{qnormalize(qmul(onto.rot, from.rot)), xpoint(onto, from.pos), onto.scale * from.scale};
            if (s.rotation_inheritance == AGES_PCG_INHERIT_SOURCE && s.apply_target_rotation_to_positions)
                p.transform.rot = a.transform.rot;
            if (s.scale_inheritance == AGES_PCG_INHERIT_SOURCE && s.apply_target_scale_to_positions)
                p.transform.scale = a.transform.scale;
            if (s.color_inheritance == AGES_PCG_INHERIT_RELATIVE)
                p.color = Vec4{a.color.x * b.color.x, a.color.y * b.color.y, a.color.z * b.color.z,
                               a.color.w * b.color.w};
            else if (s.color_inheritance == AGES_PCG_INHERIT_TARGET)
                p.color = b.color;
            if (s.seed_inheritance == AGES_PCG_INHERIT_RELATIVE) p.seed = compute_seed(a.seed, b.seed);
            else if (s.seed_inheritance == AGES_PCG_INHERIT_TARGET) p.seed = b.seed;

            source_rows[i * nt + j] = i;
            target_rows[i * nt + j] = j;
            ok = out->points.push(p);
        }
    }
    ok = ok && copy_attributes(s, source, target, source_rows, target_rows, n, out);
    if (!ok) {
        if (out) data_free(out);
        return nullptr;
    }
    out->tags.count = 0;
    const PointData* tagged[2] = {s.tag_inheritance != AGES_PCG_TAGINHERIT_TARGET ? source : nullptr,
                                  s.tag_inheritance != AGES_PCG_TAGINHERIT_SOURCE ? target : nullptr};
    for (const PointData* d : tagged)
        for (uint32_t i = 0; d && i < d->tags.count; ++i) out->tags.add(d->tags.ids[i]);
    return out;
}

Step run_copy(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_copy_points_settings>(ctx);
    PinPoints sources = {}, targets = {};
    if (!pin_points(ctx, 0, &sources) || !pin_points(ctx, 1, &targets)) {
        release_all(sources);
        release_all(targets);
        return out_of_memory(ctx);
    }
    Step step = Step::Done;
    const uint32_t ns = sources.count, nt = targets.count;
    if (ns && nt && !s.copy_each_source_on_every_target && ns != nt && ns != 1 && nt != 1) {
        warn(ctx, "source and target counts don't match; the sources pass through");
        step = pass_through(ctx, sources);
    } else if (ns && nt) {
        const uint32_t pairs = s.copy_each_source_on_every_target ? ns * nt : (ns > nt ? ns : nt);
        for (uint32_t k = 0; k < pairs && step == Step::Done; ++k) {
            const uint32_t i = s.copy_each_source_on_every_target ? k / nt : (k < ns ? k : ns - 1);
            const uint32_t j = s.copy_each_source_on_every_target ? k % nt : (k < nt ? k : nt - 1);
            const PointData* source = sources.refs[i].data;
            const PointData* target = targets.refs[j].data;
            if (uint64_t(source->points.size()) * target->points.size() > kMaxCopies) {
                step = fail(ctx, "copy points would make more than 16 million points");
                break;
            }
            PointData* out = copy_pair(ctx, source, target);
            if (!out || !publish(ctx, 0, out)) step = out_of_memory(ctx);
        }
    }
    release_all(sources);
    release_all(targets);
    return step;
}

/* ---- DISTANCE ----------------------------------------------------------------- */
// The default maximum distance is 200 host units (the original's 20000 cm).
const ages_pcg_distance_settings kDistanceDefaults = {
    200.0, 1, AGES_PCG_NONE, 0, 0, AGES_PCG_DISTSHAPE_SPHERE_BOUNDS, AGES_PCG_DISTSHAPE_SPHERE_BOUNDS, 0, 0};

bool validate_distance(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_distance_settings*>(p);
    return check_finite(diag, &s.maximum_distance, 1, "maximum_distance") &&
           check_enum(diag, s.source_shape, AGES_PCG_DISTSHAPE_CENTER, "source_shape") &&
           check_enum(diag, s.target_shape, AGES_PCG_DISTSHAPE_CENTER, "target_shape") &&
           check_selector(strings, s.output_sel, diag, "output_sel");
}

float distance_influence(const void* p, const ages_space&)
{
    const double d = static_cast<const ages_pcg_distance_settings*>(p)->maximum_distance;
    return d > 0 ? static_cast<float>(d) : 0.0f;
}

// The point of a point's shape that faces `toward`.
Vec3 shape_position(uint32_t shape, const Point& p, Vec3 center, Vec3 toward)
{
    if (shape == AGES_PCG_DISTSHAPE_SPHERE_BOUNDS) {
        Vec3 dir = toward - center;
        const double len = length(dir);
        dir = len > kSmall ? dir * (1.0 / len) : v3(0, 0, 0);
        return center + dir * length((p.bounds_max - p.bounds_min) * 0.5 * p.transform.scale);
    }
    if (shape == AGES_PCG_DISTSHAPE_BOX_BOUNDS) {
        const Vec3 local = xpoint_inverse(p.transform, toward);
        const Vec3 outside = vmax(vmax(p.bounds_min - local, local - p.bounds_max), v3(0, 0, 0));
        Vec3 dir = local * -1.0;
        const double len = length(dir);
        dir = len > kSmall ? dir * (1.0 / len) : v3(0, 0, 0);
        return xpoint(p.transform, local + dir * length(outside));
    }
    return center;
}

struct Target {
    const PointData* data;
    const PointIndex* index;
};

// Signed distance from `p` to the nearest target point; negative when the shapes
// overlap. `self` skips the same point when a set is measured against itself.
double nearest(const ages_pcg_distance_settings& s, const Point& p, const PointData* from, uint32_t self,
               const Target* targets, uint32_t target_count, ages::Array<uint32_t>& found, Vec3* vector, bool* ok)
{
    const double max = s.maximum_distance > 0 ? s.maximum_distance : 0.0;
    Box local = {p.bounds_min - v3(max, max, max), p.bounds_max + v3(max, max, max)};
    const Box query = box_transform(local, p.transform);
    const Vec3 center = xpoint(p.transform, (p.bounds_min + p.bounds_max) * 0.5);
    double best = max * max;
    *vector = v3(0, 0, 0);
    for (uint32_t t = 0; t < target_count; ++t) {
        if (!targets[t].index->query(query, found)) {
            *ok = false;
            return 0;
        }
        for (uint32_t k : found) {
            if (targets[t].data == from && k == self) continue;
            const Point q = targets[t].data->points.get(k);
            const Vec3 other = box_center(targets[t].index->boxes[k]);
            const Vec3 a = shape_position(s.source_shape, p, center, other);
            const Vec3 b = shape_position(s.target_shape, q, other, center);
            const Vec3 between = b - a;
            const double side = dot(between, other - center);
            const double signed_square = dot(between, between) * (side > 0 ? 1.0 : (side < 0 ? -1.0 : 0.0));
            if (signed_square < best) {
                best = signed_square;
                *vector = between;
            }
        }
    }
    return best < 0 ? -dsqrt(-best) : dsqrt(best);
}

Step distance_item(TaskCtx& ctx, const PointData* source, const Target* targets, uint32_t target_count,
                   const Selector& wanted)
{
    const auto& s = settings<ages_pcg_distance_settings>(ctx);
    PointData* out = point_data_clone(source);
    if (!out) return out_of_memory(ctx);
    const uint32_t n = out->points.size();
    const Selector to = selector_resolve(wanted, source->last, nullptr);
    const AccessTarget target = access(static_cast<PcgData*>(out));
    const int32_t type = s.output_distance_vector ? AGES_PCG_ATTR_VEC3 : AGES_PCG_ATTR_F64;
    bool ok = true;
    if (s.output_to_attribute && to.base != SEL_PROPERTY) {
        ok = selector_prepare(target, to, type);
        if (ok) out->last = to;
    }
    float* density = ok && s.set_density && target_count && n ? out->points.density.data(n) : nullptr;
    ok = ok && (!s.set_density || !target_count || !n || density);

    ages::Array<uint32_t> found(*ctx.host, AGES_MEM_TEMP);
    const double max = s.maximum_distance > 0 ? s.maximum_distance : 0.0;
    for (uint32_t i = 0; ok && target_count && i < n; ++i) {
        Vec3 vector;
        const double d = nearest(s, source->points.get(i), source, i, targets, target_count, found, &vector, &ok);
        if (!ok) break;
        if (s.output_to_attribute)
            ok = selector_write(target, to, i, s.output_distance_vector ? value_vec3(vector) : value_f64(d));
        if (density) density[i] = max > kSmall ? static_cast<float>(dclamp(d, -max, max) / max) : 1.0f;
    }
    if (!ok) {
        data_free(out);
        return fail(ctx, "distance could not be written");
    }
    return publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
}

Step run_distance(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_distance_settings>(ctx);
    Selector wanted = selector_none();
    read_selector(*ctx.strings, s.output_sel, selector_attribute(name_hash("Distance")), &wanted);

    PinPoints sources = {}, targets = {};
    if (!pin_points(ctx, 0, &sources) || !pin_points(ctx, 1, &targets)) {
        release_all(sources);
        release_all(targets);
        return out_of_memory(ctx);
    }
    Step step = Step::Done;
    const uint32_t ns = sources.count, nt = targets.count;
    if (!item_count(ctx, 1) || (!nt && !s.output_to_attribute)) {
        step = pass_through(ctx, sources);
    } else if (s.check_source_against_respective_target && ns > 1 && nt > 1 && ns != nt) {
        step = fail(ctx, "source and target counts don't match");
    } else {
        Target* list = ctx.scratch->alloc<Target>(nt ? nt : 1);
        if (!list) step = out_of_memory(ctx);
        for (uint32_t t = 0; step == Step::Done && t < nt; ++t) {
            list[t] = Target{targets.refs[t].data, point_index(targets.refs[t].data)};
            if (!list[t].index) step = out_of_memory(ctx);
        }
        for (uint32_t i = 0; step == Step::Done && i < ns; ++i) {
            const bool paired = s.check_source_against_respective_target && nt;
            step = distance_item(ctx, sources.refs[i].data, paired ? list + i % nt : list, paired ? 1 : nt, wanted);
        }
    }
    release_all(sources);
    release_all(targets);
    return step;
}

}  // namespace

void add_pair_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_COPY_POINTS, "CopyPoints", NODE_CONTENT_CRC, kPairPins);
    k.settings_size = sizeof kCopyDefaults;
    k.default_settings = &kCopyDefaults;
    k.validate = &validate_copy;
    k.run_slice = &run_copy;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_DISTANCE, "Distance", NODE_CONTENT_CRC, kPairPins);
    k.settings_size = sizeof kDistanceDefaults;
    k.default_settings = &kDistanceDefaults;
    k.validate = &validate_distance;
    k.influence = &distance_influence;
    k.run_slice = &run_distance;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
