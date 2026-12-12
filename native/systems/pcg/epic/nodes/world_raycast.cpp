// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGWorldRaycast.cpp,
//   Public/Elements/PCGWorldRaycast.h, Private/Helpers/PCGWorldQueryHelpers.cpp,
//   Private/Elements/PCGWorldQuery.cpp, Private/Data/PCGWorldData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// WORLD_RAYCAST casts one ray per input point, answered by the host. Line traces only: collision
// shapes, object filters and the extra hit attributes of the original need
// engine data the query interface does not carry. End points and bounds come
// from the input points and the generator rather than extra pins.
// WORLD_RAY_HIT is the host's world as a surface; samplers cast the rays.
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr double kInfiniteRay = 1.0e9;  // host units

const ages_pcg_world_raycast_settings kDefaults = {
    {0, 0, 0},  // ray_direction: zero means -up
    1000.0,     // ray_length: host units (the original's 100000 cm)
    AGES_PCG_RAYMODE_INFINITE, AGES_PCG_NONE, 0, AGES_PCG_NONE, AGES_PCG_NONE,
    0, AGES_PCG_NONE, 0, 0, 0xFFFFFFFFu, 0, 0, 1, 0};

bool validate(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_world_raycast_settings*>(p);
    return check_enum(diag, s.raycast_mode, AGES_PCG_RAYMODE_SEGMENTS, "raycast_mode") &&
           check_vec(diag, s.ray_direction, "ray_direction") &&
           check_finite(diag, &s.ray_length, 1, "ray_length") &&
           check_selector(strings, s.origin_sel, diag, "origin_sel") &&
           check_selector(strings, s.ray_direction_sel, diag, "ray_direction_sel") &&
           check_selector(strings, s.end_point_sel, diag, "end_point_sel") &&
           check_selector(strings, s.ray_length_sel, diag, "ray_length_sel");
}

struct Input {
    const PointData* in;
    uint32_t first_ray, ray_count;
};
struct State : TaskState {
    ages::Array<Input> inputs;
    ages::Array<uint32_t> ray_points;  // the input point of each ray, parallel to the queries
};

void destroy_state(TaskState* base, ages::Host& host) { host.destroy(static_cast<State*>(base)); }

void drop_state(TaskCtx& ctx)
{
    if (!ctx.task_state) return;
    destroy_state(static_cast<TaskState*>(ctx.task_state), *ctx.host);
    ctx.task_state = nullptr;
}

// A selector resolved against one input; false (with a warning) if it is missing.
bool resolve(TaskCtx& ctx, const PointData* in, uint32_t offset, const Selector& fallback, int32_t type, Selector* out)
{
    Selector sel = fallback;
    if (!read_selector(*ctx.strings, offset, fallback, &sel)) return false;
    sel = selector_resolve(sel, in->last, nullptr);
    const int32_t from = selector_type(access(static_cast<const PcgData*>(in)), sel);
    Value zero, converted;
    if (from) zero = value_default(from);
    if (!from || !value_convert(zero, type, frame_of(ctx), &converted)) {
        warn(ctx, "a ray attribute is missing or has the wrong type; the input was skipped");
        return false;
    }
    *out = sel;
    return true;
}

Vec3 read_vec3(const AccessTarget& target, const Selector& sel, uint32_t row, const Frame& frame)
{
    Value v, out;
    if (!selector_read(target, sel, row, &v) || !value_convert(v, AGES_PCG_ATTR_VEC3, frame, &out))
        return v3(0, 0, 0);
    return v3(out.d[0], out.d[1], out.d[2]);
}

// Appends the rays of one input. False when out of memory.
bool cast(TaskCtx& ctx, State& st, const PointData* in)
{
    const auto& s = settings<ages_pcg_world_raycast_settings>(ctx);
    const Frame frame = frame_of(ctx);
    const uint32_t mode = s.raycast_mode;
    const bool lengths = mode == AGES_PCG_RAYMODE_NORMALIZED_WITH_LENGTH;

    Selector origin_sel, direction_sel, end_sel, length_sel;
    if (!resolve(ctx, in, s.origin_sel, selector_property(PROP_POSITION), AGES_PCG_ATTR_VEC3, &origin_sel))
        return true;
    if (mode == AGES_PCG_RAYMODE_SEGMENTS) {
        if (!resolve(ctx, in, s.end_point_sel, selector_property(PROP_POSITION), AGES_PCG_ATTR_VEC3, &end_sel))
            return true;
    } else if (s.override_ray_directions) {
        if (!resolve(ctx, in, s.ray_direction_sel, selector_property(PROP_POSITION), AGES_PCG_ATTR_VEC3,
                     &direction_sel))
            return true;
    }
    if (lengths && s.override_ray_lengths) {
        Selector last = selector_none();
        last.base = SEL_LAST;
        if (!resolve(ctx, in, s.ray_length_sel, last, AGES_PCG_ATTR_F64, &length_sel)) return true;
    }

    Vec3 constant = v3(s.ray_direction.x, s.ray_direction.y, s.ray_direction.z);
    if (length_sq(constant) == 0) constant = frame.to_h(v3(0, 0, -1));

    const AccessTarget target = access(static_cast<const PcgData*>(in));
    Input input = {in, st.ray_points.size(), 0};
    for (uint32_t i = 0; i < in->points.size(); ++i) {
        const Vec3 origin = read_vec3(target, origin_sel, i, frame);
        Vec3 ray;
        if (mode == AGES_PCG_RAYMODE_SEGMENTS) {
            ray = read_vec3(target, end_sel, i, frame) - origin;
        } else {
            ray = s.override_ray_directions ? read_vec3(target, direction_sel, i, frame) : constant;
            if (mode == AGES_PCG_RAYMODE_INFINITE) {
                ray = normalize(ray) * kInfiniteRay;
            } else if (lengths) {
                double magnitude = s.ray_length;
                Value v;
                if (s.override_ray_lengths && selector_read(target, length_sel, i, &v)) magnitude = value_number(v);
                ray = normalize(ray) * magnitude;
            }
        }
        const double reach = length(ray);
        if (!(reach > kKindaSmall) || !dfinite(reach) || !dfinite(length_sq(origin))) continue;
        const Vec3 unit = ray / reach;
        if (ctx.queries->push_ray(origin, ages_vec3{float(unit.x), float(unit.y), float(unit.z)}, reach,
                                  s.layer_mask, s.query_flags) == AGES_PCG_NONE ||
            !st.ray_points.push(i))
            return false;
    }
    input.ray_count = st.ray_points.size() - input.first_ray;
    return st.inputs.push(input);
}

Step prepare(TaskCtx& ctx)
{
    State* st = ctx.host->create<State>();
    if (!st) return out_of_memory(ctx);
    st->destroy = &destroy_state;
    st->inputs.init(*ctx.host, AGES_MEM_TEMP);
    st->ray_points.init(*ctx.host, AGES_MEM_TEMP);
    ctx.task_state = static_cast<TaskState*>(st);
    ctx.slice_count = 1;
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        const Data* d = item(ctx, 0, i);
        if (!is_points(d)) {
            warn(ctx, "input has no points and was skipped");
            continue;
        }
        if (!cast(ctx, *st, as_points(d))) return out_of_memory(ctx);
    }
    return ctx.queries->count() ? Step::NeedQueries : Step::Done;
}

// The hits (and kept misses) of one input.
bool emit(TaskCtx& ctx, const State& st, const Input& input)
{
    const auto& s = settings<ages_pcg_world_raycast_settings>(ctx);
    const Frame frame = frame_of(ctx);
    const PointData* in = input.in;
    ages::Array<uint32_t> sources;
    ages::Array<uint64_t> objects;
    sources.init(*ctx.host, AGES_MEM_TEMP);
    objects.init(*ctx.host, AGES_MEM_TEMP);

    PointData* out = point_data_new(*ctx.host, frame);
    if (!out) return false;
    bool ok = data_inherit(out, in);
    for (uint32_t k = 0; ok && k < input.ray_count; ++k) {
        const uint32_t ray = input.first_ray + k, source = st.ray_points[ray];
        const ages_pcg_query_result* r = ctx.queries->result(ray);
        const bool hit = r && r->hit &&
                         (s.unbounded || point_in_cell(*ctx.cell, *ctx.space,
                                                       v3(r->position.x, r->position.y, r->position.z)));
        if (!hit && !s.keep_original_point_on_miss) continue;
        Point p = point_to_c(frame, in->points.get(source));
        if (hit) {
            p.transform.pos = frame.to_c(v3(r->position.x, r->position.y, r->position.z));
            if (s.apply_hit_normal) {
                const Vec3 normal =
                    normalize(frame.to_c(v3(r->normal.x, r->normal.y, r->normal.z)), v3(0, 0, 1));
                p.transform.rot = surface_rotation(normal);
                p.transform.scale = v3s(1);
            }
            p.density = 1.0f;
            p.seed = seed_from_position(p.transform.pos, out->seed_quantum);
        } else {
            p.density = 0.0f;
        }
        ok = out->points.push(point_to_h(frame, p)) && sources.push(source) && objects.push(hit ? r->hit_object : 0);
    }
    ok = ok && out->elements.gather_from(in->elements, sources.data(), sources.size());
    if (ok && s.hit_object_name) {
        const int32_t col = out->elements.ensure(s.hit_object_name, AGES_PCG_ATTR_ASSET, frame);
        ok = col >= 0;
        for (uint32_t i = 0; ok && i < objects.size(); ++i)
            ok = out->elements.set(col, i, value_asset(objects[i]), frame);
    }
    if (!ok) {
        data_free(out);
        return false;
    }
    out->points.compact();
    return publish(ctx, 0, out);
}

Step run(TaskCtx& ctx, uint32_t)
{
    const State* st = static_cast<const State*>(static_cast<TaskState*>(ctx.task_state));
    if (!st) return Step::Error;
    for (uint32_t i = 0; i < st->inputs.size(); ++i)
        if (!emit(ctx, *st, st->inputs[i])) return out_of_memory(ctx);
    return Step::Done;
}

Step finish(TaskCtx& ctx)
{
    drop_state(ctx);
    return Step::Done;
}

constexpr PinSpec kPins[] = {pin_in("In", AGES_PCG_DATA_POINT, AGES_PCG_PINF_REQUIRED),
                             pin_out("Out", AGES_PCG_DATA_POINT)};

/* ---- WORLD_RAY_HIT ----------------------------------------------------------- */
constexpr PinSpec kHitPins[] = {pin_out("Out", AGES_PCG_DATA_HOST_SURFACE)};
const ages_pcg_world_ray_hit_settings kHitDefaults = {{0, 0, 0}, 1000.0, 0xFFFFFFFFu, 0, 0, 0};

bool validate_ray_hit(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_world_ray_hit_settings*>(p);
    return check_vec(diag, s.ray_direction, "ray_direction") && check_finite(diag, &s.ray_length, 1, "ray_length");
}

// The surface covers the generator's box.
Step run_ray_hit(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_world_ray_hit_settings>(ctx);
    const Frame frame = frame_of(ctx);
    HostSurfaceData* h = host_surface_data_new(*ctx.host, frame);
    if (!h) return out_of_memory(ctx);
    init_seed_quantum(ctx, h);
    h->volume = frame.to_c(ctx.cell->bounds);
    const Vec3 direction = frame.to_c(s.ray_direction);
    const double magnitude = length(direction);
    // As in the original, the direction's length scales the ray.
    const bool given = magnitude > kSmall;
    h->ray_direction = given ? direction / magnitude : v3(0, 0, -1);
    h->ray_length = given ? s.ray_length * magnitude : s.ray_length;
    h->layer_mask = s.layer_mask;
    h->query_flags = s.query_flags;
    h->hit_object_name = s.hit_object_name;
    return publish(ctx, 0, h) ? Step::Done : out_of_memory(ctx);
}

}  // namespace

void add_raycast_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_WORLD_RAYCAST, "WorldRaycast", NODE_HOST_QUERIES | NODE_NO_CACHE, kPins);
    k.settings_size = sizeof kDefaults;
    k.default_settings = &kDefaults;
    k.validate = &validate;
    k.prepare = &prepare;
    k.run_slice = &run;
    k.finish = &finish;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_WORLD_RAY_HIT, "WorldRayHit", NODE_NO_CACHE, kHitPins);
    k.settings_size = sizeof kHitDefaults;
    k.default_settings = &kHitDefaults;
    k.validate = &validate_ray_hit;
    k.run_slice = &run_ray_hit;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
