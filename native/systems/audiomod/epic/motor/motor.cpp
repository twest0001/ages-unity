// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Private/AudioMotorModelComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ThrottleStateMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/BoostMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ReverseMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ResistanceMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RpmCurveMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RevLimiterMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/MotorPhysicsSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/VelocitySyncMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Public/AudioMotorSimTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Components are PODs with a kind and parameters instead of UObjects; they run in sort order over a copy of the input.
//  - Delegates become event bits of the output.
//  - The ABI passes speeds in m/s. The RPM curve component compares km/h, so it converts; the others keep m/s (their thresholds are authored in m/s).
//  - Divisions by a zero boost time or an empty gear list are guarded instead of asserted.
#include "epic/motor/motor.hpp"

#include <math.h>

#include "src/am_internal.hpp"

namespace ages {
namespace am {
namespace {

constexpr float kKmhPerMps = 3.6f;
constexpr uint32_t kPrevAccelerating = 1u;
constexpr uint32_t kPrevIdling = 2u;
constexpr uint32_t kLimiterActive = 1u;

/* The input context a component may change for the ones after it. */
struct Context {
    float dt, speed, forward_speed, side_speed, up_speed, throttle, brake, surface_friction, motor_friction, boost;
    bool driving, grounded, can_shift, clutch;
};

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float maxf(float a, float b) { return a > b ? a : b; }

float interp_to(float current, float target, float dt, float speed)
{
    if (!(speed > 0.0f)) return target;
    const float distance = target - current;
    if (distance * distance < 1.e-8f) return target;
    return current + distance * clamp01(dt * speed);
}

float curve(const MotorModel& m, uint32_t first, uint32_t count, float x) { return curve_eval(m.keys + first, count, x); }

void throttle_state(const ages_am_motor_component& c, Context& in, MotorComponentState& s, ages_am_motor_output& out)
{
    const bool idling = in.throttle == 0.0f;
    const bool accelerating = !idling && !(in.throttle < 0.0f);
    if (in.throttle >= 1.0f) {
        s.a += in.dt;
    } else if (s.a > 0.0f) {
        if (in.throttle <= 0.0f && s.a > c.p[AGES_AM_P_THROTTLE_BLOWOFF_MIN_TIME]) {
            out.events |= AGES_AM_EVENT_BLOWOFF;
            out.blowoff_time = s.a;
            s.a = 0.0f;
        }
        s.a = maxf(s.a - in.dt, 0.0f);
    }
    if (!(s.flags & kPrevAccelerating) && accelerating)
        out.events |= AGES_AM_EVENT_THROTTLE_ENGAGED;
    else if (!(s.flags & kPrevIdling) && idling)
        out.events |= AGES_AM_EVENT_THROTTLE_RELEASED;
    s.flags = (accelerating ? kPrevAccelerating : 0u) | (idling ? kPrevIdling : 0u);
}

void boost(const MotorModel& m, const ages_am_motor_component& c, Context& in, MotorRuntime& r, MotorComponentState& s)
{
    if (c.flags & AGES_AM_MF_BOOST_MODIFY_PITCH) {
        const float target = curve(m, c.first_key, c.key_count, in.boost);
        r.pitch = interp_to(r.pitch, target, in.dt, c.p[AGES_AM_P_BOOST_PITCH_INTERP_SPEED]);
    }
    if (in.boost <= 0.0f) {
        s.a = 0.0f;
        return;
    }
    s.a += in.dt;
    float scale = c.p[AGES_AM_P_BOOST_THROTTLE_SCALE];
    if (c.flags & AGES_AM_MF_BOOST_SCALE_BY_STRENGTH) scale *= in.boost;
    const float time = c.p[AGES_AM_P_BOOST_INTERP_TIME];
    const float alpha = time > 0.0f ? (s.a / time < 1.0f ? s.a / time : 1.0f) : 1.0f;
    in.throttle = scale + (1.0f - scale) * powf(alpha, c.p[AGES_AM_P_BOOST_INTERP_EXP]);
}

void resistance(const MotorModel& m, const ages_am_motor_component& c, Context& in)
{
    if (in.clutch || !in.driving || !in.grounded) return;
    if (in.speed > c.p[AGES_AM_P_RESIST_MIN_SPEED] && in.speed > 0.0f) {
        const float side = curve(m, c.first_key, c.key_count, in.side_speed);
        const float up = c.p[AGES_AM_P_RESIST_UP_MAX_FRICTION] * (in.up_speed / in.speed);
        in.surface_friction += up + side;
    }
}

void rpm_curve(const MotorModel& m, const ages_am_motor_component& c, const Context& in, MotorRuntime& r,
               ages_am_motor_output& out)
{
    if (!c.gear_count) return;
    const ages_am_gear* gears = m.gears + c.first_gear;
    const int32_t last = int32_t(c.gear_count) - 1;
    const float speed_kmh = in.speed * kKmhPerMps;
    int32_t desired = r.gear < 0 ? 0 : (r.gear > last ? last : r.gear);
    if (in.can_shift) {
        desired = last;
        for (int32_t g = 0; g <= last; ++g)
            if (speed_kmh < gears[g].speed_top) {
                desired = g;
                break;
            }
    }
    const float ceil = gears[desired].speed_top;
    const float floor = desired > 0 ? gears[desired - 1].speed_top : 0.0f;
    if (desired != r.gear) {
        out.events |= desired > r.gear ? AGES_AM_EVENT_GEAR_UP : AGES_AM_EVENT_GEAR_DOWN;
        r.gear = desired;
    }
    const float span = ceil - floor;
    const float ratio = fabsf(span) <= 1.e-8f ? (speed_kmh >= ceil ? 1.0f : 0.0f) : clamp01((speed_kmh - floor) / span);
    const float target = curve(m, gears[desired].first_key, gears[desired].key_count, ratio);
    r.rpm = interp_to(r.rpm, target, in.dt, c.p[AGES_AM_P_RPM_INTERP_SPEED]);
}

float gear_ratio(const MotorModel& m, const ages_am_motor_component& c, int32_t gear, bool clutched)
{
    if (clutched) return c.p[AGES_AM_P_PHYS_CLUTCHED_GEAR_RATIO];
    const int32_t count = int32_t(c.gear_count);
    if (!(c.flags & AGES_AM_MF_PHYS_INFINITE_GEARS)) gear = gear < 0 ? 0 : (gear > count ? count : gear);
    if (gear < 0) gear = 0;
    const ages_am_gear* gears = m.gears + c.first_gear;
    if (gear < count) return gears[gear].ratio;
    return gears[count - 1].ratio * powf(c.p[AGES_AM_P_PHYS_INFINITE_GEAR_RATIO], float(gear - (count - 1)));
}

void physics(const MotorModel& m, const ages_am_motor_component& c, Context& in, MotorRuntime& r,
             ages_am_motor_output& out)
{
    const float weight = c.p[AGES_AM_P_PHYS_WEIGHT];
    const float engine = c.p[AGES_AM_P_PHYS_ENGINE_GEAR_RATIO];
    if (!(weight > 0.0f) || !(engine > 0.0f) || !c.gear_count) return;
    const int32_t max_gear = int32_t(c.gear_count) - 1;
    const float ratio = gear_ratio(m, c, r.gear, in.clutch);
    const float throttle = fabsf(in.throttle);
    const int32_t previous = r.gear;

    const float clutch_force = in.clutch ? c.p[AGES_AM_P_PHYS_CLUTCHED_FORCE] : 1.0f;
    const float clutch_decel = in.clutch ? maxf(c.p[AGES_AM_P_PHYS_CLUTCHED_DECEL] * (1.0f - throttle), 0.0f) : 1.0f;
    const float torque = c.p[AGES_AM_P_PHYS_ENGINE_TORQUE];
    const float drive = torque * throttle * ratio * clutch_force;
    const float braking = in.brake * c.p[AGES_AM_P_PHYS_BRAKING_POWER];
    const float wind = c.p[AGES_AM_P_PHYS_WIND_PER_KMH] * r.virtual_speed_kmh * r.virtual_speed_kmh;
    const float ground = weight * c.p[AGES_AM_P_PHYS_GROUND_FRICTION] * in.surface_friction;
    const float drag = torque * maxf(in.motor_friction - throttle, 0.0f) * c.p[AGES_AM_P_PHYS_ENGINE_FRICTION] * clutch_decel;
    const float net = drive - braking - wind - ground - drag;

    if (!(ratio > 0.0f)) return;
    float speed = r.rpm * engine / ratio;
    speed += (net / weight) * in.dt;
    speed = maxf(speed, 0.0f);
    r.virtual_speed_kmh = speed;
    float rpm = speed * ratio / engine;

    const float down_rpm = c.p[AGES_AM_P_PHYS_DOWNSHIFT_START_RPM];
    if (in.can_shift && rpm > c.p[AGES_AM_P_PHYS_UPSHIFT_MAX_RPM]) {
        if (r.gear < max_gear || (c.flags & AGES_AM_MF_PHYS_INFINITE_GEARS)) ++r.gear;
        rpm = speed * gear_ratio(m, c, r.gear, in.clutch) / engine;
    } else if (r.gear >= 1 && down_rpm > speed * gear_ratio(m, c, r.gear - 1, in.clutch) / engine) {
        r.gear = (c.flags & AGES_AM_MF_PHYS_DOWNSHIFT_TO_ZERO) ? 0 : r.gear - 1;
        rpm = down_rpm;
    }
    if (r.gear != previous) out.events |= r.gear > previous ? AGES_AM_EVENT_GEAR_UP : AGES_AM_EVENT_GEAR_DOWN;
    r.rpm = interp_to(r.rpm, rpm, in.dt, c.p[AGES_AM_P_PHYS_RPM_INTERP_SPEED]);
}

void set_limiter(MotorComponentState& s, bool active, ages_am_motor_output& out)
{
    if (((s.flags & kLimiterActive) != 0) == active) return;
    s.flags = active ? kLimiterActive : 0u;
    out.events |= active ? AGES_AM_EVENT_LIMITER_ON : AGES_AM_EVENT_LIMITER_OFF;
}

void limit_to_target(const ages_am_motor_component& c, Context& in, const MotorRuntime& r, MotorComponentState& s,
                     float limit, float target, ages_am_motor_output& out)
{
    if (r.rpm >= limit && !(s.flags & kLimiterActive)) {
        s.a = c.p[AGES_AM_P_LIMIT_TIME];
        out.events |= AGES_AM_EVENT_REV_LIMIT;
        set_limiter(s, true, out);
    }
    if (r.rpm <= target) set_limiter(s, false, out);
    if (s.flags & kLimiterActive) in.throttle = 0.0f;
}

void clutch_and_shift_down(const ages_am_motor_component& c, Context& in, MotorRuntime& r)
{
    in.clutch = true;
    if (c.flags & AGES_AM_MF_LIMIT_SHIFT_TO_ZERO) r.gear = 0;
}

/* s.a = time remaining, s.b = time in the air. */
void rev_limiter(const ages_am_motor_component& c, Context& in, MotorRuntime& r, MotorComponentState& s,
                 ages_am_motor_output& out)
{
    const float max_rpm = c.p[AGES_AM_P_LIMIT_MAX_RPM];
    if ((c.flags & AGES_AM_MF_LIMIT_ON_CLUTCH) && in.clutch) {
        if (c.flags & AGES_AM_MF_LIMIT_SHIFT_TO_ZERO) r.gear = 0;
        limit_to_target(c, in, r, s, max_rpm, c.p[AGES_AM_P_LIMIT_CLUTCHED_RECOVER_RPM], out);
        return;
    }
    const bool grounded_driving = in.driving && in.grounded;
    if ((c.flags & AGES_AM_MF_LIMIT_ON_REVERSE) && grounded_driving && in.forward_speed < 0.0f && in.throttle <= 0.0f) {
        const float reverse_max = c.p[AGES_AM_P_LIMIT_REVERSE_MAX_RPM];
        if (c.flags & AGES_AM_MF_LIMIT_HOLD_RPM_IN_REVERSE) {
            if (in.throttle < 0.0f && r.rpm > reverse_max) r.rpm = reverse_max;
        } else {
            limit_to_target(c, in, r, s, reverse_max, c.p[AGES_AM_P_LIMIT_REVERSE_RECOVER_RPM], out);
        }
        return;
    }
    if (grounded_driving && in.side_speed < c.p[AGES_AM_P_LIMIT_SIDE_SPEED]) {
        s.a = 0.0f;
        s.b = 0.0f;
        set_limiter(s, false, out);
        return;
    }
    set_limiter(s, true, out);
    in.can_shift = false;
    if (r.rpm >= max_rpm) {
        s.a = c.p[AGES_AM_P_LIMIT_TIME];
        r.rpm = max_rpm;
        out.events |= AGES_AM_EVENT_REV_LIMIT;
    }
    if (s.a > 0.0f) {
        in.throttle = 0.0f;
        s.a -= in.dt;
        clutch_and_shift_down(c, in, r);
    } else if (!in.driving) {
        in.clutch = true;
    }
    if (in.grounded) {
        s.b = 0.0f;
        return;
    }
    clutch_and_shift_down(c, in, r);
    if (s.a > 0.0f) s.b += in.dt;
    if (s.b >= c.p[AGES_AM_P_LIMIT_AIR_MAX_THROTTLE_TIME]) in.throttle = 0.0f;
}

/* s.a = time without throttle, s.b = interpolation time left. */
void velocity_sync(const MotorModel& m, const ages_am_motor_component& c, const Context& in, MotorRuntime& r,
                   MotorComponentState& s)
{
    if (in.clutch || !in.driving || !in.grounded) return;
    if (fabsf(in.throttle) <= 1.e-8f ||
        (r.gear == 0 && fabsf(in.throttle) < c.p[AGES_AM_P_SYNC_FIRST_GEAR_THROTTLE]))
        s.a += in.dt;
    else
        s.a = 0.0f;
    if (s.a > c.p[AGES_AM_P_SYNC_NO_THROTTLE_TIME]) s.b = c.p[AGES_AM_P_SYNC_INTERP_TIME];
    if (in.speed < c.p[AGES_AM_P_SYNC_SPEED_THRESHOLD] || s.b > 0.0f) {
        const float target = curve(m, c.first_key, c.key_count, in.speed);
        r.rpm = interp_to(r.rpm, target, in.dt, c.p[AGES_AM_P_SYNC_INTERP_SPEED]);
        s.b -= in.dt;
    }
}

float finite_or_zero(float v) { return __builtin_isfinite(v) ? v : 0.0f; }

} // namespace

void motor_state_init(const MotorModel& model, MotorRuntime& runtime, MotorComponentState* states)
{
    runtime = MotorRuntime{0, 0.0f, 0.0f, 1.0f, 1.0f, 0u};
    for (uint32_t i = 0; i < model.component_count; ++i) {
        states[i] = MotorComponentState{0.0f, 0.0f, 0u, 0u};
        if (model.components[i].kind == AGES_AM_MOTOR_THROTTLE_STATE) states[i].flags = kPrevIdling;
    }
}

void motor_step(const MotorModel& model, MotorRuntime& r, MotorComponentState* states,
                const ages_am_motor_input& input, float dt, ages_am_motor_output& out)
{
    Context in = {dt,
                  finite_or_zero(input.speed),
                  finite_or_zero(input.forward_speed),
                  finite_or_zero(input.side_speed),
                  finite_or_zero(input.up_speed),
                  finite_or_zero(input.throttle),
                  finite_or_zero(input.brake),
                  finite_or_zero(input.surface_friction),
                  finite_or_zero(input.motor_friction),
                  finite_or_zero(input.boost),
                  (input.flags & AGES_AM_IN_DRIVING) != 0,
                  (input.flags & AGES_AM_IN_GROUNDED) != 0,
                  (input.flags & AGES_AM_IN_CAN_SHIFT) != 0,
                  (input.flags & AGES_AM_IN_CLUTCH) != 0};
    out = ages_am_motor_output{};
    for (uint32_t i = 0; i < model.component_count; ++i) {
        const ages_am_motor_component& c = model.components[i];
        if (!(c.flags & AGES_AM_MF_ENABLED)) continue;
        MotorComponentState& s = states[i];
        switch (c.kind) {
        case AGES_AM_MOTOR_THROTTLE_STATE: throttle_state(c, in, s, out); break;
        case AGES_AM_MOTOR_BOOST: boost(model, c, in, r, s); break;
        case AGES_AM_MOTOR_REVERSE:
            if (in.forward_speed < 0.0f) in.motor_friction *= c.p[AGES_AM_P_REVERSE_RESISTANCE_MODIFIER];
            break;
        case AGES_AM_MOTOR_RESISTANCE: resistance(model, c, in); break;
        case AGES_AM_MOTOR_RPM_CURVE: rpm_curve(model, c, in, r, out); break;
        case AGES_AM_MOTOR_PHYSICS: physics(model, c, in, r, out); break;
        case AGES_AM_MOTOR_REV_LIMITER: rev_limiter(c, in, r, s, out); break;
        case AGES_AM_MOTOR_VELOCITY_SYNC: velocity_sync(model, c, in, r, s); break;
        default: break;
        }
    }
    out.rpm = r.rpm;
    out.volume = r.volume;
    out.pitch = r.pitch;
    out.virtual_speed_kmh = r.virtual_speed_kmh;
    out.gear = r.gear;
    out.throttle = in.throttle;
}

} // namespace am
} // namespace ages
