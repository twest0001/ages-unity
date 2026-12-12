// Copyright (c) Tanner West. SPDX-License-Identifier: MIT

#include "desc.hpp"

#include <stddef.h>
#include <string.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace vehicle {

namespace dm = ages::dmath;

namespace {

constexpr uint32_t kRates = 7;
constexpr uint32_t kMaxCurves = AGES_VEHICLE_MAX_WHEELS + 2 + kRates;

bool finite(float v) { return __builtin_isfinite(v); }
bool finite3(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool non_negative(float v) { return finite(v) && v >= 0.0f; }
bool positive(float v) { return finite(v) && v > 0.0f; }
bool within01(float v) { return v >= 0.0f && v <= 1.0f; }
bool in_range(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v <= hi; }

bool unit(ages_vec3 v) { return finite3(v) && __builtin_fabsf(dm::length_sq(v) - 1.0f) <= 2e-3f; }

bool curve_valid(const ages_vehicle_curve& c)
{
    if (c.count > AGES_VEHICLE_MAX_CURVE_POINTS || (c.count && !c.points)) return false;
    for (uint32_t i = 0; i < c.count; ++i) {
        if (!finite(c.points[i].x) || !finite(c.points[i].y)) return false;
        if (i && c.points[i].x < c.points[i - 1].x) return false;
    }
    return true;
}

bool wheel_valid(const ages_vehicle_wheel_desc& w)
{
    const ages_vec3 a = w.suspension_axis;
    const bool zero_axis = a.x == 0.0f && a.y == 0.0f && a.z == 0.0f;
    return finite3(w.position) && finite3(w.suspension_force_offset) && (zero_axis || unit(a)) && positive(w.radius)
           && non_negative(w.width) && positive(w.mass) && non_negative(w.suspension_max_raise)
           && non_negative(w.suspension_max_drop) && non_negative(w.spring_rate) && non_negative(w.spring_preload)
           && non_negative(w.damping_ratio) && within01(w.wheel_load_ratio) && within01(w.rollbar_scaling)
           && w.suspension_smoothing <= 10 && non_negative(w.cornering_stiffness)
           && non_negative(w.friction_multiplier) && non_negative(w.side_slip_modifier)
           && non_negative(w.slip_threshold) && non_negative(w.skid_threshold)
           && __builtin_fabsf(w.max_steer_angle) <= 180.0f
           && non_negative(w.max_brake_torque) && non_negative(w.max_handbrake_torque)
           && non_negative(w.max_wheelspin_rotation) && in_range(w.axle, 0, 2) && in_range(w.sweep_shape, 0, 1)
           && in_range(w.external_torque_combine, 0, 2) && curve_valid(w.lateral_slip_graph);
}

// The limits here and in transmission_valid and aerofoil_valid are at least as
// strict as the simulation's, so a setup is refused before anything is copied.
bool engine_valid(const ages_vehicle_engine_desc& e)
{
    if (!non_negative(e.max_torque) || !positive(e.max_rpm) || !non_negative(e.idle_rpm) || e.idle_rpm > e.max_rpm
        || !non_negative(e.brake_effect) || !positive(e.rev_up_moi) || !non_negative(e.rev_down_rate)
        || !curve_valid(e.torque_curve))
        return false;
    if (e.torque_curve.count == 0) return true; // no engine
    float peak = 0.0f;
    for (uint32_t i = 0; i < e.torque_curve.count; ++i)
        peak = e.torque_curve.points[i].y > peak ? e.torque_curve.points[i].y : peak;
    return peak > 0.0f && e.max_rpm >= 1.0f && e.max_rpm <= 65535.0f;
}

bool transmission_valid(const ages_vehicle_transmission_desc& t)
{
    if (!in_range(t.type, 0, 1)) return false;
    if (t.forward_gear_count < 1 || t.forward_gear_count > AGES_VEHICLE_MAX_FORWARD_GEARS) return false;
    if (t.reverse_gear_count > AGES_VEHICLE_MAX_REVERSE_GEARS) return false;
    for (uint32_t i = 0; i < AGES_VEHICLE_MAX_FORWARD_GEARS; ++i)
        if (i < t.forward_gear_count ? !positive(t.forward_ratios[i]) : !finite(t.forward_ratios[i])) return false;
    for (uint32_t i = 0; i < AGES_VEHICLE_MAX_REVERSE_GEARS; ++i)
        if (i < t.reverse_gear_count ? !positive(t.reverse_ratios[i]) : !finite(t.reverse_ratios[i])) return false;
    return positive(t.final_drive_ratio) && non_negative(t.change_up_rpm) && t.change_up_rpm <= 1.0e6f
           && non_negative(t.change_down_rpm) && t.change_down_rpm <= 1.0e6f
           && non_negative(t.gear_change_time) && within01(t.efficiency);
}

bool steering_valid(const ages_vehicle_steering_desc& s)
{
    return in_range(s.type, 0, 2) && within01(s.angle_ratio) && curve_valid(s.speed_curve);
}

bool aerofoil_valid(const ages_vehicle_aerofoil_desc& a)
{
    return finite3(a.offset) && non_negative(a.area) && unit(a.up_axis) && finite(a.camber) && in_range(a.type, 0, 3)
           && finite(a.max_control_angle) && positive(a.stall_angle) && finite(a.lift_multiplier)
           && finite(a.drag_multiplier);
}

bool thruster_valid(const ages_vehicle_thruster_desc& t)
{
    return finite3(t.offset) && finite(t.max_thrust_force) && unit(t.axis) && in_range(t.type, 0, 4)
           && finite(t.max_control_angle);
}

bool arcade_valid(const ages_vehicle_arcade_desc& a)
{
    constexpr size_t kFirst = offsetof(ages_vehicle_arcade_desc, yaw_torque_scaling);
    constexpr size_t kCount = (sizeof(ages_vehicle_arcade_desc) - kFirst) / sizeof(float);
    static_assert(kFirst == 4 && kCount == 19, "arcade desc: flags then 19 floats");
    float v[kCount];
    memcpy(v, reinterpret_cast<const char*>(&a) + kFirst, sizeof v);
    for (size_t i = 0; i < kCount; ++i)
        if (!finite(v[i])) return false;
    return true;
}

const ages_vehicle_input_rate* rate_at(const ages_vehicle_input_desc& in, uint32_t i)
{
    const ages_vehicle_input_rate* const all[kRates]
        = { &in.throttle, &in.brake, &in.steering, &in.handbrake, &in.pitch, &in.roll, &in.yaw };
    return all[i];
}

bool input_valid(const ages_vehicle_input_desc& in)
{
    for (uint32_t i = 0; i < kRates; ++i) {
        const ages_vehicle_input_rate& r = *rate_at(in, i);
        if (!non_negative(r.rise_rate) || !non_negative(r.fall_rate) || !in_range(r.function, 0, 2)
            || !curve_valid(r.custom))
            return false;
    }
    return non_negative(in.idle_brake_input) && non_negative(in.stop_threshold)
           && non_negative(in.wrong_direction_threshold);
}

// Every curve of a desc whose pointers are writable, in a fixed order.
uint32_t curves_of(ages_vehicle_desc& d, ages_vehicle_curve** out)
{
    uint32_t n = 0;
    ages_vehicle_wheel_desc* wheels = const_cast<ages_vehicle_wheel_desc*>(d.wheels);
    for (uint32_t i = 0; i < d.wheel_count; ++i)
        out[n++] = &wheels[i].lateral_slip_graph;
    if (d.engine) out[n++] = &const_cast<ages_vehicle_engine_desc*>(d.engine)->torque_curve;
    if (d.steering) out[n++] = &const_cast<ages_vehicle_steering_desc*>(d.steering)->speed_curve;
    if (d.input) {
        ages_vehicle_input_desc* in = const_cast<ages_vehicle_input_desc*>(d.input);
        for (uint32_t i = 0; i < kRates; ++i)
            out[n++] = &const_cast<ages_vehicle_input_rate*>(rate_at(*in, i))->custom;
    }
    return n;
}

uint64_t pad8(uint64_t n) { return (n + 7u) & ~uint64_t(7); }

// Bytes of the single block desc_copy makes.
uint64_t block_size(const ages_vehicle_desc& d)
{
    uint64_t n = pad8(sizeof(ages_vehicle_desc)) + pad8(uint64_t(d.wheel_count) * sizeof(ages_vehicle_wheel_desc))
                 + pad8(uint64_t(d.aerofoil_count) * sizeof(ages_vehicle_aerofoil_desc))
                 + pad8(uint64_t(d.thruster_count) * sizeof(ages_vehicle_thruster_desc));
    if (d.engine) n += pad8(sizeof(*d.engine));
    if (d.transmission) n += pad8(sizeof(*d.transmission));
    if (d.steering) n += pad8(sizeof(*d.steering));
    if (d.arcade) n += pad8(sizeof(*d.arcade));
    if (d.input) n += pad8(sizeof(*d.input));
    ages_vehicle_desc copy = d;
    ages_vehicle_curve* curves[kMaxCurves];
    const uint32_t count = curves_of(copy, curves);
    for (uint32_t i = 0; i < count; ++i)
        n += pad8(uint64_t(curves[i]->count) * sizeof(ages_vehicle_curve_point));
    return n;
}

template <class T>
const T* place(uint8_t*& at, const T* src, uint32_t n)
{
    if (!src || !n) return nullptr;
    T* dst = reinterpret_cast<T*>(at);
    memcpy(static_cast<void*>(dst), src, size_t(n) * sizeof(T));
    at += pad8(uint64_t(n) * sizeof(T));
    return dst;
}

} // namespace

bool desc_valid(const ages_vehicle_desc& d)
{
    if (d.size < sizeof(ages_vehicle_desc) || d.version != AGES_VEHICLE_DESC_VERSION) return false;
    if (d.wheel_count > AGES_VEHICLE_MAX_WHEELS || d.aerofoil_count > AGES_VEHICLE_MAX_AEROFOILS
        || d.thruster_count > AGES_VEHICLE_MAX_THRUSTERS)
        return false;
    if ((d.wheel_count && !d.wheels) || (d.aerofoil_count && !d.aerofoils) || (d.thruster_count && !d.thrusters))
        return false;
    if (!in_range(d.differential, 0, 3) || !within01(d.front_rear_split) || !non_negative(d.drag_coefficient)
        || !non_negative(d.downforce_coefficient) || !non_negative(d.drag_area) || !non_negative(d.sleep_threshold)
        || !finite(d.sleep_slope_limit))
        return false;
    for (uint32_t i = 0; i < d.wheel_count; ++i)
        if (!wheel_valid(d.wheels[i])) return false;
    for (uint32_t i = 0; i < d.aerofoil_count; ++i)
        if (!aerofoil_valid(d.aerofoils[i])) return false;
    for (uint32_t i = 0; i < d.thruster_count; ++i)
        if (!thruster_valid(d.thrusters[i])) return false;
    return (!d.engine || engine_valid(*d.engine)) && (!d.transmission || transmission_valid(*d.transmission))
           && (!d.steering || steering_valid(*d.steering)) && (!d.arcade || arcade_valid(*d.arcade))
           && (!d.input || input_valid(*d.input));
}

ages_vehicle_desc* desc_copy(const Host& host, const ages_vehicle_desc& d)
{
    const uint64_t size = block_size(d);
    uint8_t* block = static_cast<uint8_t*>(host.alloc_bytes(size, 8, AGES_MEM_STATE));
    if (!block) return nullptr;
    memset(block, 0, static_cast<size_t>(size));
    ages_vehicle_desc* out = reinterpret_cast<ages_vehicle_desc*>(block);
    memcpy(static_cast<void*>(out), &d, sizeof d);
    out->size = sizeof(ages_vehicle_desc);
    out->_pad0 = 0;
    uint8_t* at = block + pad8(sizeof(ages_vehicle_desc));
    out->wheels = place(at, d.wheels, d.wheel_count);
    out->engine = place(at, d.engine, 1);
    out->transmission = place(at, d.transmission, 1);
    out->steering = place(at, d.steering, 1);
    out->aerofoils = place(at, d.aerofoils, d.aerofoil_count);
    out->thrusters = place(at, d.thrusters, d.thruster_count);
    out->arcade = place(at, d.arcade, 1);
    out->input = place(at, d.input, 1);
    ages_vehicle_curve* curves[kMaxCurves];
    const uint32_t count = curves_of(*out, curves);
    for (uint32_t i = 0; i < count; ++i) {
        curves[i]->points = place(at, curves[i]->points, curves[i]->count);
        curves[i]->_pad0 = 0;
    }
    for (uint32_t i = 0; i < out->wheel_count; ++i)
        const_cast<ages_vehicle_wheel_desc*>(out->wheels)[i]._pad0 = 0;
    if (out->input) {
        ages_vehicle_input_desc* in = const_cast<ages_vehicle_input_desc*>(out->input);
        for (uint32_t i = 0; i < kRates; ++i)
            const_cast<ages_vehicle_input_rate*>(rate_at(*in, i))->_pad0 = 0;
    }
    return out;
}

// Blob form: the desc with its pointers cleared, a presence mask, each present
// struct (pointers cleared), then every curve's points in curves_of order. The
// struct layouts are fixed by the ABI (no implicit padding).
namespace {

enum : uint32_t { kHasEngine = 1, kHasTransmission = 2, kHasSteering = 4, kHasArcade = 8, kHasInput = 16 };

template <class T>
bool write_array(BlobWriter& w, const T* items, uint32_t n)
{
    return n == 0 || w.write(items, uint64_t(n) * sizeof(T));
}

} // namespace

bool desc_write(BlobWriter& w, const ages_vehicle_desc& d)
{
    ages_vehicle_desc head = d;
    head.wheels = nullptr;
    head.engine = nullptr;
    head.transmission = nullptr;
    head.steering = nullptr;
    head.aerofoils = nullptr;
    head.thrusters = nullptr;
    head.arcade = nullptr;
    head.input = nullptr;
    const uint32_t mask = (d.engine ? kHasEngine : 0u) | (d.transmission ? kHasTransmission : 0u)
                          | (d.steering ? kHasSteering : 0u) | (d.arcade ? kHasArcade : 0u)
                          | (d.input ? kHasInput : 0u);
    w.put(head);
    w.put(mask);
    for (uint32_t i = 0; i < d.wheel_count; ++i) {
        ages_vehicle_wheel_desc wheel = d.wheels[i];
        wheel.lateral_slip_graph.points = nullptr;
        w.put(wheel);
    }
    if (d.engine) {
        ages_vehicle_engine_desc engine = *d.engine;
        engine.torque_curve.points = nullptr;
        w.put(engine);
    }
    if (d.transmission) w.put(*d.transmission);
    if (d.steering) {
        ages_vehicle_steering_desc steering = *d.steering;
        steering.speed_curve.points = nullptr;
        w.put(steering);
    }
    write_array(w, d.aerofoils, d.aerofoil_count);
    write_array(w, d.thrusters, d.thruster_count);
    if (d.arcade) w.put(*d.arcade);
    if (d.input) {
        ages_vehicle_input_desc input = *d.input;
        for (uint32_t i = 0; i < kRates; ++i)
            const_cast<ages_vehicle_input_rate*>(rate_at(input, i))->custom.points = nullptr;
        w.put(input);
    }
    ages_vehicle_desc copy = d;
    ages_vehicle_curve* curves[kMaxCurves];
    const uint32_t count = curves_of(copy, curves);
    for (uint32_t i = 0; i < count; ++i)
        write_array(w, curves[i]->points, curves[i]->count);
    return w.ok();
}

#define GET(v)                                    \
    do {                                          \
        if (r.get(&(v)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

ages_result desc_read(BlobReader& r, const Host& host, ages_vehicle_desc** out)
{
    *out = nullptr;
    struct Storage {
        ages_vehicle_desc desc;
        ages_vehicle_wheel_desc wheels[AGES_VEHICLE_MAX_WHEELS];
        ages_vehicle_engine_desc engine;
        ages_vehicle_transmission_desc transmission;
        ages_vehicle_steering_desc steering;
        ages_vehicle_aerofoil_desc aerofoils[AGES_VEHICLE_MAX_AEROFOILS];
        ages_vehicle_thruster_desc thrusters[AGES_VEHICLE_MAX_THRUSTERS];
        ages_vehicle_arcade_desc arcade;
        ages_vehicle_input_desc input;
        ages_vehicle_curve_point points[kMaxCurves][AGES_VEHICLE_MAX_CURVE_POINTS];
    };
    struct Scratch { // freed on every return
        const Host& host;
        Storage* s;
        ~Scratch() { host.free(s); }
    } scratch{ host, host.alloc<Storage>(1, AGES_MEM_TEMP) };
    Storage* s = scratch.s;
    if (!s) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(s), 0, sizeof *s);

    uint32_t mask;
    GET(s->desc);
    GET(mask);
    ages_vehicle_desc& d = s->desc;
    if (mask > 31 || d.wheel_count > AGES_VEHICLE_MAX_WHEELS || d.aerofoil_count > AGES_VEHICLE_MAX_AEROFOILS
        || d.thruster_count > AGES_VEHICLE_MAX_THRUSTERS)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < d.wheel_count; ++i)
        GET(s->wheels[i]);
    if (mask & kHasEngine) GET(s->engine);
    if (mask & kHasTransmission) GET(s->transmission);
    if (mask & kHasSteering) GET(s->steering);
    for (uint32_t i = 0; i < d.aerofoil_count; ++i)
        GET(s->aerofoils[i]);
    for (uint32_t i = 0; i < d.thruster_count; ++i)
        GET(s->thrusters[i]);
    if (mask & kHasArcade) GET(s->arcade);
    if (mask & kHasInput) GET(s->input);
    d.wheels = d.wheel_count ? s->wheels : nullptr;
    d.engine = (mask & kHasEngine) ? &s->engine : nullptr;
    d.transmission = (mask & kHasTransmission) ? &s->transmission : nullptr;
    d.steering = (mask & kHasSteering) ? &s->steering : nullptr;
    d.aerofoils = d.aerofoil_count ? s->aerofoils : nullptr;
    d.thrusters = d.thruster_count ? s->thrusters : nullptr;
    d.arcade = (mask & kHasArcade) ? &s->arcade : nullptr;
    d.input = (mask & kHasInput) ? &s->input : nullptr;
    ages_vehicle_curve* curves[kMaxCurves];
    const uint32_t count = curves_of(d, curves);
    for (uint32_t i = 0; i < count; ++i) {
        if (curves[i]->count > AGES_VEHICLE_MAX_CURVE_POINTS) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t p = 0; p < curves[i]->count; ++p)
            GET(s->points[i][p]);
        curves[i]->points = curves[i]->count ? s->points[i] : nullptr;
    }
    if (!desc_valid(d)) return AGES_ERR_CORRUPT_DATA;
    *out = desc_copy(host, d);
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

#undef GET

} // namespace vehicle
} // namespace ages
