// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoveLibrary/BasedMovementUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Standing on a dynamic body: the character is carried by its motion.
#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

Vec3 base_point_velocity(const ages_move_body_pose& pose, const Vec3& point)
{
    return Vec3(pose.linear_velocity) + Vec3(pose.angular_velocity).cross(point - Vec3(pose.position));
}

bool base_from_floor(const Ctx& ctx, const FloorResult& floor, const Vec3& location, BaseInfo& out)
{
    memset(&out, 0, sizeof(out));
    if (floor.walkable == 0u || floor.hit.body == 0u || (floor.hit.flags & AGES_MOVE_HIT_DYNAMIC_BODY) == 0u) return false;
    const ages_move_body_pose* pose = ctx.args.find_body(floor.hit.body);
    if (!pose) return false;

    // The point of the floor trace closest to the impact.
    const Vec3 line = (floor.hit.trace_end - floor.hit.trace_start).safe_normal();
    const Vec3 contact = floor.hit.trace_start + line * (floor.hit.impact_point - floor.hit.trace_start).dot(line);

    const Quat rotation = pose->rotation;
    out.body = pose->body;
    out.rotation = pose->rotation;
    out.position = pose->position;
    out.contact_local = rotation.unrotate(contact - Vec3(pose->position));
    out.world_offset = ctx.space.vertical(location - contact);
    return true;
}

void clear_base(FullState& state)
{
    memset(&state.blackboard.base, 0, sizeof(state.blackboard.base));
    state.sync.base_body = 0;
    state.sync.base_bone = 0;
    state.sync.base_rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    state.sync.base_position = ages_vec3{0.0f, 0.0f, 0.0f};
}

Vec3 current_base_velocity(const Ctx& ctx, const Vec3& point)
{
    if (ctx.state.sync.base_body == 0u) return Vec3();
    const ages_move_body_pose* pose = ctx.args.find_body(ctx.state.sync.base_body);
    return pose ? base_point_velocity(*pose, point) : Vec3();
}

void update_based_movement(Ctx& ctx, const Shape& shape, const ages_move_common_settings& common)
{
    BaseInfo& base = ctx.state.blackboard.base;
    if (base.body == 0u) return;
    const ages_move_body_pose* pose = ctx.args.find_body(base.body);
    if (!pose) {
        clear_base(ctx.state);
        return;
    }
    const Quat prior = base.rotation;
    const Quat current = pose->rotation;
    const Vec3 position = ctx.state.sync.position;
    const Vec3 target = Vec3(pose->position) + current.rotate(base.contact_local) + Vec3(base.world_offset);
    const Vec3 delta = target - position;

    Quat orientation = ctx.state.sync.orientation;
    bool turned = false;
    if (common.ignore_base_rotation == 0u && rotations_differ(prior, current)) {
        const Quat carried = (current * prior.inverse() * orientation).normalized();
        orientation = common.should_remain_vertical != 0u ? ctx.space.upright(carried) : carried;
        turned = true;
    }

    if (!delta.is_nearly_zero(ctx.cm(kKindaSmallNumber)) || turned) {
        Hit hit;
        test_move(ctx, shape, position, target, orientation, false, base.body, hit);
        const Vec3 moved = location_at(hit, hit.time);
        ctx.state.sync.position = moved;
        ctx.state.sync.orientation = orientation;
        // What the sweep refused stays behind on the base.
        const Vec3 remaining = target - moved;
        if (!remaining.is_nearly_zero(ctx.cm(kKindaSmallNumber)))
            base.contact_local = Vec3(base.contact_local) - current.unrotate(remaining);
    }
    base.rotation = pose->rotation;
    base.position = pose->position;
    ctx.state.sync.base_rotation = pose->rotation;
    ctx.state.sync.base_position = pose->position;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
