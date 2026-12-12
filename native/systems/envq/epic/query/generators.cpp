// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/Generators/EnvQueryGenerator_{SimpleGrid,Donut,OnCircle,Cone,CurrentLocation,
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/Generators/  PathingGrid,ActorsOfClass,PerceivedActors,ProjectedPoints,Composite}.cpp
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryTraceHelpers.cpp (projection and trace rules)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: axes go through Space (angles about up, from forward toward right),
// angles arrive in radians, navigation and collision work becomes host requests,
// and each loop is bounded by the run's item reservation.

#include "types.hpp"

namespace ages {
namespace envq {
namespace {

constexpr uint32_t kMaxSteps = 4096;  // per loop dimension of one generator
constexpr float kRadToDeg = 57.295779513082320877f;
constexpr float kDegToRad = 0.017453292519943295769f;

// The authored degree value behind a radian one, so that arc and cone limits
// land exactly where 5.9's degree arithmetic puts them.
float degrees_of(float radians) { return __builtin_roundf(radians * kRadToDeg * 1024.0f) / 1024.0f; }

// Stops the loops once a push was refused. The flag is sticky, so the size is
// what says whether the current option's reservation is used up.
bool full(const QueryInstance& q)
{
    return q.items.size() >= q.s.item_cap && (q.s.info_flags & AGES_ENVQ_QINFO_TRUNCATED) != 0;
}

void push(QueryInstance& q, ages_vec3 pos, uint32_t center, ages_quat rot = dmath::quat_identity(), uint64_t entity = 0,
          int32_t type = AGES_ENVQ_ITEM_POINT)
{
    if (q.items.size() >= q.s.item_cap) {
        q.s.info_flags |= AGES_ENVQ_QINFO_TRUNCATED;
        return;
    }
    Item item = {};
    item.pos = pos;
    item.rot = rot;
    item.entity = entity;
    item.center = center;
    item.type = type;
    q.items.push(item);
}

uint32_t clamp_steps(int32_t v) { return v < 0 ? 0u : (uint32_t(v) > kMaxSteps ? kMaxSteps : uint32_t(v)); }

uint32_t clamp_count(float v)
{
    if (!(v > 0.0f)) return 0;
    return v < float(kMaxSteps) ? uint32_t(v) : kMaxSteps;
}

uint32_t grid_side(const QueryInstance& q, const ages_envq_generator_desc& g)
{
    const float radius = value_of(q, g.v[0]);
    const float density = value_of(q, g.v[1]);
    if (!(density > 0.0f && radius > 0.0f)) return 0;
    return clamp_count(radius * 2.0f / density + 1.0f);
}

// Heading, in radians, of the arc's bisector (GetArcBisectorAngle).
float arc_bisector(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g)
{
    if (!(g.flags & AGES_ENVQ_GEN_DEFINE_ARC)) return 0.0f;
    if (g.arc.mode == AGES_ENVQ_DIR_TWO_POINTS) {
        if (context_count(w, q, g.arc.from) && context_count(w, q, g.arc.to)) {
            const ages_vec3 a = context_value(w, q, g.arc.from, 0, nullptr).pos;
            const ages_vec3 b = context_value(w, q, g.arc.to, 0, nullptr).pos;
            return w.space.heading_of(dmath::sub(b, a));
        }
    } else if (context_count(w, q, g.arc.rotation)) {
        return w.space.yaw_of(context_value(w, q, g.arc.rotation, 0, nullptr).rot);
    }
    return 0.0f;
}

bool angle_allowed(float angle, float bisector, float arc_degrees, bool constrain)
{
    if (!constrain) return true;
    float delta = (angle - bisector) * kRadToDeg;
    delta -= 360.0f * __builtin_floorf((delta + 180.0f) / 360.0f);  // to [-180, 180)
    // 5.9 compares against the whole arc angle, not half of it.
    return __builtin_fabsf(delta) - 0.01f < arc_degrees;
}

uint32_t ring_points(float ring_radius, float space)
{
    return clamp_count(__builtin_ceilf(dmath::kTwoPi * ring_radius / space) + 1.0f);
}

void generate_donut(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    const uint32_t centers = context_count(w, q, g.center);
    if (!centers) return;
    const float inner = value_of(q, g.v[0]);
    const float outer = value_of(q, g.v[1]);
    const uint32_t rings = clamp_steps(int_of(q, g.v[2]));
    if (inner < 0.0f || !(outer > 0.0f) || inner > outer || rings < 1) return;

    const float bisector = arc_bisector(w, q, g);
    float arc = degrees_of(value_of(q, g.v[5]));
    arc = arc < 0.0f ? 0.0f : (arc > 360.0f ? 360.0f : arc);
    const bool constrain = (g.flags & AGES_ENVQ_GEN_DEFINE_ARC) != 0;
    const bool spiral = (g.flags & AGES_ENVQ_GEN_SPIRAL) != 0;
    const float radius_delta = rings > 1 ? (outer - inner) / float(rings - 1) : 0.0f;

    auto emit = [&](float angle, float radius) {
        float sine, cosine;
        dmath::sincos(angle, &sine, &cosine);
        const ages_vec3 offset = w.space.vec(radius * cosine, radius * sine, 0.0f);
        for (uint32_t c = 0; c < centers && !full(q); ++c)
            push(q, dmath::add(context_value(w, q, g.center, c, nullptr).pos, offset), c);
    };

    if (g.spacing == AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS) {
        const uint32_t points = clamp_steps(int_of(q, g.v[3]));
        if (points < 1) return;
        const float delta = dmath::kTwoPi / float(points);
        float section = bisector;
        if (!spiral) {
            for (uint32_t s = 0; s < points && !full(q); ++s, section += delta) {
                if (!angle_allowed(section, bisector, arc, constrain)) continue;
                float radius = inner;
                for (uint32_t r = 0; r < rings && !full(q); ++r, radius += radius_delta) emit(section, radius);
            }
        } else {
            const float ring_delta = delta / float(rings);
            float radius = inner;
            float ring_offset = 0.0f;
            for (uint32_t r = 0; r < rings && !full(q); ++r, radius += radius_delta, ring_offset += ring_delta)
                for (uint32_t s = 0; s < points && !full(q); ++s, section += delta) {
                    const float angle = ring_offset + section;
                    if (angle_allowed(angle, bisector, arc, constrain)) emit(angle, radius);
                }
        }
    } else {
        const float space = value_of(q, g.v[4]);
        if (!(space > 0.0f)) return;
        float radius = inner;
        float section = bisector;
        for (uint32_t r = 0; r < rings && !full(q); ++r, radius += radius_delta) {
            const uint32_t points = ring_points(radius, space);
            if (!points) continue;
            const float delta = dmath::kTwoPi / float(points);
            for (uint32_t p = 0; p < points && !full(q); ++p, section += delta)
                if (angle_allowed(section, bisector, arc, constrain)) emit(section, radius);
            section = spiral ? section + delta : bisector;
        }
    }
}

struct Circle {
    uint32_t steps = 0;
    float step_angle = 0.0f;  // radians
    float arc = 0.0f;         // degrees
    float radius = 0.0f;
};

bool circle_of(const QueryInstance& q, const ages_envq_generator_desc& g, Circle* out)
{
    const float arc = degrees_of(value_of(q, g.v[3]));
    const float radius = value_of(q, g.v[0]);
    const float space = value_of(q, g.v[1]);
    const int32_t number = int_of(q, g.v[2]);
    const bool by_space = g.spacing == AGES_ENVQ_SPACING_BY_SPACE_BETWEEN;
    if (!(arc > 0.0f) || arc > 360.0f || !(radius > 0.0f) || (by_space && !(space > 0.0f)) || (!by_space && number <= 0))
        return false;
    uint32_t steps, between;
    if (by_space) {
        const float length = dmath::kTwoPi * radius * (arc / 360.0f);
        steps = clamp_count(__builtin_ceilf(length / space) + 1.0f);
        between = steps > 1 ? steps - 1 : 1;
    } else {
        steps = clamp_steps(number);
        between = steps;
    }
    out->steps = steps;
    out->step_angle = arc * kDegToRad / float(between);
    out->arc = arc;
    out->radius = radius;
    return true;
}

ages_vec3 circle_center(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g, uint32_t c)
{
    return dmath::add(context_value(w, q, g.center, c, nullptr).pos, dmath::scale(w.space.up, value_of(q, g.v[4])));
}

void generate_circle(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    Circle circle;
    if (!circle_of(q, g, &circle)) return;
    ages_vec3 direction = w.space.forward;
    if (g.flags & AGES_ENVQ_GEN_DEFINE_ARC) {
        // CalcDirection: querier facing unless the arc direction resolves.
        direction = w.space.forward_of(context_value(w, q, AGES_ENVQ_CTX_QUERIER, 0, nullptr).rot);
        if (g.arc.mode == AGES_ENVQ_DIR_TWO_POINTS) {
            if (context_count(w, q, g.arc.from) && context_count(w, q, g.arc.to))
                direction = dmath::normalize(dmath::sub(context_value(w, q, g.arc.to, 0, nullptr).pos,
                                                        context_value(w, q, g.arc.from, 0, nullptr).pos));
        } else if (context_count(w, q, g.arc.rotation)) {
            direction = w.space.forward_of(context_value(w, q, g.arc.rotation, 0, nullptr).rot);
        }
    }
    const float start_angle = value_of(q, g.v[5]) - circle.arc * kDegToRad * 0.5f;
    const ages_vec3 start =
        dmath::scale(dmath::quat_rotate(w.space.heading_rotation(start_angle), direction), circle.radius);
    const uint32_t centers = context_count(w, q, g.center);
    for (uint32_t c = 0; c < centers && !full(q); ++c) {
        const ages_vec3 center = circle_center(w, q, g, c);
        for (uint32_t k = 0; k < circle.steps && !full(q); ++k)
            push(q, dmath::add(center, dmath::quat_rotate(w.space.heading_rotation(circle.step_angle * float(k)), start)),
                 c);
    }
}

struct Cone {
    float degrees, step, distance;
    uint32_t per_angle;
};

bool cone_of(const QueryInstance& q, const ages_envq_generator_desc& g, Cone* out)
{
    float degrees = __builtin_fabsf(degrees_of(value_of(q, g.v[1])));
    degrees = degrees > 359.0f ? 359.0f : degrees;
    if (!(degrees > 0.0f)) return false;
    float step = degrees_of(value_of(q, g.v[2]));
    step = step < 1.0f ? 1.0f : (step > 359.0f ? 359.0f : step);
    const float distance = value_of(q, g.v[0]);
    const float range = value_of(q, g.v[3]) > 0.0f ? value_of(q, g.v[3]) : 0.0f;
    out->degrees = degrees;
    out->step = step;
    out->distance = distance;
    out->per_angle = distance > 0.0f ? clamp_count(range / distance) : 0u;
    return true;
}

void generate_cone(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    Cone cone;
    if (!cone_of(q, g, &cone)) return;
    const uint32_t centers = context_count(w, q, g.center);
    for (uint32_t c = 0; c < centers && !full(q); ++c) {
        const ContextValue center = context_value(w, q, g.center, c, nullptr);
        const ages_vec3 forward = w.space.forward_of(center.rot);
        for (float angle = -(cone.degrees * 0.5f); angle < cone.degrees * 0.5f && !full(q); angle += cone.step) {
            const ages_vec3 axis = dmath::quat_rotate(w.space.heading_rotation(angle * kDegToRad), forward);
            for (uint32_t p = 1; p <= cone.per_angle && !full(q); ++p)
                push(q, dmath::add(center.pos, dmath::scale(axis, float(p) * cone.distance)), c);
        }
        if (g.flags & AGES_ENVQ_GEN_INCLUDE_CONTEXT) push(q, center.pos, c);
    }
}

void generate_entities(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    const bool use_radius = bool_of(q, g.v[0]);
    const float radius = value_of(q, g.v[1]);
    const uint32_t centers = use_radius ? context_count(w, q, g.center) : 0;
    const uint32_t category = uint32_t(g.category);
    const uint32_t count = world_entity_count(w);
    for (uint32_t i = 0; i < count && !full(q); ++i) {
        const Entity& e = *world_entity_at(w, i);
        if (category && e.category != category && !w.tags.matches(e.category, category)) continue;
        bool inside = !use_radius;
        for (uint32_t c = 0; c < centers && !inside; ++c)
            inside = dmath::distance_sq(context_value(w, q, g.center, c, nullptr).pos, e.pos) < radius * radius;
        if (inside) push(q, e.pos, 0, e.rot, e.id, AGES_ENVQ_ITEM_ENTITY);
    }
}

ages_envq_listener listener_for(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g,
                                const ContextValue& v)
{
    ages_envq_listener l = {};
    if (q.s.listener && g.center == AGES_ENVQ_CTX_QUERIER)
        l.id = q.s.listener;
    else if (v.entity)
        l = perception_listener_of_body(w, v.entity);
    return l;
}

void generate_perceived(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    const uint32_t centers = context_count(w, q, g.center);
    const float radius = value_of(q, g.v[0]);
    const uint32_t known = (g.flags & AGES_ENVQ_GEN_KNOWN_ACTORS) ? 1u : 0u;
    uint64_t* ids = q.ids.data();
    uint32_t total = 0;
    for (uint32_t c = 0; c < centers; ++c) {
        const ContextValue v = context_value(w, q, g.center, c, nullptr);
        const ages_envq_listener l = listener_for(w, q, g, v);
        if (!l.id) continue;
        const uint32_t room = q.ids.size() - total;
        const uint32_t found = perception_perceived(w, l, g.category, known, v.pos, radius, ids + total, room);
        if (found > room) q.s.info_flags |= AGES_ENVQ_QINFO_TRUNCATED;
        total += found > room ? room : found;
    }
    // Several listeners: one sorted list without duplicates.
    for (uint32_t i = 1; i < total; ++i) {
        const uint64_t id = ids[i];
        uint32_t j = i;
        for (; j > 0 && ids[j - 1] > id; --j) ids[j] = ids[j - 1];
        ids[j] = id;
    }
    for (uint32_t i = 0; i < total; ++i) {
        if (i && ids[i] == ids[i - 1]) continue;
        const Entity* e = world_entity_find(w, ids[i]);
        if (e) push(q, e->pos, 0, e->rot, e->id, AGES_ENVQ_ITEM_ENTITY);
    }
}

}  // namespace

uint64_t generator_bound(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g)
{
    const uint64_t centers = context_count(w, q, g.center);
    switch (g.kind) {
    case AGES_ENVQ_GEN_SIMPLE_GRID:
    case AGES_ENVQ_GEN_PATHING_GRID: {
        const uint64_t side = grid_side(q, g);
        return side * side * centers;
    }
    case AGES_ENVQ_GEN_DONUT: {
        const uint32_t rings = clamp_steps(int_of(q, g.v[2]));
        if (g.spacing == AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS)
            return uint64_t(rings) * clamp_steps(int_of(q, g.v[3])) * centers;
        const float space = value_of(q, g.v[4]);
        const float inner = value_of(q, g.v[0]);
        const float outer = value_of(q, g.v[1]);
        if (!(space > 0.0f) || inner < 0.0f || !(outer > 0.0f) || inner > outer) return 0;
        const float delta = rings > 1 ? (outer - inner) / float(rings - 1) : 0.0f;
        uint64_t total = 0;
        float radius = inner;
        for (uint32_t r = 0; r < rings; ++r, radius += delta) total += ring_points(radius, space);
        return total * centers;
    }
    case AGES_ENVQ_GEN_ON_CIRCLE: {
        Circle circle;
        return circle_of(q, g, &circle) ? uint64_t(circle.steps) * centers : 0;
    }
    case AGES_ENVQ_GEN_CONE: {
        Cone cone;
        if (!cone_of(q, g, &cone)) return 0;
        const uint64_t angles = uint64_t(clamp_count(__builtin_ceilf(cone.degrees / cone.step))) + 1;
        return (angles * cone.per_angle + 1) * centers;
    }
    case AGES_ENVQ_GEN_CURRENT_LOCATION:
    case AGES_ENVQ_GEN_CONTEXT_ITEMS: return centers;
    case AGES_ENVQ_GEN_ENTITIES: return world_entity_count(w);
    case AGES_ENVQ_GEN_PERCEIVED: {
        uint64_t total = 0;
        for (uint32_t c = 0; c < centers; ++c) {
            const ages_envq_listener l = listener_for(w, q, g, context_value(w, q, g.center, c, nullptr));
            if (l.id) total += perception_perceived_bound(w, l);
        }
        return total;
    }
    default: return 0;
    }
}

void generate_candidates(const World& w, QueryInstance& q, const ages_envq_generator_desc& g)
{
    switch (g.kind) {
    case AGES_ENVQ_GEN_SIMPLE_GRID:
    case AGES_ENVQ_GEN_PATHING_GRID: {
        const uint32_t side = grid_side(q, g);
        const float density = value_of(q, g.v[1]);
        const int32_t half = int32_t(side / 2);
        const uint32_t centers = context_count(w, q, g.center);
        for (uint32_t c = 0; c < centers && !full(q); ++c) {
            const ages_vec3 center = context_value(w, q, g.center, c, nullptr).pos;
            for (uint32_t x = 0; x < side && !full(q); ++x)
                for (uint32_t y = 0; y < side && !full(q); ++y)
                    push(q,
                         dmath::sub(center, w.space.vec(density * float(int32_t(x) - half),
                                                        density * float(int32_t(y) - half), 0.0f)),
                         c);
        }
        break;
    }
    case AGES_ENVQ_GEN_DONUT: generate_donut(w, q, g); break;
    case AGES_ENVQ_GEN_ON_CIRCLE: generate_circle(w, q, g); break;
    case AGES_ENVQ_GEN_CONE: generate_cone(w, q, g); break;
    case AGES_ENVQ_GEN_CURRENT_LOCATION: {
        const uint32_t centers = context_count(w, q, g.center);
        for (uint32_t c = 0; c < centers && !full(q); ++c) push(q, context_value(w, q, g.center, c, nullptr).pos, c);
        break;
    }
    case AGES_ENVQ_GEN_CONTEXT_ITEMS: {
        const uint32_t centers = context_count(w, q, g.center);
        for (uint32_t c = 0; c < centers && !full(q); ++c) {
            const ContextValue v = context_value(w, q, g.center, c, nullptr);
            push(q, v.pos, c, v.rot, g.item_type == AGES_ENVQ_ITEM_ENTITY ? v.entity : 0, g.item_type);
        }
        break;
    }
    case AGES_ENVQ_GEN_ENTITIES: generate_entities(w, q, g); break;
    case AGES_ENVQ_GEN_PERCEIVED: generate_perceived(w, q, g); break;
    default: break;
    }
}

bool needs_circle_trace(const ages_envq_generator_desc& g)
{
    return g.kind == AGES_ENVQ_GEN_ON_CIRCLE && g.trace.mode != AGES_ENVQ_TRACE_NONE;
}

bool needs_projection(const ages_envq_generator_desc& g)
{
    if (g.kind == AGES_ENVQ_GEN_ENTITIES || g.kind == AGES_ENVQ_GEN_PERCEIVED || g.kind == AGES_ENVQ_GEN_CONTEXT_ITEMS)
        return false;
    return g.projection.mode == AGES_ENVQ_TRACE_NAVIGATION || g.projection.mode == AGES_ENVQ_TRACE_GEOMETRY_BY_CHANNEL
           || g.projection.mode == AGES_ENVQ_TRACE_GEOMETRY_BY_PROFILE;
}

void circle_trace_request(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g, const Item& item,
                          ages_envq_host_request* r)
{
    const ages_envq_trace& t = g.trace;
    r->a = circle_center(w, q, g, item.center);
    r->b = item.pos;
    r->channel = t.channel;
    r->flags = t.flags;
    r->filter = t.nav_filter;
    r->shape = t.shape;
    r->extent = ages_vec3{ t.extent_x, t.extent_y, t.extent_z };
    if (t.shape == AGES_ENVQ_SHAPE_BOX) r->rot = w.space.rotation_to(dmath::sub(r->b, r->a));
    if (g.flags & AGES_ENVQ_GEN_IGNORE_CONTEXT_ENTITIES)
        r->ignore_a = context_value(w, q, g.center, item.center, nullptr).entity;
    r->kind = t.mode == AGES_ENVQ_TRACE_NAVIGATION              ? AGES_ENVQ_REQ_NAV_RAYCAST
              : t.mode == AGES_ENVQ_TRACE_NAVIGATION_OVER_LEDGES ? AGES_ENVQ_REQ_NAV_LEDGES
                                                                 : AGES_ENVQ_REQ_TRACE_HIT;
}

void circle_trace_result(const ages_envq_generator_desc& g, Item& item, const ages_envq_host_result& res)
{
    if (g.trace.mode == AGES_ENVQ_TRACE_NAVIGATION) {
        item.pos = res.pos;  // where the raycast stopped (the end if nothing was hit)
    } else if (g.trace.mode == AGES_ENVQ_TRACE_NAVIGATION_OVER_LEDGES) {
        if (res.hit)
            item.pos = res.pos;
        else
            item.discarded = 1;
    } else if (res.hit) {
        item.pos = res.pos;
    }
}

void projection_request(const World& w, const ages_envq_trace& t, ages_vec3 point, ages_envq_host_request* r)
{
    r->channel = t.channel;
    r->flags = t.flags;
    r->filter = t.nav_filter;
    if (t.mode == AGES_ENVQ_TRACE_NAVIGATION) {
        r->kind = AGES_ENVQ_REQ_NAV_PROJECT;
        r->a = dmath::add(point, dmath::scale(w.space.up, (t.project_up - t.project_down) * 0.5f));
        r->extent = ages_vec3{ t.extent_x, t.extent_x, (t.project_down + t.project_up) * 0.5f };
    } else {
        r->kind = AGES_ENVQ_REQ_TRACE_HIT;
        r->shape = t.shape;
        r->a = dmath::add(point, dmath::scale(w.space.up, t.project_up));
        r->b = dmath::sub(point, dmath::scale(w.space.up, t.project_down));
        r->extent = ages_vec3{ t.extent_x, t.extent_y, t.extent_z };
    }
}

bool projection_result(const World& w, const ages_envq_trace& t, const ages_envq_host_result& res, ages_vec3* out)
{
    if (!res.hit) return false;
    *out = dmath::add(res.pos, dmath::scale(w.space.up, t.post_projection_vertical_offset));
    return true;
}

void pathing_grid_request(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g, const Item& item,
                          uint32_t center, ages_envq_host_request* r)
{
    const ages_vec3 from = context_value(w, q, g.center, center, nullptr).pos;
    const bool path_to_item = bool_of(q, g.v[2]);
    r->kind = AGES_ENVQ_REQ_PATH;
    r->a = path_to_item ? from : item.pos;
    r->b = path_to_item ? item.pos : from;
    r->filter = g.projection.nav_filter;
    // 5.9 floods the navigation mesh from the context; a bounded path per point
    // keeps the same set when path costs are lengths.
    const float limit = value_of(q, g.v[0]) * value_of(q, g.v[3]);
    r->max_distance = limit > 0.0f ? limit : 0.0f;
}

}  // namespace envq
}  // namespace ages
