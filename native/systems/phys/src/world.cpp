// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World lifecycle, world settings and the event queue.
#include <string.h>

#include "joints_api.hpp"
#include "solver_api.hpp"
#include "validate.hpp"
#include "world.hpp"

namespace ages {
namespace phys {

namespace {
constexpr uint32_t kWorldFlagMask = 0xF;
constexpr uint32_t kDefaultEventCapacity = 65536;
constexpr uint32_t kMaxEventCapacity = 1u << 22;
}  // namespace

ages_result world_config_from_desc(const Context& ctx, const ages_phys_world_desc& desc, WorldConfig& out)
{
    if (desc.size < sizeof(ages_phys_world_desc)) return AGES_ERR_INVALID_ARG;
    if (desc.version != AGES_PHYS_WORLD_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc.flags & ~kWorldFlagMask) return AGES_ERR_INVALID_ARG;
    if (desc.position_iterations > AGES_PHYS_MAX_ITERATIONS || desc.velocity_iterations > AGES_PHYS_MAX_ITERATIONS ||
        desc.projection_iterations > AGES_PHYS_MAX_ITERATIONS || desc.event_capacity > kMaxEventCapacity)
        return AGES_ERR_INVALID_ARG;
    if (!finite_v(desc.gravity) || !finite_f(desc.max_depenetration_speed) || desc.max_depenetration_speed < 0 ||
        !finite_f(desc.collision_cull_distance) || !finite_f(desc.contact_event_threshold) ||
        desc.contact_event_threshold < 0)
        return AGES_ERR_INVALID_ARG;

    const Units& units = ctx.units;
    out = WorldConfig{};
    out.flags = desc.flags;
    out.gravity = (desc.flags & AGES_PHYS_WORLD_EXPLICIT_GRAVITY) ? units.vec_in(desc.gravity) : ctx.up * Real(-981);
    out.position_iterations = desc.position_iterations ? int32_t(desc.position_iterations) : 8;
    out.velocity_iterations = desc.velocity_iterations ? int32_t(desc.velocity_iterations) : 1;
    out.projection_iterations = desc.projection_iterations ? int32_t(desc.projection_iterations) : 1;
    out.max_depenetration_speed = units.length_in(desc.max_depenetration_speed);
    out.cull_distance = desc.collision_cull_distance < 0 ? Real(3) : units.length_in(desc.collision_cull_distance);
    out.contact_event_threshold = units.length_in(desc.contact_event_threshold);
    out.event_capacity = desc.event_capacity ? desc.event_capacity : kDefaultEventCapacity;
    return AGES_OK;
}

World* world_new(Context& ctx)
{
    World* world = ctx.host.create<World>();
    if (!world) return nullptr;
    const Host host = ctx.host;
    world->ctx = &ctx;
    world->bodies.init(host, AGES_PHYS_MAX_BODIES);
    world->body_config.init(host);
    world->body_mass.init(host);
    world->body_motion.init(host);
    world->body_status.init(host);
    world->body_step.init(host);
    world->body_spatial.init(host);
    world->body_bounds.init(host);
    world->ignore_pairs.init(host);
    world->events.init(host);

    SpatialPartitionConfig config;
    // 5 cm of padding on dynamic tree leaves: a body that rests or moves slowly keeps
    // its node instead of being reinserted every step. Pairs and query hits are still
    // tested on the exact bounds, so no result changes.
    config.dynamic_fat_margin = 5;
    if (!world->partition.init(host.api(), config)) {
        host.destroy(world);
        return nullptr;
    }
    world->joints = joints_new(host.api());
    world->collisions = world->joints ? collision_state_new(*world) : nullptr;
    if (!world->collisions) {
        world_delete(world);
        return nullptr;
    }
    return world;
}

void world_delete(World* world)
{
    if (!world) return;
    Context& ctx = *world->ctx;
    // Whole-world teardown: no events, no per-body bookkeeping.
    for (uint32_t i = 0; i < world->bodies.size(); ++i) {
        BodyConfig& body = world->body_config[world->bodies.index_at(i)];
        shapes_free(ctx, body.shapes, body.shape_count);
        body.shapes = nullptr;
    }
    collision_state_delete(world->collisions);
    joints_delete(world->joints);
    world->partition.shutdown();
    ctx.host.destroy(world);
}

void world_push_event(World& world, const ages_phys_event& e)
{
    if (world.events.size() - world.event_head >= world.config.event_capacity) ++world.event_head;   // drop oldest
    if (world.event_head && world.event_head >= world.events.size() - world.event_head) {
        const uint32_t live = world.events.size() - world.event_head;
        if (live)
            memmove(world.events.data(), world.events.data() + world.event_head, size_t(live) * sizeof(e));
        world.events.resize(live);
        world.event_head = 0;
    }
    world.events.push(e);
}

}  // namespace phys
}  // namespace ages
