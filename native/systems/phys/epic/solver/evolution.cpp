// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDRigidsEvolutionGBF.cpp
//           (AdvanceOneTimeStepImpl)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the step order of the 5.9 evolution without its task graph, resimulation,
// callbacks or object disable.
#include "../ccd/ccd.hpp"
#include "collision_state.hpp"
#include "evolution.hpp"
#include "joints_api.hpp"

namespace ages {
namespace phys {
namespace {

struct EventContext {
    World* world;
};

void emit_joint_event(void* user, int32_t kind, ages_phys_joint joint, uint32_t slot0, uint32_t slot1)
{
    World& world = *static_cast<EventContext*>(user)->world;
    ages_phys_event e = {};
    e.kind = kind;
    e.joint = joint;
    if (slot0 != kJointNoBody) e.body0 = world.handle_of(slot0);
    if (slot1 != kJointNoBody) e.body1 = world.handle_of(slot1);
    e.step = world.step_count;
    world_push_event(world, e);
}

void sleep_events(World& world)
{
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        BodyStatus& status = world.body_status[slot];
        const bool asleep = (status.bits & kBodyAsleep) != 0;
        if (asleep == ((status.bits & kBodyReportedAsleep) != 0)) continue;
        status.bits ^= kBodyReportedAsleep;
        if (!world.is_dynamic(slot)) continue;
        ages_phys_event e = {};
        e.kind = asleep ? AGES_PHYS_EVENT_BODY_SLEEP : AGES_PHYS_EVENT_BODY_WAKE;
        e.body0 = world.handle_of(slot);
        e.step = world.step_count;
        world_push_event(world, e);
    }
}

}  // namespace

ages_result evolution_step(World& world, Real dt, uint32_t substeps)
{
    const ages_host_api* host = world.ctx->host.api();
    auto now = [host]() -> uint64_t { return host->time_ns ? host->time_ns(host->user) : 0; };
    const uint64_t start = now();
    world.stats = ages_phys_stats{};
    CollisionState& state = *world.collisions;

    for (uint32_t i = 0; i < world.bodies.size(); ++i)
        world.body_status[world.bodies.index_at(i)].bits &= ~kBodyMoved;

    const Real h = dt / Real(substeps);
    for (uint32_t s = 0; s < substeps; ++s) {
        state.substep = s;
        uint64_t t = now();
        apply_kinematic_targets(world, h, Real(1) / Real(substeps - s));
        integrate_bodies(world, h);
        update_moving_bounds(world, h);
        ages_result r = ccd_apply(world, h);
        if (r != AGES_OK) return r;
        world.partition.tick();
        world.stats.time_integrate_ns += now() - t;

        r = collision_detect(world, h);
        if (r != AGES_OK) return r;

        t = now();
        r = islands_build(world);
        if (r != AGES_OK) return r;
        world.stats.time_islands_ns += now() - t;

        t = now();
        r = solve_islands(world, h);
        if (r != AGES_OK) return r;
        world.stats.time_solve_ns += now() - t;
        ccd_project(world, h);

        islands_update_sleep(world, h);
        update_positions(world);
        islands_apply_sleep(world);

        for (uint32_t i = 0; i < state.work.size(); ++i) {
            // narrowphase may have dropped the record (no points: already released)
            Constraint& c = state.pool[state.work[i]];
            if (c.h.num_points) constraint_update_touching(world, c);
        }
        EventContext context = {&world};
        JointEventSink sink = {&context, emit_joint_event};
        joints_collect_events(*world.joints, sink);
    }
    sleep_events(world);

    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        BodyMotion& m = world.body_motion[slot];
        m.accel = m.ang_accel = Vec3();   // forces last one step
        if (world.body_status[slot].bits & kBodyMoved) {
            body_update_bounds(world, slot, 0);
            body_sync_partition(world, slot);
        }
    }
    ++world.step_count;

    uint32_t pairs = 0, points = 0;
    for (uint32_t i = 0; i < state.order.size(); ++i) {
        const ConstraintHead& head = state.pool[state.order[i]].h;
        ++pairs;
        points += head.num_points;
    }
    world.stats.contact_pairs = pairs;
    world.stats.contact_points = points;
    world.stats.islands = state.islands.size();
    world.stats.time_total_ns = now() - start;
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
