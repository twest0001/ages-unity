// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Math/CriticalDamper.cpp and Private,Public/ValueInterpolators/
//             {CriticalDamper,IIR,DoubleIIR,AccelerationDeceleration}ValueInterpolator
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

using ages::camera::absf;
using ages::camera::clampf;
using ages::camera::dexp;

namespace {

constexpr float kStabilization = 0.00001f;      // damper rest threshold
constexpr float kSmall = 1.0e-4f;
constexpr float kMaxSubstep = 1.0f / 120.0f;
constexpr int kMaxSubsteps = 1200;              // a 10 s hitch; beyond that, arrive

// FMath::FInterpTo (Core/Public/Math/UnrealMathUtility.h).
float approach(float current, float target, float dt, float speed)
{
    if (speed <= 0.0f) return target;
    const float distance = target - current;
    if (distance * distance < 1.0e-8f) return target;
    return current + distance * clampf(dt * speed, 0.0f, 1.0f);
}

}  // namespace

void ages_camera_epic_critical_damper(float w0, float* x0, float* v0, float forced_movement, float dt)
{
    if (dt == 0.0f) return;
    if (!(w0 > 0.0f)) {  // disabled: stick to the target
        *x0 = 0.0f;
        *v0 = 0.0f;
        return;
    }
    // Driven, critically damped oscillator: x = (A + B t) e^(-w0 t) + P0 + P1 t.
    const float dv = forced_movement != 0.0f ? forced_movement / dt : 0.0f;
    const float p0 = 2.0f * dv / w0;
    const float p1 = -dv;
    const float e = dexp(-w0 * dt);
    const float a = *x0 - p0;
    const float b = *v0 + w0 * a - p1;
    const float xt = (a + b * dt) * e + p0 + p1 * dt;
    const float vt = (-w0 * a + b - w0 * b * dt) * e + p1;
    *x0 = xt + forced_movement;
    *v0 = vt;
    if (absf(*x0) <= kStabilization && absf(*v0) <= kStabilization) {
        *x0 = 0.0f;
        *v0 = 0.0f;
    }
}

void ages_camera_epic_interp_init(ages_camera_epic_interp* s, int32_t type, float a, float b, float c)
{
    s->type = type;
    s->a = a;
    s->b = b;
    s->c = c;
    s->current = s->target = s->velocity = s->intermediate = 0.0f;
}

// Every caller in this port resets before each run, so the source's fixed-step
// target ramp and leftover rewind never apply and are not carried in the state.
// TODO(camera M3): auto rotate must keep resetting each frame, or add them.
void ages_camera_epic_interp_reset(ages_camera_epic_interp* s, float current, float target)
{
    s->current = current;
    s->target = target;
    if (s->type == AGES_CAMERA_INTERP_DOUBLE_IIR) s->intermediate = current;
    // CRITICAL_DAMPER: velocity (the damper's x') survives; intermediate != 0 once started.
}

float ages_camera_epic_interp_run(ages_camera_epic_interp* s, float dt, uint32_t cut)
{
    if (cut || s->type == AGES_CAMERA_INTERP_NONE) {
        s->current = s->target;
        s->velocity = 0.0f;
        return s->current;
    }
    if (!(dt > 0.0f)) return s->current;

    switch (s->type) {
    case AGES_CAMERA_INTERP_CRITICAL_DAMPER: {
        const float distance = absf(s->target - s->current);
        if (s->intermediate == 0.0f) {
            s->velocity = 0.0f;
            s->intermediate = 1.0f;
        }
        float x = distance;
        // The distance already is the damper's position, so nothing forces it.
        ages_camera_epic_critical_damper(s->a, &x, &s->velocity, 0.0f, dt);
        const float closing = distance - x;
        const float direction = s->target >= s->current ? 1.0f : -1.0f;
        s->current += direction * closing;
        break;
    }
    case AGES_CAMERA_INTERP_IIR:
    case AGES_CAMERA_INTERP_DOUBLE_IIR: {
        float remaining = dt;
        for (int i = 0; remaining > kSmall && i < kMaxSubsteps; ++i) {
            const float step = remaining < kMaxSubstep ? remaining : kMaxSubstep;
            remaining -= step;
            if (s->type == AGES_CAMERA_INTERP_IIR) {
                s->current = approach(s->current, s->target, step, s->a);
            } else {
                s->intermediate = approach(s->intermediate, s->target, step, s->b);
                s->current = approach(s->current, s->intermediate, step, s->a);
            }
        }
        break;
    }
    case AGES_CAMERA_INTERP_ACCEL_DECEL: {
        const float distance = absf(s->target - s->current);
        if (distance > 0.0f) {
            const float braking = ages::dmath::sqrt(2.0f * s->b * distance);
            const float max_speed = s->c < braking ? s->c : braking;
            const float speed = s->velocity + s->a * dt;
            s->velocity = speed < max_speed ? speed : max_speed;
            const float travel = s->velocity * dt;
            if (travel >= distance) {
                s->velocity = 0.0f;
                s->current = s->target;
            } else {
                s->current += (s->target >= s->current ? travel : -travel);
            }
        } else {
            s->velocity = 0.0f;
            s->current = s->target;
        }
        break;
    }
    default:
        s->current = s->target;
        break;
    }
    return s->current;
}
