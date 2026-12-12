// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Floaters, the step_begin / step_range / step_end frame, and the share of the
// load each pontoon takes. The force rules are in epic/.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kFloatFlags = AGES_WATER_FLOAT_CENTER_ON_COM | AGES_WATER_FLOAT_DRAG |
                                 AGES_WATER_FLOAT_RIVER_FORCES | AGES_WATER_FLOAT_ALWAYS_LATERAL_PUSH |
                                 AGES_WATER_FLOAT_CURRENT_UPSTREAM | AGES_WATER_FLOAT_DOWNSTREAM_TURN |
                                 AGES_WATER_FLOAT_WAVES | AGES_WATER_FLOAT_SIMPLE_WAVES;

bool not_negative(float v) { return finite(v) && v >= 0.0f; }

bool params_ok(const ages_water_buoyancy& b)
{
    return (b.flags & ~kFloatFlags) == 0 && not_negative(b.buoyancy_coefficient_n_m3) && not_negative(b.damp_n_s_m) &&
           not_negative(b.damp2_n_s2_m2) && not_negative(b.ramp_min_speed_kmh) && finite(b.ramp_max_speed_kmh) &&
           b.ramp_max_speed_kmh > b.ramp_min_speed_kmh && not_negative(b.ramp_max) && not_negative(b.max_force_n) &&
           not_negative(b.drag_coefficient) && not_negative(b.drag_coefficient2) &&
           not_negative(b.angular_drag_coefficient) && not_negative(b.max_drag_speed_kmh) &&
           finite(b.shore_push_factor) && finite(b.river_path_width_m) && b.river_path_width_m > 0.0f &&
           not_negative(b.max_shore_push_m_s2) && not_negative(b.water_velocity_strength) &&
           not_negative(b.max_water_accel_m_s2) && not_negative(b.downstream_strength) && b.downstream_strength <= 1.0f &&
           not_negative(b.downstream_stiffness) && not_negative(b.downstream_damping) &&
           not_negative(b.downstream_max_accel) && finite(b.downstream_axis);
}

bool floater_desc_ok(const ages_water_floater_desc& d)
{
    if (d.buoyancy.size < sizeof(ages_water_buoyancy) || d.buoyancy.version != AGES_WATER_BUOYANCY_VERSION ||
        !params_ok(d.buoyancy))
        return false;
    if (d.mode == AGES_WATER_FLOATER_PONTOONS) {
        if (d.pontoon_count < 1 || d.pontoon_count > AGES_WATER_MAX_PONTOONS || !d.pontoons || d.shape_count)
            return false;
        if (d.buoyancy.river_pontoon_index >= d.pontoon_count) return false;
        for (uint32_t i = 0; i < d.pontoon_count; ++i) {
            const ages_water_pontoon& p = d.pontoons[i];
            if (!finite(p.position) || !finite(p.radius) || !(p.radius > 0.0f) || p.flags) return false;
        }
        return true;
    }
    if (d.mode != AGES_WATER_FLOATER_SHAPES) return false;
    if (d.shape_count < 1 || d.shape_count > AGES_WATER_MAX_SHAPES || !d.shapes || d.pontoon_count) return false;
    for (uint32_t i = 0; i < d.shape_count; ++i) {
        const ages_water_shape& s = d.shapes[i];
        if (!finite(s.local.pos) || !finite(s.local.rot) || !finite(s.local.scale)) return false;
        if (s.kind == AGES_WATER_SHAPE_BOX) {
            if (!finite(s.half_extents) || !(s.half_extents.x > 0.0f && s.half_extents.y > 0.0f && // AGES-AXIS-OK: box space
                                             s.half_extents.z > 0.0f))                             // AGES-AXIS-OK: box space
                return false;
        } else if (s.kind != AGES_WATER_SHAPE_HULL || !s.hull_id) {
            return false;
        }
    }
    return true;
}

bool state_ok(const ages_water_floater_state& s)
{
    const float q = s.rotation.x * s.rotation.x + s.rotation.y * s.rotation.y + s.rotation.z * s.rotation.z + // AGES-AXIS-OK: length
                    s.rotation.w * s.rotation.w;
    return finite(s.rotation) && q > 0.98f && q < 1.02f && finite(s.position) && finite(s.linear_velocity) &&
           finite(s.angular_velocity) && finite(s.center_of_mass) && finite(s.inertia) && finite(s.mass_kg) &&
           s.mass_kg > 0.0f && s.inertia.x >= 0.0f && s.inertia.y >= 0.0f && s.inertia.z >= 0.0f; // AGES-AXIS-OK: body space
}

Floater* find_floater(World& w, ages_water_floater id)
{
    return w.floaters.valid(id.id) ? w.floater_data[HandlePool::index(id.id)] : nullptr;
}

uint32_t full_mask(uint32_t count) { return count >= 32 ? 0xFFFFFFFFu : (1u << count) - 1u; }

} // namespace

void pontoon_weights(const Frame& frame, const ages_water_pontoon* pontoons, uint32_t count, uint32_t mask,
                     const ages_vec3& local_com, uint32_t params_flags, float* out_weights)
{
    // Minimum-norm weights: sum 1, weighted wave-plane position on the target.
    // With centred coordinates this is 1/n plus a correction from the 2x2
    // scatter matrix of the pontoon positions.
    float x[AGES_WATER_MAX_PONTOONS], y[AGES_WATER_MAX_PONTOONS];
    if (count > AGES_WATER_MAX_PONTOONS) count = AGES_WATER_MAX_PONTOONS;
    uint32_t n = 0;
    float cx = 0, cy = 0;
    for (uint32_t i = 0; i < count; ++i) {
        out_weights[i] = 0.0f;
        if (!(mask & (1u << i))) continue;
        x[i] = dmath::dot(pontoons[i].position, frame.forward);
        y[i] = dmath::dot(pontoons[i].position, frame.right);
        cx += x[i];
        cy += y[i];
        ++n;
    }
    if (!n) return;
    cx /= float(n);
    cy /= float(n);
    // Positions relative to the centre of mass have it at the origin.
    const bool at_origin = (params_flags & AGES_WATER_FLOAT_CENTER_ON_COM) != 0;
    const float tx = (at_origin ? 0.0f : dmath::dot(local_com, frame.forward)) - cx;
    const float ty = (at_origin ? 0.0f : dmath::dot(local_com, frame.right)) - cy;

    float sxx = 0, sxy = 0, syy = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!(mask & (1u << i))) continue;
        x[i] -= cx;
        y[i] -= cy;
        sxx += x[i] * x[i];
        sxy += x[i] * y[i];
        syy += y[i] * y[i];
    }
    const float trace = sxx + syy;
    const float det = sxx * syy - sxy * sxy;
    float ax = 0, ay = 0; // weight = 1/n + ax * x + ay * y
    if (det > 1e-6f * trace * trace) {
        ax = (syy * tx - sxy * ty) / det;
        ay = (sxx * ty - sxy * tx) / det;
    } else if (trace > 0.0f) {
        // All in a line: balance along the line only. The scatter matrix has
        // rank one, so its pseudo-inverse is itself over its trace squared.
        const float inv = 1.0f / (trace * trace);
        ax = (sxx * tx + sxy * ty) * inv;
        ay = (sxy * tx + syy * ty) * inv;
    }
    float sum = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!(mask & (1u << i))) continue;
        float w = 1.0f / float(n) + ax * x[i] + ay * y[i];
        if (!(w > 0.0f)) w = 0.0f; // a pontoon cannot pull down
        out_weights[i] = w;
        sum += w;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (!(mask & (1u << i))) continue;
        out_weights[i] = sum > 0.0f ? out_weights[i] / sum : 1.0f / float(n);
    }
}

ages_result floater_make(ages_plugin_ctx* ctx, const ages_water_floater_desc& desc, Floater** out)
{
    if (!floater_desc_ok(desc)) return AGES_ERR_INVALID_ARG;
    Floater* f = ctx->host.create<Floater>();
    if (!f) return AGES_ERR_OUT_OF_MEMORY;
    f->init(ctx->host);
    f->desc = desc;
    f->desc.size = sizeof(ages_water_floater_desc);
    f->desc._pad0 = 0;
    f->desc.pontoons = nullptr;
    f->desc.shapes = nullptr;
    f->desc.buoyancy.size = sizeof(ages_water_buoyancy);
    f->desc.buoyancy._pad0 = 0.0f;
    if (!f->pontoons.append(desc.pontoons, desc.pontoon_count) || !f->shapes.append(desc.shapes, desc.shape_count)) {
        ctx->host.destroy(f);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < f->pontoons.size(); ++i) f->pontoons[i]._pad0 = 0;
    for (uint32_t i = 0; i < f->shapes.size(); ++i) {
        f->shapes[i]._pad0 = 0;
        f->shapes[i]._pad1 = 0.0f;
        f->shapes[i].local._pad0 = f->shapes[i].local._pad1 = 0.0f;
    }
    *out = f;
    return AGES_OK;
}

void floater_free(ages_plugin_ctx* ctx, Floater* floater) { ctx->host.destroy(floater); }

ages_result AGES_CALL floater_create(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_floater_desc* desc,
                                     ages_water_floater* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ages_result r = check_struct(desc, AGES_WATER_FLOATER_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (w->floaters.size() >= AGES_WATER_MAX_FLOATERS) return AGES_ERR_STATE;
    Floater* f = nullptr;
    r = floater_make(ctx, *desc, &f);
    if (r != AGES_OK) return r;
    const uint64_t id = w->floaters.alloc();
    const uint32_t index = id ? HandlePool::index(id) : 0;
    if (id == AGES_NULL_ID || (index >= w->floater_data.size() && !w->floater_data.resize(index + 1))) {
        if (id) w->floaters.free(id);
        floater_free(ctx, f);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->floater_data[index] = f;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL floater_set(ages_plugin_ctx* ctx, ages_water_world world, ages_water_floater floater,
                                  const ages_water_floater_desc* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Floater* old = find_floater(*w, floater);
    if (!old) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    ages_result r = check_struct(desc, AGES_WATER_FLOATER_DESC_VERSION);
    if (r != AGES_OK) return r;
    Floater* f = nullptr;
    r = floater_make(ctx, *desc, &f);
    if (r != AGES_OK) return r;
    f->in_water = old->in_water;
    f->stamp = old->stamp;
    w->floater_data[HandlePool::index(floater.id)] = f;
    floater_free(ctx, old);
    return AGES_OK;
}

ages_result AGES_CALL floater_destroy(ages_plugin_ctx* ctx, ages_water_world world, ages_water_floater floater)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Floater* f = find_floater(*w, floater);
    if (!f) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    w->floater_data[HandlePool::index(floater.id)] = nullptr;
    w->floaters.free(floater.id);
    floater_free(ctx, f);
    return AGES_OK;
}

ages_result AGES_CALL step_begin(ages_plugin_ctx* ctx, ages_water_world world, double time, float dt,
                                 const ages_water_floater_state* states, uint32_t count)
{
    if (!ctx || count > AGES_WATER_MAX_FLOATERS || (count && !states) || !finite(time) || !finite(dt) ||
        !(dt > 0.0f && dt <= 1.0f))
        return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    if (!w->states.resize(count) || !w->items.resize(count)) return AGES_ERR_OUT_OF_MEMORY;

    if (++w->step_stamp == 0) w->step_stamp = 1;
    uint32_t debug_count = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!state_ok(states[i])) return AGES_ERR_INVALID_ARG;
        Floater* f = find_floater(*w, states[i].floater);
        if (!f) return AGES_ERR_INVALID_HANDLE;
        if (f->stamp == w->step_stamp) return AGES_ERR_INVALID_ARG; // listed twice
        f->stamp = w->step_stamp;
        w->states[i] = states[i];
        StepItem& item = w->items[i];
        item.floater = HandlePool::index(states[i].floater.id);
        item.debug_offset = debug_count;
        item.in_water = 0;
        item.ran = 0;
        debug_count += f->pontoons.size();
    }
    w->debug_next.clear();
    if (!w->debug_next.resize(debug_count)) return AGES_ERR_OUT_OF_MEMORY;
    w->time = time;
    w->dt = dt;
    w->stepping = 1;
    return AGES_OK;
}

ages_result AGES_CALL step_range(ages_plugin_ctx* ctx, ages_water_world world, uint32_t first, uint32_t count,
                                 ages_water_floater_result* results)
{
    if (!ctx || (count && !results)) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!w->stepping) return AGES_ERR_STATE;
    if (first > w->states.size() || count > w->states.size() - first) return AGES_ERR_INVALID_ARG;

    const Frame& frame = ctx->frame;
    const SampleContext sample_context = {ctx, w};
    const Sampler sampler = {&sample_context, sample_world};
    const HullLookup hulls = {ctx, find_hull};
    const float u = frame.units_per_meter;
    ShapeWater props;
    props.density = w->desc.water_density_kg_m3 / (u * u * u);
    props.drag = w->desc.water_drag;
    props.lift = w->desc.water_lift;
    props.gravity = w->desc.gravity;
    props.max_subdivisions = w->desc.max_subdivisions;
    props.min_subdivision_volume = w->desc.min_subdivision_volume_m3 * u * u * u;

    for (uint32_t i = first; i < first + count; ++i) {
        StepItem& item = w->items[i];
        const Floater& f = *w->floater_data[item.floater];
        ages_water_floater_state state = w->states[i];

        FloaterView view = {};
        view.pontoons = f.pontoons.data();
        view.pontoon_count = f.pontoons.size();
        view.shapes = f.shapes.data();
        view.shape_count = f.shapes.size();
        view.params = &f.desc.buoyancy;
        view.previous_in_water = f.in_water;

        ages_water_floater_result out = {};
        if (f.desc.mode == AGES_WATER_FLOATER_PONTOONS) {
            const uint32_t all = full_mask(f.pontoons.size());
            state.pontoon_mask = state.pontoon_mask ? state.pontoon_mask & all : all;
            const ages_quat q = dmath::quat_normalize(state.rotation);
            const ages_vec3 local_com =
                dmath::quat_rotate(dmath::quat_conjugate(q), dmath::sub(state.center_of_mass, state.position));
            float weights[AGES_WATER_MAX_PONTOONS] = {};
            pontoon_weights(frame, f.pontoons.data(), f.pontoons.size(), state.pontoon_mask, local_com,
                            f.desc.buoyancy.flags, weights);
            view.pontoon_weights = weights;
            ages_water_debug_pontoon* debug =
                f.pontoons.size() ? w->debug_next.data() + item.debug_offset : nullptr;
            for (uint32_t k = 0; k < f.pontoons.size(); ++k) {
                debug[k] = ages_water_debug_pontoon();
                debug[k].floater = state.floater;
                debug[k].pontoon = k;
            }
            float_pontoons(frame, view, state, w->time, w->dt, sampler, out, debug);
        } else {
            float_shapes(frame, view, state, w->time, w->dt, props, hulls, sampler, out);
        }
        out.floater = state.floater;
        out.entered_mask = out.in_water_mask & ~f.in_water;
        out.exited_mask = f.in_water & ~out.in_water_mask;
        item.in_water = out.in_water_mask;
        item.ran = 1;
        results[i] = out;
    }
    return AGES_OK;
}

ages_result AGES_CALL step_end(ages_plugin_ctx* ctx, ages_water_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!w->stepping) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < w->items.size(); ++i)
        if (w->items[i].ran) w->floater_data[w->items[i].floater]->in_water = w->items[i].in_water;
    w->debug_last.swap(w->debug_next);
    w->stepping = 0;
    return AGES_OK;
}

ages_result AGES_CALL debug_snapshot(ages_plugin_ctx* ctx, ages_water_world world, ages_water_debug_pontoon* out,
                                     uint32_t capacity, uint32_t* count)
{
    if (!ctx || !count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *count = w->debug_last.size();
    if (capacity < w->debug_last.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    if (w->debug_last.size()) memcpy(out, w->debug_last.data(), w->debug_last.size() * sizeof(*out));
    return AGES_OK;
}

} // namespace water
} // namespace ages
