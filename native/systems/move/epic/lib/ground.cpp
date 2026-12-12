// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/GroundMovementUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Moving on the ground: ramps, sliding along walls, floor distance, step-up.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

static bool can_step_up_on(const Hit& hit)
{
    return hit.valid_blocking() && (hit.flags & AGES_MOVE_HIT_NO_STEP_UP) == 0u;
}

Vec3 deflect_onto_ramp(const Ctx& ctx, const Vec3& delta, const Hit& hit, float max_walk_slope_cos, bool from_line_trace)
{
    const Vec3 floor_normal = hit.impact_normal;
    const float floor_dot = floor_normal.dot(ctx.up);
    if (floor_dot < 1.0f - kKindaSmallNumber && floor_dot > kKindaSmallNumber && hit.normal.dot(ctx.up) > kKindaSmallNumber &&
        is_walkable(ctx, hit, max_walk_slope_cos) && !from_line_trace)
        return constrain_to_plane(delta, floor_normal, true);
    return delta;
}

float test_grounded_slide(Ctx& ctx, const Shape& shape, const Vec3& delta, const Vec3& location_at_hit, const Quat& rotation,
                          Hit& hit, float max_walk_slope_cos, float max_step_height, MoveRecord& record)
{
    if (!hit.blocking()) return 0.0f;
    const Vec3 up = ctx.up;
    const float pct = 1.0f - hit.time;
    Vec3 safe_normal = hit.normal;
    // Do not be pushed up an unwalkable surface.
    if (safe_normal.dot(up) > 0.0f && !is_walkable(ctx, hit, max_walk_slope_cos))
        safe_normal = plane_project(safe_normal, up).safe_normal();

    Vec3 slide = compute_slide_delta(ctx, delta, pct, safe_normal);
    const Vec3 original_slide = slide;
    if (slide.dot(delta) <= 0.0f) return 0.0f;

    test_depenetrating_move(ctx, shape, location_at_hit, location_at_hit + slide, rotation, hit, record);
    const Vec3 in_progress = location_at(hit, hit.time);
    float used = hit.time;
    if (hit.valid_blocking()) {
        emit_impact(ctx, hit, slide);
        slide = two_wall_adjust(ctx, slide, hit, safe_normal);
        const float slide_up = slide.dot(up);
        const float normal_up = hit.normal.dot(up);
        if (slide_up > 0.0f && is_walkable(ctx, hit, max_walk_slope_cos) && normal_up > kKindaSmallNumber) {
            const float left = 1.0f - hit.time;
            slide = (plane_project(original_slide, up) + up * (slide_up / normal_up)) * left;
            if (slide_up > max_step_height) slide *= max_step_height / slide_up;
        } else {
            slide = plane_project(slide, up);
        }
        if (!slide.is_nearly_zero(ctx.cm(kSmallMoveCm)) && slide.dot(delta) > 0.0f) {
            test_depenetrating_move(ctx, shape, in_progress, in_progress + slide, rotation, hit, record);
            used += hit.time * (1.0f - used);
            if (hit.blocking()) emit_impact(ctx, hit, slide);
        }
    }
    return clamp(used, 0.0f, 1.0f);
}

Vec3 adjust_to_floor(Ctx& ctx, const Shape& shape, const Vec3& location, const Quat& rotation, float max_walk_slope_cos,
                     bool push_away_only, FloorResult& floor, MoveRecord& record)
{
    if (floor.walkable == 0u) return location;
    const float min_dist = ctx.cm(kMinFloorDistCm);
    const float max_dist = ctx.cm(kMaxFloorDistCm);
    float old_dist = floor.floor_dist;
    if (floor.line_trace != 0u) {
        if (old_dist < min_dist && floor.line_dist >= min_dist) return location;
        old_dist = floor.line_dist;
    }
    if (old_dist >= min_dist && old_dist <= max_dist) return location;

    const float move = (min_dist + max_dist) * 0.5f - old_dist;
    if (push_away_only && move <= 0.0f) return location;

    const float initial_up = location.dot(ctx.up);
    Hit hit;
    record.lock(false);  // height adjustment is not velocity
    test_depenetrating_move(ctx, shape, location, location + ctx.up * move, rotation, hit, record);
    record.unlock();
    const Vec3 adjusted = location_at(hit, hit.time);
    if (!hit.valid_blocking()) {
        floor.floor_dist += move;
    } else if (move > 0.0f) {
        floor.floor_dist += adjusted.dot(ctx.up) - initial_up;
    } else {
        floor.floor_dist = adjusted.dot(ctx.up) - hit.location.dot(ctx.up);
        if (is_walkable(ctx, hit, max_walk_slope_cos)) {
            floor.blocking = 1u;
            floor.walkable = 1u;
            floor.line_trace = 0u;
            floor.line_dist = 0.0f;
            floor.hit = hit;
        }
    }
    return adjusted;
}

float step_over(Ctx& ctx, const Shape& shape, const FloorParams& floor_settings, float max_step_height, const Vec3& delta,
                const Vec3& location_at_hit, const Quat& rotation, const Hit& move_hit, const FloorResult& floor,
                FloorResult& out_floor, Vec3& out_location, MoveRecord& record)
{
    (void)location_at_hit;
    if (!can_step_up_on(move_hit) || max_step_height <= 0.0f) return 0.0f;
    const Vec3 up = ctx.up;
    const float half_height = shape.half_height;
    const float radius = shape.radius;
    const Vec3 old = location_at(move_hit, move_hit.time);
    const float old_up = old.dot(up);
    // Too high on the capsule: the head would hit it.
    const float impact_up = move_hit.impact_point.dot(up);
    if (impact_up > old_up + (half_height - radius)) return 0.0f;

    float step_up = max_step_height;
    float step_down = max_step_height;
    const float side_dot = move_hit.impact_normal.dot(up);
    float pawn_base = old_up - half_height;
    float floor_point = pawn_base;
    if (floor.walkable != 0u) {
        const float floor_dist = max(0.0f, floor.line_trace != 0u ? floor.line_dist : floor.floor_dist);
        pawn_base -= floor_dist;
        step_up = max(step_up - floor_dist, 0.0f);
        step_down = max_step_height + ctx.cm(kMaxFloorDistCm) * 2.0f;
        const bool vertical_face = !within_edge_tolerance(ctx, move_hit.location, move_hit.impact_point, radius);
        if (floor.line_trace == 0u && !vertical_face)
            floor_point = floor.hit.impact_point.dot(up);
        else
            floor_point -= floor.floor_dist;
    }
    if (impact_up <= pawn_base) return 0.0f;

    MoveRecord steps = record;
    Vec3 location = old;

    Hit up_hit;
    test_move(ctx, shape, location, location + up * step_up, rotation, false, 0u, up_hit);
    if (up_hit.start_penetrating()) return 0.0f;
    const Vec3 up_delta = location_at(up_hit, up_hit.time) - location;
    location += up_delta;
    steps.append(up_delta, false);

    Hit hit;
    test_move(ctx, shape, location, location + delta, rotation, false, 0u, hit);
    float used = 1.0f;
    if (hit.blocking()) {
        if (hit.start_penetrating()) return 0.0f;
        if (up_hit.blocking()) emit_impact(ctx, up_hit, delta);
        emit_impact(ctx, hit, delta);
        const Vec3 forward_delta = location_at(hit, hit.time) - location;
        steps.append(forward_delta, true);
        location += forward_delta;
        const float forward_time = hit.time;
        used = forward_time;
        MoveRecord ignored = steps;
        ignored.lock(false);
        const float slid = test_grounded_slide(ctx, shape, delta, location, rotation, hit, floor_settings.max_walk_slope_cos,
                                               max_step_height, ignored);
        const Vec3 slide_delta = location_at(hit, hit.time) - location;
        steps.append(slide_delta, true);
        location += slide_delta;
        used += slid * (1.0f - used);
        if (forward_time == 0.0f && slid == 0.0f) return 0.0f;
    } else {
        const Vec3 forward_delta = location_at(hit, hit.time) - location;
        steps.append(forward_delta, true);
        location += forward_delta;
    }

    test_move(ctx, shape, location, location - up * step_down, rotation, false, 0u, hit);
    if (hit.start_penetrating()) return 0.0f;
    FloorResult step_floor;
    clear_floor(step_floor);
    if (hit.valid_blocking()) {
        const float rise = hit.impact_point.dot(up) - floor_point;
        if (rise > max_step_height) return 0.0f;
        if (!is_walkable(ctx, hit, floor_settings.max_walk_slope_cos)) {
            if (delta.dot(hit.impact_normal) < 0.0f) return 0.0f;
            if (hit.location.dot(up) > old_up) return 0.0f;
        }
        if (!within_edge_tolerance(ctx, hit.location, hit.impact_point, radius)) return 0.0f;
        if (rise > 0.0f && !can_step_up_on(hit)) return 0.0f;
        // From where the step down ends, as in 5.9, not from where it began.
        find_floor(ctx, floor_settings, shape, location_at(hit, hit.time), step_floor);
        if (hit.location.dot(up) > old_up && step_floor.blocking == 0u && side_dot < 0.08f) return 0.0f;
    }
    const Vec3 down_delta = location_at(hit, hit.time) - location;
    steps.append(down_delta, false);
    location += down_delta;

    out_floor = step_floor;
    out_location = location;
    record = steps;
    return used;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
