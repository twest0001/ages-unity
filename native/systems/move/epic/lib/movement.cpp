// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/{MovementUtils,AsyncMovementUtils}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Velocity and orientation maths, depenetrating moves, wall sliding.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

static bool exceeding(const Vec3& velocity, float max_speed)
{
    return velocity.size_squared() > square(max_speed) * 1.01f;
}

Vec3 compute_velocity(const VelocityParams& p)
{
    Vec3 acceleration;
    Vec3 velocity = p.initial_velocity;
    float desired = 0.0f;

    if (p.input_type == AGES_MOVE_INPUT_VELOCITY) {
        const float requested = min(p.max_speed, p.move_input.size());
        const Vec3 dir = p.move_input.safe_normal();
        desired = requested;
        const Vec3 move_velocity = dir * desired;
        if (p.use_acceleration_for_velocity_move && p.initial_velocity.size() < requested * 1.01f) {
            velocity = velocity - (velocity - dir * requested) * min(p.dt * p.friction, 1.0f);
            acceleration = ((move_velocity - velocity) / p.dt).clamped_to_max_size(p.acceleration);
        } else {
            velocity = move_velocity;
        }
    } else if (p.input_type == AGES_MOVE_INPUT_DIRECTIONAL) {
        const Vec3 control = p.direction_intent.clamped_to_max_size(1.0f);
        const float analog = control.size_squared() > 0.0f ? control.size() : 0.0f;
        desired = p.max_speed * analog;
        if (velocity.size_squared() > 0.0f) {
            if (!p.direction_intent.is_nearly_zero() && analog > 0.0f) {
                const Vec3 along = p.direction_intent *
                    (velocity.dot(p.direction_intent) / p.direction_intent.size_squared());
                if (!exceeding(along, desired)) {
                    const float scale = clamp(p.dt * p.turning_boost, 0.0f, 1.0f);
                    // 5.9 blends towards the un-normalised input, which also shortens
                    // the velocity; AGES can blend towards its direction only.
                    const Vec3 toward = p.analog_speed_proportional ? control.safe_normal() : control;
                    velocity = velocity + (toward * velocity.size() - velocity) * min(scale * p.friction, 1.0f);
                }
            }
            if (exceeding(velocity, desired)) {
                const Vec3 old = velocity;
                const float size = max(velocity.size() - abs(p.friction * velocity.size() + p.deceleration) * p.dt, 0.0f);
                velocity = velocity.safe_normal() * size;
                if (velocity.size_squared() < square(desired)) velocity = old.safe_normal() * desired;
            }
        }
        acceleration = control * abs(p.acceleration);
    } else {
        return Vec3();
    }

    const float new_max = exceeding(velocity, desired) ? velocity.size() : desired;
    velocity += acceleration * p.dt;
    return velocity.clamped_to_max_size(new_max);
}

Vec3 direction_intent(const Vec3& move_input, int32_t input_type, float max_speed)
{
    if (input_type == AGES_MOVE_INPUT_DIRECTIONAL) return move_input;
    if (input_type == AGES_MOVE_INPUT_VELOCITY && max_speed > kSmallNumber)
        return move_input.safe_normal() * clamp(move_input.size() / max_speed, 0.0f, 1.0f);
    return Vec3();
}

Vec3 compute_angular_velocity(const Quat& from, const Quat& to, float dt, float turning_rate)
{
    if (dt <= kSmallNumber) return Vec3();
    Vec3 w = (from.inverse() * to).normalized().to_rotation_vector() / dt;
    if (turning_rate >= 0.0f) w = w.clamped_to_max_size(turning_rate);
    return w;
}

Quat apply_angular_velocity(const Quat& from, const Vec3& w, float dt)
{
    if (w.is_zero()) return from;
    return (from * Quat::from_rotation_vector(w * dt)).normalized();
}

bool rotations_differ(const Quat& a, const Quat& b)
{
    // About 1e-4 degrees.
    return (a.inverse() * b).to_rotation_vector().size() > 2.0e-6f;
}

Quat slerp(const Quat& a, const Quat& b, float t)
{
    float c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;  // AGES-AXIS-OK: quaternion dot
    const float sign = c < 0.0f ? -1.0f : 1.0f;
    c *= sign;
    float scale_a = 1.0f - t;
    float scale_b = t;
    if (c < 0.9999f) {
        const float angle = sim::acos(c);
        const float inv = 1.0f / sim::sin(angle);
        scale_a = sim::sin((1.0f - t) * angle) * inv;
        scale_b = sim::sin(t * angle) * inv;
    }
    scale_b *= sign;
    return Quat(a.x * scale_a + b.x * scale_b, a.y * scale_a + b.y * scale_b,  // AGES-AXIS-OK: quaternion components
                a.z * scale_a + b.z * scale_b, a.w * scale_a + b.w * scale_b)  // AGES-AXIS-OK: quaternion components
        .normalized();
}

// A move that leaves the overlap reported by `hit`.
static Vec3 penetration_adjustment(const Ctx& ctx, const Hit& hit)
{
    if (!hit.start_penetrating()) return Vec3();
    const float pull_back = ctx.cm(0.125f);
    const float depth = hit.penetration_depth > 0.0f ? hit.penetration_depth : pull_back;
    return ctx.constrain_direction(hit.normal * (depth + pull_back));
}

static bool find_depenetration(Ctx& ctx, const Shape& shape, const Vec3& start, const Quat& rotation, const Hit& hit, Vec3& out)
{
    const Vec3 adjustment = penetration_adjustment(ctx, hit);
    if (adjustment.is_zero()) return false;

    const float inflate = ctx.cm(0.1f);
    const Shape inflated = {shape.radius + inflate, shape.half_height + inflate};
    if (!overlap_blocked(ctx, hit.trace_start + adjustment, rotation, inflated, AGES_MOVE_QF_INFLATE)) {
        out = adjustment;
        return true;
    }

    // Try sweeping out of it instead.
    Hit sweep;
    bool moved = test_move(ctx, shape, start, start + adjustment, rotation, false, 0u, sweep);
    if (!moved && sweep.start_penetrating()) {
        // Pushed into a second surface: combine both ways out.
        const Vec3 second = penetration_adjustment(ctx, sweep);
        const Vec3 combined = adjustment + second;
        if (second != adjustment && !combined.is_zero())
            moved = test_move(ctx, shape, start, start + combined, rotation, false, 0u, sweep);
    }
    if (!moved) {
        // Along the adjustment plus the move that was attempted.
        const Vec3 attempted = ctx.constrain_direction(hit.trace_end - hit.trace_start);
        if (!attempted.is_zero())
            moved = test_move(ctx, shape, start, start + adjustment + attempted, rotation, false, 0u, sweep);
    }
    if (!moved) return false;
    out = location_at(sweep, sweep.time) - start;
    return true;
}

bool test_depenetrating_move(Ctx& ctx, const Shape& shape, const Vec3& start, const Vec3& target, const Quat& rotation,
                             Hit& hit, MoveRecord& record)
{
    Vec3 resolved = start;
    bool moved = test_move(ctx, shape, start, target, rotation, true, 0u, hit);
    Vec3 current = location_at(hit, hit.time);

    if (hit.start_penetrating()) {
        Vec3 adjustment;
        const Hit penetrating = hit;
        if (find_depenetration(ctx, shape, start, rotation, penetrating, adjustment)) {
            resolved = start + adjustment;
            current = resolved;
            record.append(adjustment, false);
            moved = test_move(ctx, shape, resolved, target, rotation, false, 0u, hit) || moved;
            if (moved) current = location_at(hit, hit.time);
        }
    }
    if (moved) record.append(current - resolved, true);
    return moved;
}

Vec3 compute_slide_delta(const Ctx& ctx, const Vec3& delta, float pct, const Vec3& normal)
{
    return plane_project(delta, ctx.constrain_normal(normal)) * pct;
}

Vec3 two_wall_adjust(const Ctx& ctx, const Vec3& delta, const Hit& hit, const Vec3& old_normal)
{
    Vec3 out = delta;
    const Vec3 hit_normal = hit.normal;
    if (old_normal.dot(hit_normal) <= 0.0f) {
        // A corner of 90 degrees or less: move along the crease.
        const Vec3 desired = delta;
        const Vec3 dir = hit_normal.cross(old_normal).safe_normal();
        out = dir * (delta.dot(dir) * (1.0f - hit.time));
        if (desired.dot(out) < 0.0f) out = -out;
    } else {
        const Vec3 desired = delta;
        out = compute_slide_delta(ctx, delta, 1.0f - hit.time, hit_normal);
        if (out.dot(desired) <= 0.0f)
            out = Vec3();
        else if (abs(hit_normal.dot(old_normal) - 1.0f) < kKindaSmallNumber)
            out += hit_normal * ctx.cm(0.01f);  // same wall again: nudge off it
    }
    return out;
}

float test_sliding_move(Ctx& ctx, const Shape& shape, const Vec3& delta, const Vec3& location_at_hit, const Quat& rotation,
                        Hit& hit, MoveRecord& record)
{
    if (!hit.blocking()) return 0.0f;
    const float pct = 1.0f - hit.time;
    const Vec3 normal = hit.normal;
    Vec3 slide = compute_slide_delta(ctx, delta, pct, normal);
    float used = 0.0f;
    if (slide.dot(delta) > 0.0f) {
        test_depenetrating_move(ctx, shape, location_at_hit, location_at_hit + slide, rotation, hit, record);
        used = hit.time;
        if (hit.valid_blocking()) {
            emit_impact(ctx, hit, slide);
            slide = two_wall_adjust(ctx, slide, hit, normal);
            if (!slide.is_nearly_zero(ctx.cm(kSmallMoveCm)) && slide.dot(delta) > 0.0f) {
                const Vec3 from = location_at(hit, hit.time);
                test_depenetrating_move(ctx, shape, from, from + slide, rotation, hit, record);
                used += hit.time * (1.0f - used);
                if (hit.valid_blocking()) emit_impact(ctx, hit, slide);
            }
        }
    }
    return clamp(used, 0.0f, 1.0f);
}

}  // namespace sim
}  // namespace move
}  // namespace ages
