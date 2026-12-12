// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/FloorQueryUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Floor finding: downward shape sweeps, a line trace fallback, perching.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

FloorParams floor_params(const ages_move_common_settings& common)
{
    return {common.floor_sweep_distance, common.max_walk_slope_cos, common.use_flat_base_for_floor_checks != 0u,
            common.perch_radius_threshold};
}

void clear_floor(FloorResult& floor)
{
    memset(static_cast<void*>(&floor), 0, sizeof(floor));
    floor.hit.time = 1.0f;
}

bool is_walkable(const Ctx& ctx, const Hit& hit, float max_walk_slope_cos)
{
    if (!hit.valid_blocking()) return false;
    const float up_dot = hit.impact_normal.dot(ctx.up);
    if (up_dot < kKindaSmallNumber) return false;
    const float limit = (hit.flags & AGES_MOVE_HIT_SLOPE_OVERRIDE) != 0u ? hit.walkable_slope_cos : max_walk_slope_cos;
    return up_dot >= limit;
}

bool within_edge_tolerance(const Ctx& ctx, const Vec3& capsule_location, const Vec3& impact, float radius)
{
    const Vec3 side = plane_project(impact - capsule_location, ctx.up);
    const float reject = ctx.cm(kSweepEdgeRejectCm);
    return side.size_squared() < square(max(reject + ctx.cm(kKindaSmallNumber), radius - reject));
}

// One sweep of the floor test: a capsule, or the flat-bottomed box (turned 45
// degrees first, as the original).
static bool floor_sweep(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& start, const Vec3& end, Hit& hit)
{
    const Vec3 away = (start - end).safe_normal();
    const Quat orient = ctx.space.make_frame(ctx.space.forward, away);
    if (!params.use_flat_base)
        return sweep_first(ctx, AGES_MOVE_QUERY_SWEEP_CAPSULE, start, end, orient, shape, Vec3(), hit);

    const float side = max(ctx.cm(0.1f), shape.radius - params.perch_radius_threshold) * 0.707f;
    // box_half is positional: extents along the rotated right, up and forward.
    const Vec3 half(side, shape.half_height, side);  // AGES-AXIS-OK: positional (right, up, forward) box extents
    const Quat turned = (orient * Quat::from_axis_angle(ctx.space.host_up, Units::deg(45.0f))).normalized();
    if (sweep_first(ctx, AGES_MOVE_QUERY_SWEEP_BOX, start, end, turned, shape, half, hit)) return true;
    return sweep_first(ctx, AGES_MOVE_QUERY_SWEEP_BOX, start, end, orient, shape, half, hit);
}

static void set_from_sweep(const Hit& hit, float floor_dist, bool walkable, FloorResult& out)
{
    out.blocking = hit.valid_blocking() ? 1u : 0u;
    out.walkable = walkable ? 1u : 0u;
    out.line_trace = 0u;
    out.floor_dist = floor_dist;
    out.line_dist = 0.0f;
    out.hit = hit;
}

static void compute_floor_dist(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& location,
                               FloorResult& out)
{
    clear_floor(out);
    const float sweep_distance = params.sweep_distance;
    const float radius = shape.radius;
    const float half_height = shape.half_height;
    const float max_penetration = max(ctx.cm(kMaxFloorDistCm), radius);
    const Vec3 down = -ctx.up;

    if (sweep_distance > 0.0f) {
        float shrink = (half_height - radius) * (1.0f - 0.9f);
        float trace = sweep_distance + shrink;
        Hit hit;
        init_hit(hit, location, location);
        bool blocking = floor_sweep(ctx, params, {radius, half_height - shrink}, location, location + down * trace, hit);
        if (blocking) {
            if (hit.start_penetrating() || !within_edge_tolerance(ctx, location, hit.impact_point, radius)) {
                // A smaller shape, to leave the adjacent surface alone.
                const float small = max(0.0f, radius - ctx.cm(kSweepEdgeRejectCm) - ctx.cm(kKindaSmallNumber));
                if (small > ctx.cm(kKindaSmallNumber)) {
                    shrink = (half_height - radius) * (1.0f - 0.1f);
                    trace = sweep_distance + shrink;
                    const float half = max(half_height - shrink, small);
                    floor_sweep(ctx, params, {small, half}, location, location + down * trace, hit);
                }
            }
            const float result = max(-max_penetration, hit.time * trace - shrink);
            set_from_sweep(hit, result, false, out);
            if (hit.valid_blocking() && is_walkable(ctx, hit, params.max_walk_slope_cos) && result <= sweep_distance) {
                out.walkable = 1u;
                return;
            }
        }
    }

    if (out.blocking == 0u && !out.hit.start_penetrating()) {
        out.floor_dist = sweep_distance;
        return;
    }

    // Line trace: the sweep hit something that cannot be stood on.
    if (sweep_distance > 0.0f) {
        const float trace = sweep_distance + half_height;
        Hit line;
        if (line_trace(ctx, location, location + down * trace, line) && line.time > 0.0f) {
            const float result = max(-max_penetration, line.time * trace - half_height);
            out.blocking = 1u;
            if (result <= sweep_distance && is_walkable(ctx, line, params.max_walk_slope_cos)) {
                if (out.hit.blocking()) {
                    // The line's surface, at the sweep's position.
                    const Hit swept = out.hit;
                    out.hit = line;
                    out.hit.time = swept.time;
                    out.hit.impact_point = swept.impact_point;
                    out.hit.location = swept.location;
                    out.hit.trace_start = swept.trace_start;
                    out.hit.trace_end = swept.trace_end;
                    out.line_trace = 1u;
                    out.line_dist = result;
                    out.walkable = 1u;
                }
                return;
            }
        }
    }
    out.walkable = 0u;
}

void find_floor(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& location, FloorResult& out)
{
    compute_floor_dist(ctx, params, shape, location, out);

    // A capsule floor test uses the full radius; check there is floor under the
    // smaller perch radius too.
    if (params.perch_radius_threshold > 0.0f && !params.use_flat_base && out.blocking != 0u && out.line_trace == 0u) {
        const float perch = clamp(shape.radius - params.perch_radius_threshold, ctx.cm(0.1f), shape.radius);
        if (plane_project(out.hit.impact_point - out.hit.location, ctx.up).size_squared() <= square(perch)) return;
        const float distance = max(ctx.cm(kMaxFloorDistCm), params.sweep_distance) + shape.radius;
        const float shrink = max(0.0f, shape.half_height - perch);
        const Vec3 start = out.hit.location;
        const Vec3 end = start - ctx.up * (distance + shrink);
        Hit hit;
        const bool found = sweep_first(ctx, AGES_MOVE_QUERY_SWEEP_CAPSULE, start, end,
                                       ctx.space.make_frame(ctx.space.forward, ctx.up),
                                       {perch, shape.half_height - shrink}, Vec3(), hit);
        if (!found || !hit.valid_blocking() || !is_walkable(ctx, hit, params.max_walk_slope_cos)) out.walkable = 0u;
    }
}

}  // namespace sim
}  // namespace move
}  // namespace ages
