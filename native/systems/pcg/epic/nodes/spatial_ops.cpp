// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGDifferenceElement.cpp, PCGUnionElement.cpp,
//   PCGInnerIntersectionElement.cpp, PCGProjectionElement.cpp, Private/Data/PCGDifferenceData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Spatial set operations. The result stays a lazy composite unless the node
// discretises it into points.
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

bool boxes_intersect(const Box& a, const Box& b)
{
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
           a.min.z <= b.max.z && b.min.z <= a.max.z;
}

CompositeData* new_composite(TaskCtx& ctx, uint32_t type, const Data* source)
{
    CompositeData* c = composite_data_new(*ctx.host, frame_of(ctx), type);
    if (!c) return nullptr;
    if (!data_inherit(c, as_pcg(source))) {
        data_free(c);
        return nullptr;
    }
    return c;
}

// Takes ownership of `c`; publishes it, or its points when `discrete`.
bool publish_result(TaskCtx& ctx, CompositeData* c, bool discrete)
{
    if (discrete && !spatial_samplable(c)) {
        warn(ctx, "a host surface inside a composite cannot be turned into points; the result stays unsampled");
        discrete = false;
    }
    if (!discrete) return publish(ctx, 0, c);
    PointData* points = spatial_to_points(c);
    data_free(c);
    return points && publish(ctx, 0, points);
}

/* ---- DIFFERENCE -------------------------------------------------------------- */
enum : uint32_t { DIFF_SOURCE, DIFF_DIFFERENCES, DIFF_OUT };
constexpr PinSpec kDifferencePins[] = {pin_in("Source", AGES_PCG_DATA_SPATIAL, AGES_PCG_PINF_REQUIRED),
                                       pin_in("Differences", AGES_PCG_DATA_SPATIAL),
                                       pin_out("Out", AGES_PCG_DATA_SPATIAL)};
const ages_pcg_difference_settings kDifferenceDefaults = {AGES_PCG_DIFFDENS_MINIMUM, AGES_PCG_DIFFMODE_INFERRED, 1, 0};

bool validate_difference(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_difference_settings*>(p);
    return check_enum(diag, s.density_function, AGES_PCG_DIFFDENS_BINARY, "density_function") &&
           check_enum(diag, s.mode, AGES_PCG_DIFFMODE_DISCRETE, "mode");
}

Step run_difference(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_difference_settings>(ctx);
    const uint32_t sources = item_count(ctx, DIFF_SOURCE);
    const uint32_t differences = item_count(ctx, DIFF_DIFFERENCES);
    bool points_in_source = false, points_in_differences = false, any = false;
    for (uint32_t i = 0; i < differences && !any; ++i) {
        const Data* d = item(ctx, DIFF_DIFFERENCES, i);
        if (data_kind(d) & AGES_PCG_DATA_SPATIAL) {
            any = true;
            points_in_differences = is_points(d);
        }
    }
    for (uint32_t i = 0; i < sources; ++i) {
        Data* source = ctx.inputs[DIFF_SOURCE].items[i];
        // Nothing to subtract, and non-spatial data, pass straight through.
        if (!any || !(data_kind(source) & AGES_PCG_DATA_SPATIAL)) {
            if (!ctx.out->publish(0, source)) return out_of_memory(ctx);
            continue;
        }
        points_in_source = points_in_source || is_points(source);
        const bool discrete = s.mode == AGES_PCG_DIFFMODE_DISCRETE ||
                              (s.mode == AGES_PCG_DIFFMODE_INFERRED && points_in_source && points_in_differences);
        CompositeData* c = new_composite(ctx, COMPOSITE_DIFFERENCE, source);
        if (!c) return out_of_memory(ctx);
        c->density_function = s.density_function;
        c->union_type = s.diff_attributes;  // see sample_composite
        c->keep_zero_density = s.keep_zero_density_points;
        bool ok = c->children.push(source);
        const Box bounds = spatial_bounds(source);
        for (uint32_t k = 0; ok && k < differences; ++k) {
            Data* d = ctx.inputs[DIFF_DIFFERENCES].items[k];
            // A difference that cannot touch the source is dropped.
            if ((data_kind(d) & AGES_PCG_DATA_SPATIAL) && boxes_intersect(bounds, spatial_bounds(d)))
                ok = c->children.push(d);
        }
        if (!ok) {
            data_free(c);
            return out_of_memory(ctx);
        }
        if (discrete && c->children.size() == 1 && is_points(source)) {
            data_free(c);
            if (!ctx.out->publish(0, source)) return out_of_memory(ctx);
            continue;
        }
        if (!publish_result(ctx, c, discrete)) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- UNION, INTERSECTION ----------------------------------------------------- */
enum : uint32_t { SET_IN, SET_OUT };
constexpr PinSpec kSetPins[] = {pin_in("In", AGES_PCG_DATA_SPATIAL), pin_out("Out", AGES_PCG_DATA_SPATIAL)};
const ages_pcg_union_settings kUnionDefaults = {AGES_PCG_UNION_LEFT_TO_RIGHT, AGES_PCG_UNIONDENS_MAXIMUM};
const ages_pcg_intersection_settings kIntersectionDefaults = {AGES_PCG_INTERDENS_MULTIPLY, 0};

bool validate_union(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_union_settings*>(p);
    return check_enum(diag, s.type, AGES_PCG_UNION_KEEP_ALL, "type") &&
           check_enum(diag, s.density_function, AGES_PCG_UNIONDENS_BINARY, "density_function");
}

bool validate_intersection(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_intersection_settings*>(p);
    return check_enum(diag, s.density_function, AGES_PCG_INTERDENS_MINIMUM, "density_function");
}

// One composite of every spatial input, where the first of them was; other data,
// and a single spatial input, pass through. Tags are those of the first input
// and of those from `tags_from` on.
Step combine(TaskCtx& ctx, uint32_t type, uint32_t union_type, uint32_t density_function, uint32_t keep_zero,
             uint32_t tags_from)
{
    const uint32_t n = item_count(ctx, SET_IN);
    uint32_t spatial = 0;
    for (uint32_t i = 0; i < n; ++i) spatial += (data_kind(item(ctx, SET_IN, i)) & AGES_PCG_DATA_SPATIAL) ? 1 : 0;
    bool combined = false;
    for (uint32_t i = 0; i < n; ++i) {
        Data* source = ctx.inputs[SET_IN].items[i];
        const bool is_spatial = (data_kind(source) & AGES_PCG_DATA_SPATIAL) != 0;
        if (!is_spatial || spatial == 1) {
            if (!ctx.out->publish(0, source)) return out_of_memory(ctx);
            continue;
        }
        if (combined) continue;
        combined = true;
        CompositeData* c = new_composite(ctx, type, source);
        if (!c) return out_of_memory(ctx);
        c->union_type = union_type;
        c->density_function = density_function;
        c->keep_zero_density = keep_zero;
        uint32_t at = 0;
        for (uint32_t k = i; k < n; ++k) {
            Data* d = ctx.inputs[SET_IN].items[k];
            if (!(data_kind(d) & AGES_PCG_DATA_SPATIAL)) continue;
            if (!c->children.push(d)) {
                data_free(c);
                return out_of_memory(ctx);
            }
            if (at >= tags_from)
                for (uint32_t t = 0; t < d->tags.count; ++t) c->tags.add(d->tags.ids[t]);
            ++at;
        }
        if (!publish(ctx, 0, c)) return out_of_memory(ctx);
    }
    return Step::Done;
}

Step run_union(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_union_settings>(ctx);
    // The original does not take the tags of the second input.
    return combine(ctx, COMPOSITE_UNION, s.type, s.density_function, 0, 2);
}

Step run_intersection(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_intersection_settings>(ctx);
    return combine(ctx, COMPOSITE_INTERSECTION, 0, s.density_function, s.keep_zero_density_points, 1);
}

/* ---- PROJECTION -------------------------------------------------------------- */
enum : uint32_t { PROJ_IN, PROJ_TARGET, PROJ_OUT };
constexpr PinSpec kProjectionPins[] = {pin_in("In", AGES_PCG_DATA_SPATIAL, AGES_PCG_PINF_REQUIRED),
                                       pin_in("Projection Target", AGES_PCG_DATA_SPATIAL, AGES_PCG_PINF_REQUIRED),
                                       pin_out("Out", AGES_PCG_DATA_SPATIAL)};
const ages_pcg_projection_settings kProjectionDefaults = {
    1, 1, 0, AGES_PCG_COLORBLEND_SOURCE, AGES_PCG_NONE, AGES_PCG_ATTRLIST_EXCLUDE, AGES_PCG_MDOP_TARGET_VALUE,
    AGES_PCG_TAGMERGE_SOURCE, 0, 0};

bool validate_projection(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_projection_settings*>(p);
    return check_enum(diag, s.color_blend, AGES_PCG_COLORBLEND_MULTIPLY, "color_blend") &&
           check_enum(diag, s.attribute_mode, AGES_PCG_ATTRLIST_INCLUDE, "attribute_mode") &&
           check_enum(diag, s.attribute_merge, AGES_PCG_MDOP_TARGET_VALUE, "attribute_merge") &&
           check_enum(diag, s.tag_merge, AGES_PCG_TAGMERGE_BOTH, "tag_merge");
}

Step run_projection(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_projection_settings>(ctx);
    if (!item_count(ctx, PROJ_IN) || !item_count(ctx, PROJ_TARGET)) return Step::Done;
    Data* target = ctx.inputs[PROJ_TARGET].items[0];
    if (!(data_kind(target) & AGES_PCG_DATA_SPATIAL)) return Step::Done;
    for (uint32_t i = 0; i < item_count(ctx, PROJ_IN); ++i) {
        Data* source = ctx.inputs[PROJ_IN].items[i];
        if (!(data_kind(source) & AGES_PCG_DATA_SPATIAL)) {
            warn(ctx, "projection input that is not spatial data is ignored");
            continue;
        }
        CompositeData* c = new_composite(ctx, COMPOSITE_PROJECTION, source);
        if (!c) return out_of_memory(ctx);
        c->projection = s;
        bool ok = c->children.push(source) && c->children.push(target) &&
                  each_listed(ctx.strings->at(s.attribute_list), LIST_AS_WRITTEN, [&](const char* name) {
                      return c->projection_attributes.push(ctx.strings->intern(name));
                  });
        if (!ok) {
            data_free(c);
            return fail(ctx, "projection: the attribute list could not be read");
        }
        if (s.tag_merge == AGES_PCG_TAGMERGE_TARGET) c->tags = TagList{};
        if (s.tag_merge != AGES_PCG_TAGMERGE_SOURCE)
            for (uint32_t t = 0; t < target->tags.count; ++t) c->tags.add(target->tags.ids[t]);
        // Points stay points.
        if (!publish_result(ctx, c, s.force_collapse_to_point != 0 || is_points(source))) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_spatial_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_DIFFERENCE, "Difference", 0, kDifferencePins);
    k.settings_size = sizeof kDifferenceDefaults;
    k.default_settings = &kDifferenceDefaults;
    k.validate = &validate_difference;
    k.run_slice = &run_difference;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_UNION, "Union", 0, kSetPins);
    k.settings_size = sizeof kUnionDefaults;
    k.default_settings = &kUnionDefaults;
    k.validate = &validate_union;
    k.run_slice = &run_union;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_INTERSECTION, "Intersection", 0, kSetPins);
    k.settings_size = sizeof kIntersectionDefaults;
    k.default_settings = &kIntersectionDefaults;
    k.validate = &validate_intersection;
    k.run_slice = &run_intersection;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_PROJECTION, "Projection", 0, kProjectionPins);
    k.settings_size = sizeof kProjectionDefaults;
    k.default_settings = &kProjectionDefaults;
    k.validate = &validate_projection;
    k.run_slice = &run_projection;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
