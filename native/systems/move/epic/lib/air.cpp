// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/AirMovementUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// In the air: landing spots and sliding while falling.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

bool is_valid_landing_spot(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& location, const Hit& hit,
                           FloorResult& out_floor)
{
    if (!hit.valid_blocking() || !is_walkable(ctx, hit, params.max_walk_slope_cos)) return false;
    find_floor(ctx, params, shape, location, out_floor);
    return out_floor.walkable != 0u;
}

float test_falling_slide(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& delta,
                         const Vec3& location_at_hit, const Quat& rotation, Hit& hit, FloorResult& landing, MoveRecord& record)
{
    clear_floor(landing);
    if (!hit.blocking()) return 0.0f;
    float used = 0.0f;
    const Vec3 normal = hit.normal;
    Vec3 slide = compute_slide_delta(ctx, delta, 1.0f - hit.time, normal);
    if (slide.dot(delta) > 0.0f) {
        test_depenetrating_move(ctx, shape, location_at_hit, location_at_hit + slide, rotation, hit, record);
        used = hit.time;
        if (hit.valid_blocking()) {
            emit_impact(ctx, hit, slide);
            const Vec3 after = location_at(hit, hit.time);
            if (!is_valid_landing_spot(ctx, params, shape, after, hit, landing)) {
                slide = two_wall_adjust(ctx, slide, hit, normal);
                if (!slide.is_nearly_zero(ctx.cm(kSmallMoveCm)) && slide.dot(delta) > 0.0f) {
                    test_depenetrating_move(ctx, shape, after, after + slide, rotation, hit, record);
                    used += hit.time * (1.0f - used);
                    if (hit.valid_blocking()) {
                        emit_impact(ctx, hit, slide);
                        is_valid_landing_spot(ctx, params, shape, location_at(hit, hit.time), hit, landing);
                    }
                }
            }
        }
    }
    return clamp(used, 0.0f, 1.0f);
}

}  // namespace sim
}  // namespace move
}  // namespace ages
