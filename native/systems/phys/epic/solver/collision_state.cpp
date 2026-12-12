// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDCollisionConstraints.cpp,
//           Public/Chaos/Collision/PBDCollisionConstraint.h (contact data),
//           Public/Chaos/Island/IslandManager.h (waking neighbours)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: begin and end events come from a touching flag on each constraint record.
#include <string.h>

#include "collision_state.hpp"
#include "joints_api.hpp"

namespace ages {
namespace phys {
namespace {

struct WorldContact {
    Vec3 position;       // midway between the two surface points of the deepest point
    Vec3 normal;         // from body 0 towards body 1
    float separation;
    uint32_t active;     // enabled points
};

RigidTransform3 shape_world(const World& world, uint32_t slot, uint32_t shape)
{
    RigidTransform3 actor;
    actor.rotation = world.body_motion[slot].q;
    actor.translation = world.body_motion[slot].p;
    return world.body_config[slot].shapes[shape].local * actor;
}

void world_point(const RigidTransform3& tm0, const RigidTransform3& tm1, const ManifoldPoint& p, Vec3& position,
                 Vec3& normal)
{
    const Vec3 a = tm0.transform_position_no_scale(Vec3(p.contact.shape_contact_points[0]));
    const Vec3 b = tm1.transform_position_no_scale(Vec3(p.contact.shape_contact_points[1]));
    position = (a + b) * Real(0.5);
    normal = -tm1.rotation.rotate_vector(Vec3(p.contact.shape_contact_normal));
}

WorldContact deepest_contact(const World& world, const Constraint& c)
{
    WorldContact out = {};
    const RigidTransform3 tm0 = shape_world(world, c.h.slot0, c.h.shape0);
    const RigidTransform3 tm1 = shape_world(world, c.h.slot1, c.h.shape1);
    out.separation = ContactPointf::invalid_phi();
    for (uint32_t i = 0; i < c.h.num_points; ++i) {
        const ManifoldPoint& p = c.points[i];
        if (p.flags & kPointDisabled) continue;
        ++out.active;
        if (p.contact.phi < out.separation) {
            out.separation = p.contact.phi;
            world_point(tm0, tm1, p, out.position, out.normal);
        }
    }
    return out;
}

bool physically_touching(const Constraint& c)
{
    for (uint32_t i = 0; i < c.h.num_points; ++i)
        if (!(c.points[i].flags & kPointDisabled) && c.points[i].contact.phi <= 0) return true;
    return !(c.h.flags & kConstraintProbe) && c.h.normal_impulse > 0;
}

void send(World& world, const Constraint& c, bool begin)
{
    if (!(c.h.flags & (kConstraintNotify | kConstraintProbe))) return;
    ages_phys_event e = {};
    e.kind = (c.h.flags & kConstraintProbe)
                 ? (begin ? AGES_PHYS_EVENT_PROBE_BEGIN : AGES_PHYS_EVENT_PROBE_END)
                 : (begin ? AGES_PHYS_EVENT_CONTACT_BEGIN : AGES_PHYS_EVENT_CONTACT_END);
    e.body0 = world.handle_of(c.h.slot0);
    e.body1 = world.handle_of(c.h.slot1);
    e.shape0 = c.h.shape0;
    e.shape1 = c.h.shape1;
    e.step = world.step_count;
    if (begin) {
        const WorldContact w = deepest_contact(world, c);
        if (w.active) {
            e.position = {float(w.position.x), float(w.position.y), float(w.position.z)};
            e.normal = {float(w.normal.x), float(w.normal.y), float(w.normal.z)};
        }
        e.impulse = c.h.normal_impulse;
    }
    world_push_event(world, e);
}

}  // namespace

void constraint_update_touching(World& world, Constraint& c)
{
    const bool touching = physically_touching(c);
    if (!(c.h.flags & kConstraintTouching)) {
        const Real threshold = world.config.contact_event_threshold;
        if (!touching || (!(c.h.flags & kConstraintProbe) && threshold > 0 && c.h.normal_impulse < threshold)) return;
        c.h.flags |= kConstraintTouching;
        send(world, c, true);
    } else if (!touching) {
        c.h.flags &= ~kConstraintTouching;
        send(world, c, false);
    }
}

void constraint_end_touching(World& world, Constraint& c)
{
    if (!(c.h.flags & kConstraintTouching)) return;
    c.h.flags &= ~kConstraintTouching;
    send(world, c, false);
}

CollisionState* collision_state_new(World& world)
{
    const Host host = world.ctx->host;
    CollisionState* s = host.create<CollisionState>();
    if (!s) return nullptr;
    s->host = host;
    s->pool.init(host);
    s->free_list.init(host);
    s->order.init(host);
    s->pairs.init(host, AGES_MEM_GENERAL);
    s->pair_scratch.init(host, AGES_MEM_GENERAL);
    s->new_order.init(host);
    s->work.init(host, AGES_MEM_GENERAL);
    s->shape0_bounds.init(host, AGES_MEM_GENERAL);
    s->shape0_stamp.init(host, AGES_MEM_GENERAL);
    s->contact_scratch.init(host, AGES_MEM_GENERAL);
    s->parent.init(host, AGES_MEM_GENERAL);
    s->island_of.init(host, AGES_MEM_GENERAL);
    s->islands.init(host, AGES_MEM_GENERAL);
    s->island_bodies.init(host, AGES_MEM_GENERAL);
    s->island_constraints.init(host, AGES_MEM_GENERAL);
    s->island_joints.init(host, AGES_MEM_GENERAL);
    s->local_of.init(host, AGES_MEM_GENERAL);
    s->graph_work.init(host, AGES_MEM_GENERAL);
    s->sort_keys.init(host, AGES_MEM_GENERAL);
    s->sleeping.init(host, AGES_MEM_GENERAL);
    s->solver_states.init(host, AGES_MEM_GENERAL);
    s->solver_slots.init(host, AGES_MEM_GENERAL);
    s->solver_stamp.init(host, AGES_MEM_GENERAL);
    s->solver_index.init(host, AGES_MEM_GENERAL);
    s->contact_solvers.init(host, AGES_MEM_GENERAL);
    s->wave_last.init(host, AGES_MEM_GENERAL);
    s->wave_of.init(host, AGES_MEM_GENERAL);
    s->wave_count.init(host, AGES_MEM_GENERAL);
    s->wave_refs.init(host, AGES_MEM_GENERAL);
    s->phase_words.init(host, AGES_MEM_GENERAL);
    return s;
}

void collision_state_delete(CollisionState* state)
{
    if (!state) return;
    const Host host = state->host;
    host.destroy(state);
}

void collision_remove_body(World& world, uint32_t slot)
{
    CollisionState& s = *world.collisions;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const uint32_t index = s.order[i];
        const ConstraintHead& h = s.pool[index].h;
        if (h.slot0 == slot || h.slot1 == slot)
            constraint_release(world, index);
        else
            s.order[kept++] = index;
    }
    s.order.resize(kept);
}

void collision_reset_body(World& world, uint32_t slot)
{
    CollisionState& s = *world.collisions;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        Constraint& c = s.pool[s.order[i]];
        if (c.h.slot0 != slot && c.h.slot1 != slot) continue;
        c.h.flags &= ~kConstraintCanRestore;
        c.h.num_saved = 0;
        memset(static_cast<void*>(&c.warm), 0, sizeof(c.warm));
    }
}

void collision_wake_neighbours(World& world, uint32_t slot)
{
    CollisionState& s = *world.collisions;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const ConstraintHead& h = s.pool[s.order[i]].h;
        if (h.flags & kConstraintProbe) continue;
        if (h.slot0 == slot) world.wake(h.slot1);
        if (h.slot1 == slot) world.wake(h.slot0);
    }
    const uint32_t joints = joints_index_count(*world.joints);
    for (uint32_t i = 0; i < joints; ++i) {
        JointEdge edge;
        if (!joints_edge(*world.joints, i, edge)) continue;
        if (edge.body_slot0 == slot && edge.body_slot1 != kJointNoBody) world.wake(edge.body_slot1);
        if (edge.body_slot1 == slot) world.wake(edge.body_slot0);
    }
}

// Contact data is shape-local or relative: nothing to move.
void collision_shift_origin(World&, const Vec3&) {}

uint64_t collision_contacts(const World& world, ages_phys_contact* out, uint64_t capacity)
{
    const CollisionState& s = *world.collisions;
    uint64_t total = 0;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const Constraint& c = s.pool[s.order[i]];
        if ((c.h.flags & kConstraintProbe) || !physically_touching(c)) continue;
        if (total < capacity) {
            const WorldContact w = deepest_contact(world, c);
            ages_phys_contact& o = out[total];
            o = ages_phys_contact{};
            o.body0 = world.handle_of(c.h.slot0);
            o.body1 = world.handle_of(c.h.slot1);
            o.shape0 = c.h.shape0;
            o.shape1 = c.h.shape1;
            o.position = {float(w.position.x), float(w.position.y), float(w.position.z)};
            o.separation = w.separation;
            o.normal = {float(w.normal.x), float(w.normal.y), float(w.normal.z)};
            o.impulse = c.h.normal_impulse;
            o.point_count = w.active;
        }
        ++total;
    }
    return total;
}

uint64_t collision_debug_points(const World& world, ages_phys_debug_point* out, uint64_t capacity, uint32_t stride)
{
    const CollisionState& s = *world.collisions;
    uint64_t total = 0;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const Constraint& c = s.pool[s.order[i]];
        const RigidTransform3 tm0 = shape_world(world, c.h.slot0, c.h.shape0);
        const RigidTransform3 tm1 = shape_world(world, c.h.slot1, c.h.shape1);
        for (uint32_t j = 0; j < c.h.num_points; ++j) {
            const ManifoldPoint& p = c.points[j];
            if (p.flags & kPointDisabled) continue;
            if (total < capacity) {
                Vec3 position, normal;
                world_point(tm0, tm1, p, position, normal);
                ages_phys_debug_point d = {};
                d.position = {float(position.x), float(position.y), float(position.z)};
                d.separation = p.contact.phi;
                d.normal = {float(normal.x), float(normal.y), float(normal.z)};
                d.impulse = -float(Vec3::dot(Vec3(p.impulse), normal));
                d.body0 = world.handle_of(c.h.slot0);
                d.body1 = world.handle_of(c.h.slot1);
                memcpy(reinterpret_cast<uint8_t*>(out) + total * stride, &d, sizeof(d));
            }
            ++total;
        }
    }
    return total;
}

// ---- hot-swap state ----------------------------------------------------------------

namespace {

static_assert(sizeof(ConstraintHead) == 136, "saved raw: no implicit padding");

struct TouchingPair {
    uint32_t slot0, slot1, shape0, shape1, flags, _pad0;
};

// The record names live bodies and shapes.
bool valid_pair(const World& world, uint32_t slot0, uint32_t slot1, uint32_t shape0, uint32_t shape1)
{
    if (slot0 >= slot1 || slot1 >= world.slot_count()) return false;
    if (!world.bodies.id_of_index(slot0) || !world.bodies.id_of_index(slot1)) return false;
    return shape0 < world.body_config[slot0].shape_count && shape1 < world.body_config[slot1].shape_count;
}

}  // namespace

bool collision_save(const World& world, BlobWriter& writer)
{
    const CollisionState& state = *world.collisions;
    const uint32_t count = state.order.size(), zero = 0;
    if (!(writer.put(state.next_sort_key) && writer.put(count) && writer.put(zero))) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const Constraint& c = state.pool[state.order[i]];
        if (!(writer.put(c.h) && writer.write(c.points, uint64_t(c.h.num_points) * sizeof(ManifoldPoint)) &&
              writer.write(c.saved, uint64_t(c.h.num_saved) * sizeof(SavedPoint)) && writer.put(c.warm)))
            return false;
    }
    return true;
}

ages_result collision_load(World& world, BlobReader& reader)
{
    CollisionState& state = *world.collisions;
    uint32_t count = 0, zero = 0;
    ages_result r = reader.get(&state.next_sort_key);
    if (r == AGES_OK) r = reader.get(&count);
    if (r == AGES_OK) r = reader.get(&zero);
    if (r != AGES_OK) return r;
    if (uint64_t(count) * sizeof(ConstraintHead) > reader.remaining()) return AGES_ERR_CORRUPT_DATA;
    if (!state.pool.resize(count) || !state.order.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    state.free_list.clear();
    for (uint32_t i = 0; i < count; ++i) {
        Constraint& c = state.pool[i];
        memset(static_cast<void*>(&c), 0, sizeof(c));
        state.order[i] = i;
        if ((r = reader.get(&c.h)) != AGES_OK) return r;
        if (!valid_pair(world, c.h.slot0, c.h.slot1, c.h.shape0, c.h.shape1) ||
            c.h.num_points > kConstraintPoints || c.h.num_saved > kConstraintPoints ||
            c.h.sort_key >= state.next_sort_key || (i && !constraint_key_less(state.pool[i - 1].h, c.h)))
            return AGES_ERR_CORRUPT_DATA;
        r = reader.read(c.points, uint64_t(c.h.num_points) * sizeof(ManifoldPoint));
        if (r == AGES_OK) r = reader.read(c.saved, uint64_t(c.h.num_saved) * sizeof(SavedPoint));
        if (r == AGES_OK) r = reader.get(&c.warm);
        if (r != AGES_OK) return r;
        if (c.warm.num_verts < 0 || c.warm.num_verts > 4) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

bool collision_save_touching(const World& world, BlobWriter& writer)
{
    const CollisionState& state = *world.collisions;
    uint32_t count = 0;
    const uint32_t zero = 0;
    for (uint32_t i = 0; i < state.order.size(); ++i)
        if (state.pool[state.order[i]].h.flags & kConstraintTouching) ++count;
    if (!(writer.put(count) && writer.put(zero))) return false;
    for (uint32_t i = 0; i < state.order.size(); ++i) {
        const ConstraintHead& h = state.pool[state.order[i]].h;
        if (!(h.flags & kConstraintTouching)) continue;
        const TouchingPair pair = {h.slot0, h.slot1, h.shape0, h.shape1,
                                   h.flags & (kConstraintProbe | kConstraintNotify | kConstraintTouching), 0};
        if (!writer.put(pair)) return false;
    }
    return true;
}

ages_result collision_load_touching(World& world, BlobReader& reader, bool create)
{
    CollisionState& state = *world.collisions;
    uint32_t count = 0, zero = 0;
    ages_result r = reader.get(&count);
    if (r == AGES_OK) r = reader.get(&zero);
    if (r != AGES_OK) return r;
    if (uint64_t(count) * sizeof(TouchingPair) > reader.remaining()) return AGES_ERR_CORRUPT_DATA;
    if (create) {
        if (!state.pool.resize(count) || !state.order.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
        state.free_list.clear();
        state.next_sort_key = count;
    }
    for (uint32_t i = 0; i < count; ++i) {
        TouchingPair pair;
        if ((r = reader.get(&pair)) != AGES_OK) return r;
        if (!valid_pair(world, pair.slot0, pair.slot1, pair.shape0, pair.shape1)) return AGES_ERR_CORRUPT_DATA;
        if (!create) continue;
        Constraint& c = state.pool[i];
        memset(static_cast<void*>(&c), 0, sizeof(c));
        state.order[i] = i;
        c.h.slot0 = pair.slot0;
        c.h.slot1 = pair.slot1;
        c.h.shape0 = pair.shape0;
        c.h.shape1 = pair.shape1;
        c.h.sort_key = i;
        c.h.flags = pair.flags & (kConstraintProbe | kConstraintNotify | kConstraintTouching);
        if (i && !constraint_key_less(state.pool[i - 1].h, c.h)) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
