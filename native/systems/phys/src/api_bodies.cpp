// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The body entry points of the function table: create, destroy, shapes, batched
// commands, collision ignore pairs and readback.
#include <string.h>

#include "api.hpp"
#include "solver_api.hpp"
#include "validate.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint32_t kBodyFlagMask = 0xFFF;

bool has_mesh_shape(const BodyConfig& body)
{
    for (uint32_t i = 0; i < body.shape_count; ++i) {
        const int32_t kind = body.shapes[i].def.kind;
        if (kind == AGES_PHYS_GEOM_MESH || kind == AGES_PHYS_GEOM_HEIGHTFIELD) return true;
    }
    return false;
}

void refresh_body(World& world, uint32_t slot)
{
    body_update_mass(world, slot);
    body_update_bounds(world, slot, 0);
    body_sync_partition(world, slot);
}

void set_disabled(World& world, uint32_t slot, bool disabled)
{
    if (disabled == world.is_disabled(slot)) return;
    if (disabled) {
        collision_wake_neighbours(world, slot);
        collision_remove_body(world, slot);
        world.body_status[slot].bits |= kBodyDisabled;
    } else {
        world.body_status[slot].bits &= ~kBodyDisabled;
        world.wake(slot);
        body_update_bounds(world, slot, 0);
    }
    body_sync_partition(world, slot);
}

// World-space inverse inertia applied to an angular quantity.
Vec3 apply_inv_inertia(const World& world, uint32_t slot, const Vec3& v)
{
    const BodyMass& mass = world.body_mass[slot];
    const Rotation3 frame = world.body_motion[slot].r * mass.rom;
    return frame.rotate_vector(mass.inv_i * frame.unrotate_vector(v));
}

Vec3 com_position(const World& world, uint32_t slot)
{
    const BodyMotion& m = world.body_motion[slot];
    return m.x + m.r.rotate_vector(world.body_mass[slot].com);
}

ages_result apply_command(World& world, const ages_phys_body_cmd& c)
{
    const uint32_t slot = world.slot_of(c.body);
    if (slot == kNoBody) return AGES_ERR_INVALID_HANDLE;
    if (c.flags & ~uint32_t(AGES_PHYS_CMD_ACCELERATION | AGES_PHYS_CMD_NO_WAKE)) return AGES_ERR_INVALID_ARG;
    const Units& units = world.ctx->units;
    BodyConfig& body = world.body_config[slot];
    BodyMotion& motion = world.body_motion[slot];
    BodyStatus& status = world.body_status[slot];
    const bool dynamic = body.type == AGES_PHYS_BODY_DYNAMIC;
    const bool wake = !(c.flags & AGES_PHYS_CMD_NO_WAKE);
    const bool as_accel = (c.flags & AGES_PHYS_CMD_ACCELERATION) != 0;

    switch (c.kind) {
    case AGES_PHYS_CMD_ADD_FORCE:
    case AGES_PHYS_CMD_ADD_TORQUE:
    case AGES_PHYS_CMD_ADD_FORCE_AT:
    case AGES_PHYS_CMD_ADD_IMPULSE:
    case AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE:
    case AGES_PHYS_CMD_ADD_IMPULSE_AT: {
        const bool at = c.kind == AGES_PHYS_CMD_ADD_FORCE_AT || c.kind == AGES_PHYS_CMD_ADD_IMPULSE_AT;
        if (!finite_v(c.v) || (at && !finite_v(c.p))) return AGES_ERR_INVALID_ARG;
        if (!dynamic) return AGES_OK;
        if (wake) world.wake(slot);
        if (world.is_asleep(slot)) return AGES_OK;
        const Real inv_m = world.body_mass[slot].inv_m;
        const Vec3 linear = units.vec_in(c.v);
        switch (c.kind) {
        case AGES_PHYS_CMD_ADD_FORCE: motion.accel += as_accel ? linear : linear * inv_m; break;
        case AGES_PHYS_CMD_ADD_IMPULSE: motion.impulse_v += as_accel ? linear : linear * inv_m; break;
        case AGES_PHYS_CMD_ADD_TORQUE:
            motion.ang_accel += as_accel ? Units::dir_in(c.v) : apply_inv_inertia(world, slot, units.vec_k2_in(c.v));
            break;
        case AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE:
            motion.impulse_w += as_accel ? Units::dir_in(c.v) : apply_inv_inertia(world, slot, units.vec_k2_in(c.v));
            break;
        default: {   // at a world point
            const Vec3 force = as_accel ? linear * world.body_mass[slot].mass : linear;
            const Vec3 torque = Vec3::cross(units.vec_in(c.p) - com_position(world, slot), force);
            if (c.kind == AGES_PHYS_CMD_ADD_FORCE_AT) {
                motion.accel += force * inv_m;
                motion.ang_accel += apply_inv_inertia(world, slot, torque);
            } else {
                motion.impulse_v += force * inv_m;
                motion.impulse_w += apply_inv_inertia(world, slot, torque);
            }
            break;
        }
        }
        return AGES_OK;
    }
    case AGES_PHYS_CMD_SET_LINEAR_VELOCITY:
    case AGES_PHYS_CMD_SET_ANGULAR_VELOCITY: {
        if (!finite_v(c.v)) return AGES_ERR_INVALID_ARG;
        if (body.type == AGES_PHYS_BODY_STATIC) return AGES_OK;
        if (wake) world.wake(slot);
        if (c.kind == AGES_PHYS_CMD_SET_LINEAR_VELOCITY)
            motion.v = units.vec_in(c.v);
        else
            motion.w = Units::dir_in(c.v);
        if (!dynamic)
            status.kinematic_mode = world.is_moving_kinematic(slot) ? kTargetVelocity : kTargetReset;
        return AGES_OK;
    }
    case AGES_PHYS_CMD_SET_TRANSFORM: {
        if (!finite_v(c.p) || !unit_q(c.q)) return AGES_ERR_INVALID_ARG;
        collision_wake_neighbours(world, slot);
        motion.x = motion.p = units.vec_in(c.p);
        motion.r = motion.q = Units::rot_in(c.q);
        if (status.kinematic_mode == kTargetPosition) status.kinematic_mode = kTargetReset;
        if (wake) world.wake(slot);
        collision_reset_body(world, slot);
        body_update_bounds(world, slot, 0);
        body_sync_partition(world, slot);
        return AGES_OK;
    }
    case AGES_PHYS_CMD_SET_KINEMATIC_TARGET:
        if (!finite_v(c.p) || !unit_q(c.q) || body.type != AGES_PHYS_BODY_KINEMATIC) return AGES_ERR_INVALID_ARG;
        motion.target_x = units.vec_in(c.p);
        motion.target_r = Units::rot_in(c.q);
        status.kinematic_mode = kTargetPosition;
        return AGES_OK;
    case AGES_PHYS_CMD_WAKE: world.wake(slot); return AGES_OK;
    case AGES_PHYS_CMD_SLEEP:
        if (dynamic) {
            status.bits |= kBodyAsleep;
            motion.v = motion.w = motion.v_smooth = motion.w_smooth = Vec3();
            motion.accel = motion.ang_accel = motion.impulse_v = motion.impulse_w = Vec3();
        }
        return AGES_OK;
    case AGES_PHYS_CMD_ENABLE: set_disabled(world, slot, false); return AGES_OK;
    case AGES_PHYS_CMD_DISABLE: set_disabled(world, slot, true); return AGES_OK;
    case AGES_PHYS_CMD_SET_TYPE: {
        if (c.i < AGES_PHYS_BODY_STATIC || c.i > AGES_PHYS_BODY_DYNAMIC) return AGES_ERR_INVALID_ARG;
        if (c.i == AGES_PHYS_BODY_DYNAMIC && has_mesh_shape(body)) return AGES_ERR_INVALID_ARG;
        if (c.i == body.type) return AGES_OK;
        collision_wake_neighbours(world, slot);
        body.type = c.i;
        status.kinematic_mode = kTargetNone;
        status.bits &= ~kBodyAsleep;
        status.sleep_counter = status.island_sleep_counter = 0;
        if (c.i != AGES_PHYS_BODY_DYNAMIC) {
            motion.accel = motion.ang_accel = motion.impulse_v = motion.impulse_w = Vec3();
            if (c.i == AGES_PHYS_BODY_STATIC) motion.v = motion.w = Vec3();
            else if (world.is_moving_kinematic(slot)) status.kinematic_mode = kTargetReset;
        }
        collision_reset_body(world, slot);
        refresh_body(world, slot);
        return AGES_OK;
    }
    case AGES_PHYS_CMD_SET_FLAGS: {
        if ((c.mask & ~kBodyFlagMask) || (uint32_t(c.i) & ~kBodyFlagMask)) return AGES_ERR_INVALID_ARG;
        const uint32_t flags = (body.flags & ~c.mask) | (uint32_t(c.i) & c.mask);
        // The explicit mass-property flags keep the values the body was given.
        if ((flags & AGES_PHYS_BODY_EXPLICIT_MASS) && !(body.mass_override > 0)) return AGES_ERR_INVALID_ARG;
        if ((flags & AGES_PHYS_BODY_EXPLICIT_INERTIA) && !(body.inertia_override.x > 0)) return AGES_ERR_INVALID_ARG;
        body.flags = flags;
        if (wake) world.wake(slot);
        refresh_body(world, slot);
        set_disabled(world, slot, (flags & AGES_PHYS_BODY_DISABLED) != 0);
        return AGES_OK;
    }
    case AGES_PHYS_CMD_SET_MASS:
        if (!finite_f(c.f) || c.f < 0) return AGES_ERR_INVALID_ARG;
        body.mass_override = c.f;
        body.flags = c.f > 0 ? body.flags | AGES_PHYS_BODY_EXPLICIT_MASS
                             : body.flags & ~uint32_t(AGES_PHYS_BODY_EXPLICIT_MASS);
        if (wake) world.wake(slot);
        body_update_mass(world, slot);
        return AGES_OK;
    case AGES_PHYS_CMD_SET_DAMPING:
        if (!finite_v(c.v) || c.v.x < 0 || c.v.y < 0) return AGES_ERR_INVALID_ARG;
        body.linear_damping = c.v.x;
        body.angular_damping = c.v.y;
        if (wake) world.wake(slot);
        body_update_mass(world, slot);
        return AGES_OK;
    case AGES_PHYS_CMD_SET_MAX_SPEED:
        if (!finite_v(c.v) || c.v.x < 0 || c.v.y < 0) return AGES_ERR_INVALID_ARG;
        body.max_linear_speed = units.length_in(c.v.x);
        body.max_angular_speed = c.v.y;
        return AGES_OK;
    case AGES_PHYS_CMD_SET_COLLISION_GROUP:
        body.collision_group = c.i;
        if (wake) {
            collision_wake_neighbours(world, slot);
            world.wake(slot);
        }
        return AGES_OK;
    case AGES_PHYS_CMD_SET_USER: body.user = c.u; return AGES_OK;
    default: return AGES_ERR_INVALID_ARG;
    }
}

uint32_t state_bits(const World& world, uint32_t slot)
{
    const uint32_t bits = world.body_status[slot].bits;
    return ((bits & kBodyAsleep) ? AGES_PHYS_STATE_SLEEPING : 0) |
           ((bits & kBodyDisabled) ? AGES_PHYS_STATE_DISABLED : 0) | ((bits & kBodyMoved) ? AGES_PHYS_STATE_MOVED : 0);
}

ages_transform transform_out(const World& world, uint32_t slot)
{
    const BodyMotion& m = world.body_motion[slot];
    ages_transform t = {};
    t.rot = Units::rot_out(m.r);
    t.pos = world.ctx->units.vec_out(m.x);
    t.scale = {1, 1, 1};
    return t;
}

}  // namespace

ages_result AGES_CALL api_bodies_create(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_body_desc* descs,
                                        uint32_t count, ages_phys_body* out)
{
    World* world = api_world(ctx, w);
    return world ? bodies_create(*world, descs, count, out) : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL api_bodies_destroy(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_body* bodies,
                                         uint32_t count)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (count && !bodies) return AGES_ERR_INVALID_ARG;
    ages_result r = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t slot = world->slot_of(bodies[i]);
        if (slot == kNoBody)
            r = AGES_ERR_INVALID_HANDLE;
        else
            body_destroy(*world, slot);
    }
    return r;
}

ages_result AGES_CALL api_body_set_shapes(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_body handle,
                                          const ages_phys_shape_desc* descs, uint32_t count)
{
    World* world = api_world(ctx, w);
    const uint32_t slot = world ? world->slot_of(handle) : kNoBody;
    if (slot == kNoBody) return AGES_ERR_INVALID_HANDLE;
    BodyConfig& body = world->body_config[slot];
    Shape* shapes = nullptr;
    const ages_result r = shapes_build(ctx->context, descs, count, body.type, &shapes);
    if (r != AGES_OK) return r;
    collision_wake_neighbours(*world, slot);
    collision_remove_body(*world, slot);
    shapes_free(ctx->context, body.shapes, body.shape_count);
    body.shapes = shapes;
    body.shape_count = count;
    world->wake(slot);
    refresh_body(*world, slot);
    return AGES_OK;
}

ages_result AGES_CALL api_body_set_shape_filter(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_body handle,
                                                uint32_t shape, uint32_t flags, const ages_phys_filter* filter)
{
    World* world = api_world(ctx, w);
    const uint32_t slot = world ? world->slot_of(handle) : kNoBody;
    if (slot == kNoBody) return AGES_ERR_INVALID_HANDLE;
    BodyConfig& body = world->body_config[slot];
    if (!filter || shape >= body.shape_count || (flags & ~0xFFu) || filter->channel >= AGES_PHYS_MAX_CHANNELS)
        return AGES_ERR_INVALID_ARG;
    collision_wake_neighbours(*world, slot);
    body.shapes[shape].def.flags = flags;
    body.shapes[shape].def.filter = *filter;
    collision_reset_body(*world, slot);
    world->wake(slot);
    refresh_body(*world, slot);
    return AGES_OK;
}

ages_result AGES_CALL api_bodies_apply(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_body_cmd* cmds,
                                       uint32_t count)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (count && !cmds) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = apply_command(*world, cmds[i]);
        if (r != AGES_OK && first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL api_collision_ignore(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_body* pairs,
                                           uint32_t pair_count, uint32_t ignore)
{
    World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (pair_count && !pairs) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < pair_count; ++i) {
        uint32_t a = world->slot_of(pairs[2 * i]);
        uint32_t b = world->slot_of(pairs[2 * i + 1]);
        if (a == kNoBody || b == kNoBody || a == b) {
            if (first == AGES_OK) first = a == b && a != kNoBody ? AGES_ERR_INVALID_ARG : AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const uint64_t key = a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a;
        uint32_t lo = 0, hi = world->ignore_pairs.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (world->ignore_pairs[mid] < key)
                lo = mid + 1;
            else
                hi = mid;
        }
        const bool present = lo < world->ignore_pairs.size() && world->ignore_pairs[lo] == key;
        if (ignore && !present) {
            if (!world->ignore_pairs.insert(lo, key)) return AGES_ERR_OUT_OF_MEMORY;
        } else if (!ignore && present) {
            world->ignore_pairs.remove_at(lo);
        }
        world->wake(a);
        world->wake(b);
    }
    return first;
}

ages_result AGES_CALL api_bodies_get_state(ages_plugin_ctx* ctx, ages_phys_world w, const ages_phys_body* bodies,
                                           uint32_t count, ages_phys_body_state* out)
{
    const World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (count && (!bodies || !out)) return AGES_ERR_INVALID_ARG;
    const Units& units = ctx->context.units;
    ages_result r = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_phys_body_state s = {};
        const uint32_t slot = world->slot_of(bodies[i]);
        if (slot == kNoBody) {
            s.transform.rot = {0, 0, 0, 1};
            s.transform.scale = {1, 1, 1};
            s.flags = AGES_PHYS_STATE_DISABLED;
            s.island = AGES_PHYS_INDEX_NONE;
            r = AGES_ERR_INVALID_HANDLE;
        } else {
            s.transform = transform_out(*world, slot);
            s.linear_velocity = units.vec_out(world->body_motion[slot].v);
            s.angular_velocity = Units::dir_out(world->body_motion[slot].w);
            s.flags = state_bits(*world, slot);
            s.island = world->body_step[slot].island;
        }
        out[i] = s;
    }
    return r;
}

ages_result AGES_CALL api_world_get_moved(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_body* out_bodies,
                                          ages_transform* out_transforms, uint32_t capacity, uint32_t* out_count)
{
    const World* world = api_world(ctx, w);
    if (!world) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && (!out_bodies || !out_transforms))) return AGES_ERR_INVALID_ARG;
    uint32_t total = 0;
    for (uint32_t i = 0; i < world->bodies.size(); ++i) {
        const uint32_t slot = world->bodies.index_at(i);
        if (!(world->body_status[slot].bits & kBodyMoved)) continue;
        if (total < capacity) {
            out_bodies[total] = world->handle_of(slot);
            out_transforms[total] = transform_out(*world, slot);
        }
        ++total;
    }
    *out_count = total;
    return total > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL api_body_info(ages_plugin_ctx* ctx, ages_phys_world w, ages_phys_body handle,
                                    ages_phys_body_info* out)
{
    const World* world = api_world(ctx, w);
    const uint32_t slot = world ? world->slot_of(handle) : kNoBody;
    if (slot == kNoBody) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYS_BODY_INFO_VERSION) return AGES_ERR_VERSION;
    const Units& units = ctx->context.units;
    const BodyConfig& body = world->body_config[slot];
    const BodyMass& mass = world->body_mass[slot];
    ages_phys_body_info info = {};
    info.size = sizeof(info);
    info.version = AGES_PHYS_BODY_INFO_VERSION;
    info.type = body.type;
    info.flags = body.flags;
    info.mass = float(mass.mass);
    info.shape_count = body.shape_count;
    info.inertia = units.vec_k2_out(mass.inertia);
    info.collision_group = body.collision_group;
    info.inertia_rotation = Units::rot_out(mass.rom);
    info.center_of_mass = units.vec_out(mass.com);
    info.state = state_bits(*world, slot);
    const AABB3 bounds = mass.local_bounds.transformed_aabb(world->actor_transform(slot));
    info.bounds_min = units.vec_out(bounds.min);
    info.bounds_max = units.vec_out(bounds.max);
    info.user = body.user;
    *out = info;
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
