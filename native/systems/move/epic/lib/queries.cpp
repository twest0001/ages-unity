// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/{AsyncMovementUtils,FloorQueryUtils}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Collision queries: the original's component moves, expressed as host queries.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

void init_hit(Hit& hit, const Vec3& start, const Vec3& end)
{
    memset(static_cast<void*>(&hit), 0, sizeof(hit));
    hit.time = 1.0f;
    hit.trace_start = start;
    hit.trace_end = end;
}

ages_move_hit to_abi_hit(const Hit& hit)
{
    ages_move_hit out;
    memset(&out, 0, sizeof(out));
    out.flags = hit.flags;
    out.time = hit.time;
    out.distance = hit.time * (hit.trace_end - hit.trace_start).size();
    out.location = hit.location;
    out.normal = hit.normal;
    out.impact_point = hit.impact_point;
    out.impact_normal = hit.impact_normal;
    out.penetration_depth = hit.penetration_depth;
    out.walkable_slope_cos = hit.walkable_slope_cos;
    out.surface = hit.surface;
    out.body = hit.body;
    return out;
}

static Hit from_abi_hit(const ages_move_hit& in, const Vec3& start, const Vec3& end)
{
    Hit hit;
    init_hit(hit, start, end);
    hit.flags = in.flags;
    hit.time = clamp(in.time, 0.0f, 1.0f);
    hit.penetration_depth = in.penetration_depth;
    hit.walkable_slope_cos = in.walkable_slope_cos;
    hit.surface = in.surface;
    hit.body = in.body;
    hit.location = in.location;
    hit.normal = in.normal;
    hit.impact_point = in.impact_point;
    hit.impact_normal = in.impact_normal;
    return hit;
}

static ages_move_query make_query(int32_t kind, const Vec3& start, const Vec3& end, const Quat& rotation)
{
    ages_move_query q;
    memset(&q, 0, sizeof(q));
    q.kind = kind;
    q.start = start;
    q.end = end;
    q.rotation = rotation;
    return q;
}

// The sweep reports the exact contact; stop a little short of it.
static void pull_back(const Ctx& ctx, Hit& hit)
{
    const float dist = (hit.trace_end - hit.trace_start).size();
    if (dist <= kSmallNumber) return;
    const float lo = ctx.cm(0.1f) / dist;
    const float hi = ctx.cm(1.0f) / dist;
    const float x = 0.1f;
    const float back = (x < lo ? lo : (x < hi ? x : hi)) + 0.001f;
    hit.time = clamp(hit.time - back, 0.0f, 1.0f);
}

bool test_move(Ctx& ctx, const Shape& shape, const Vec3& start, const Vec3& target, const Quat& rotation, bool never_ignore,
               uint64_t ignore_body, Hit& out)
{
    const Vec3 delta = ctx.constrain_direction(target - start);
    const Vec3 end = start + delta;
    const float min_dist = ctx.cm(4.0f * kKindaSmallNumber);
    if (delta.size_squared() <= square(min_dist)) {
        init_hit(out, start, end);
        return true;
    }
    ages_move_query q = make_query(AGES_MOVE_QUERY_SWEEP_CAPSULE, start, end, rotation);
    q.radius = shape.radius;
    q.half_height = shape.half_height;
    const ages_move_query_result result = ctx.queries.query(q);
    const uint32_t count = result.hit_count < AGES_MOVE_MAX_HITS ? result.hit_count : AGES_MOVE_MAX_HITS;

    const Vec3 dir = delta.safe_normal();
    int32_t chosen = -1;
    int32_t ignored = -1;
    float best_dot = 0.0f;
    float ignored_dot = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_move_hit& h = result.hits[i];
        if ((h.flags & AGES_MOVE_HIT_BLOCKING) == 0u) continue;
        if (ignore_body != 0u && h.body == ignore_body) continue;
        const bool penetrating = (h.flags & AGES_MOVE_HIT_START_PENETRATING) != 0u;
        const float dot = Vec3(h.impact_normal).dot(delta);
        // Moving out of something we already overlap is allowed.
        if (penetrating && !never_ignore && Vec3(h.impact_normal).dot(dir) > 0.0f) {
            if (ignored < 0 || dot < ignored_dot) {
                ignored = int32_t(i);
                ignored_dot = dot;
            }
            continue;
        }
        if (penetrating) {
            if (chosen < 0 || dot < best_dot) {
                chosen = int32_t(i);
                best_dot = dot;
            }
        } else if (chosen < 0) {
            chosen = int32_t(i);
            break;
        }
    }
    // More hits than the result holds, and none of these blocks: do not assume
    // the way is free.
    if (chosen < 0 && (result.flags & AGES_MOVE_RESULT_TRUNCATED) != 0u) chosen = ignored;

    if (chosen < 0) {
        init_hit(out, start, end);
        return true;
    }
    out = from_abi_hit(result.hits[chosen], start, end);
    pull_back(ctx, out);
    return out.time > 0.0f;
}

bool sweep_first(Ctx& ctx, int32_t kind, const Vec3& start, const Vec3& end, const Quat& rotation, const Shape& shape,
                 const Vec3& box_half, Hit& out)
{
    ages_move_query q = make_query(kind, start, end, rotation);
    if (kind == AGES_MOVE_QUERY_SWEEP_BOX) {
        q.box_half = box_half;
    } else {
        q.radius = shape.radius;
        q.half_height = shape.half_height;
    }
    const ages_move_query_result result = ctx.queries.query(q);
    const uint32_t count = result.hit_count < AGES_MOVE_MAX_HITS ? result.hit_count : AGES_MOVE_MAX_HITS;
    for (uint32_t i = 0; i < count; ++i) {
        if ((result.hits[i].flags & AGES_MOVE_HIT_BLOCKING) == 0u) continue;
        out = from_abi_hit(result.hits[i], start, end);
        return true;
    }
    init_hit(out, start, end);
    return false;
}

bool line_trace(Ctx& ctx, const Vec3& start, const Vec3& end, Hit& out)
{
    const ages_move_query q = make_query(AGES_MOVE_QUERY_LINE, start, end, Quat::identity());
    const ages_move_query_result result = ctx.queries.query(q);
    if (result.hit_count > 0u && (result.hits[0].flags & AGES_MOVE_HIT_BLOCKING) != 0u) {
        out = from_abi_hit(result.hits[0], start, end);
        return true;
    }
    init_hit(out, start, end);
    return false;
}

bool overlap_blocked(Ctx& ctx, const Vec3& position, const Quat& rotation, const Shape& shape, uint32_t flags)
{
    ages_move_query q = make_query(AGES_MOVE_QUERY_OVERLAP, position, position, rotation);
    q.radius = shape.radius;
    q.half_height = shape.half_height;
    q.flags = flags;
    return (ctx.queries.query(q).flags & AGES_MOVE_RESULT_OVERLAP_BLOCKED) != 0u;
}

void emit_impact(Ctx& ctx, const Hit& hit, const Vec3& attempted)
{
    // A few per tick: the sink also carries mode and move events.
    if (ctx.events.count >= AGES_MOVE_MAX_EVENTS_PER_TICK / 2u) return;
    const ages_move_hit abi = to_abi_hit(hit);
    ctx.events.emit(AGES_MOVE_EVENT_IMPACT, 0, 0, attempted, Vec3(), &abi);
}

}  // namespace sim
}  // namespace move
}  // namespace ages
