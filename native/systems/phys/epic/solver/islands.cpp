// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Island/IslandManager.cpp
//           (islands, AssignIslandLevels, constraint order), Private/Chaos/Evolution
//           sleep metrics and island sleeping (UpdateSleep)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the incrementally maintained island graph is rebuilt by union-find every
// substep. Islands are ordered by their lowest body slot, constraints inside an
// island by (level, creation order), so the order does not depend on history that
// is not saved.
#include <string.h>

#include "collision_state.hpp"
#include "evolution.hpp"
#include "joints_api.hpp"

namespace ages {
namespace phys {
namespace {

constexpr int32_t kMaxSleepCounter = 127;
constexpr Real kSleepSmoothing = 0.3;   // UpdateSleep velocity low-pass

uint32_t find_root(uint32_t* parent, uint32_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

// The lower slot becomes the root: an island is named by its first body.
void unite(uint32_t* parent, uint32_t a, uint32_t b)
{
    a = find_root(parent, a);
    b = find_root(parent, b);
    if (a < b)
        parent[b] = a;
    else if (b < a)
        parent[a] = b;
}

// Heap sort of items by distinct keys.
void sort_by_key(uint64_t* keys, IslandConstraintRef* items, uint32_t count)
{
    auto swap = [&](uint32_t a, uint32_t b) {
        const uint64_t k = keys[a];
        keys[a] = keys[b];
        keys[b] = k;
        const IslandConstraintRef r = items[a];
        items[a] = items[b];
        items[b] = r;
    };
    auto sift = [&](uint32_t root, uint32_t end) {
        for (;;) {
            uint32_t child = 2 * root + 1;
            if (child >= end) return;
            if (child + 1 < end && keys[child] < keys[child + 1]) ++child;
            if (!(keys[root] < keys[child])) return;
            swap(root, child);
            root = child;
        }
    };
    for (uint32_t i = count / 2; i-- > 0;) sift(i, count);
    for (uint32_t end = count; end-- > 1;) {
        swap(0, end);
        sift(0, end);
    }
}

bool graph_body(const World& world, uint32_t slot) { return world.is_dynamic(slot) && !world.is_disabled(slot); }

struct EdgeBodies {
    uint32_t a, b;   // kNoBody for the world
};

EdgeBodies edge_bodies(const World& world, const IslandConstraintRef& ref)
{
    if (ref.container_id == 0) {
        const ConstraintHead& h = world.collisions->pool[ref.index].h;
        return {h.slot0, h.slot1};
    }
    JointEdge e = {};
    joints_edge(*world.joints, ref.index, e);
    return {e.body_slot0, e.body_slot1};
}

// AssignIslandLevels: distance of each body and constraint from a static or
// kinematic body through the island's contacts and joints.
bool assign_levels(World& world, Island& island)
{
    CollisionState& s = *world.collisions;
    const uint32_t bodies = island.body_count;
    const uint32_t contacts = island.constraint_count;
    const uint32_t edges = contacts + island.joint_count;
    for (uint32_t i = 0; i < bodies; ++i) world.body_step[s.island_bodies[island.body_begin + i]].level = 0;

    // keys carry level in the top bits, then the creation order
    for (uint32_t i = 0; i < contacts; ++i) {
        const IslandConstraintRef& r = s.island_constraints[island.constraint_begin + i];
        s.sort_keys[i] = s.pool[r.index].h.sort_key;
    }
    for (uint32_t i = 0; i < island.joint_count; ++i)
        s.sort_keys[contacts + i] = s.island_joints[island.joint_begin + i].index;
    if (edges < 2) return true;

    // work: [0, bodies] adjacency offsets, then 2*edges adjacency, edges levels, bodies queue
    const uint32_t need = bodies + 1 + 2 * edges + edges + bodies;
    if (!s.graph_work.resize(need)) return false;
    uint32_t* offset = s.graph_work.data();
    uint32_t* adjacent = offset + bodies + 1;
    uint32_t* edge_level = adjacent + 2 * edges;
    uint32_t* queue = edge_level + edges;
    memset(offset, 0, need * sizeof(uint32_t));

    auto ref_of = [&](uint32_t e) -> const IslandConstraintRef& {
        return e < contacts ? s.island_constraints[island.constraint_begin + e]
                            : s.island_joints[island.joint_begin + e - contacts];
    };
    auto local = [&](uint32_t slot) { return slot != kNoBody && graph_body(world, slot) ? s.local_of[slot] : kNoBody; };

    for (uint32_t e = 0; e < edges; ++e) {
        const EdgeBodies eb = edge_bodies(world, ref_of(e));
        const uint32_t a = local(eb.a), b = local(eb.b);
        if (a != kNoBody) ++offset[a];
        if (b != kNoBody) ++offset[b];
    }
    for (uint32_t i = 1; i <= bodies; ++i) offset[i] += offset[i - 1];
    for (uint32_t e = edges; e-- > 0;) {
        const EdgeBodies eb = edge_bodies(world, ref_of(e));
        const uint32_t a = local(eb.a), b = local(eb.b);
        if (a != kNoBody) adjacent[--offset[a]] = e;
        if (b != kNoBody) adjacent[--offset[b]] = e;
    }

    uint32_t head = 0, tail = 0;
    auto visit = [&](uint32_t node, int32_t level) {
        const uint32_t slot = s.island_bodies[island.body_begin + node];
        if (world.body_step[slot].level) return;
        world.body_step[slot].level = level;
        queue[tail++] = node;
    };
    for (uint32_t e = 0; e < edges; ++e) {
        const EdgeBodies eb = edge_bodies(world, ref_of(e));
        const uint32_t a = local(eb.a), b = local(eb.b);
        if ((a != kNoBody) == (b != kNoBody)) continue;   // wants exactly one non-dynamic end
        edge_level[e] = 1;
        visit(a != kNoBody ? a : b, 1);
    }
    while (head < tail) {
        const uint32_t node = queue[head++];
        const uint32_t slot = s.island_bodies[island.body_begin + node];
        const int32_t next = world.body_step[slot].level + 1;
        for (uint32_t k = offset[node]; k < offset[node + 1]; ++k) {
            const uint32_t e = adjacent[k];
            if (edge_level[e]) continue;
            edge_level[e] = uint32_t(next);
            const EdgeBodies eb = edge_bodies(world, ref_of(e));
            const uint32_t a = local(eb.a), b = local(eb.b);
            const uint32_t other = a == node ? b : a;
            if (other != kNoBody) visit(other, next);
        }
    }
    for (uint32_t e = 0; e < edges; ++e) {
        const uint64_t level = edge_level[e] < 0xFFFF ? edge_level[e] : 0xFFFF;
        s.sort_keys[e] |= level << 48;
    }
    return true;
}

}  // namespace

ages_result islands_build(World& world)
{
    CollisionState& s = *world.collisions;
    const uint32_t slots = world.slot_count();
    if (!s.parent.resize(slots) || !s.island_of.resize(slots) || !s.local_of.resize(slots))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < slots; ++i) {
        s.parent[i] = i;
        s.island_of[i] = kNoBody;
        s.local_of[i] = 0;
    }
    constexpr uint32_t kInGraph = 0xFFFFFFFEu;

    // ---- edges ----
    auto connect = [&](uint32_t a, uint32_t b) {
        if ((a != kNoBody && world.is_disabled(a)) || (b != kNoBody && world.is_disabled(b))) return false;
        const bool da = a != kNoBody && world.is_dynamic(a);
        const bool db = b != kNoBody && world.is_dynamic(b);
        if (da && db) unite(s.parent.data(), a, b);
        if (da) s.island_of[a] = kInGraph;
        if (db) s.island_of[b] = kInGraph;
        return da || db;
    };
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const ConstraintHead& h = s.pool[s.order[i]].h;
        if (!(h.flags & kConstraintProbe)) connect(h.slot0, h.slot1);
    }
    const uint32_t joint_slots = joints_index_count(*world.joints);
    for (uint32_t i = 0; i < joint_slots; ++i) {
        JointEdge e;
        if (joints_edge(*world.joints, i, e) && e.enabled) connect(e.body_slot0, e.body_slot1);
    }

    // ---- islands and their bodies ----
    s.islands.clear();
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        world.body_step[slot].island = kNoBody;
        world.body_step[slot].level = 0;
        if (s.island_of[slot] != kInGraph) continue;
        const uint32_t root = find_root(s.parent.data(), slot);
        if (root == slot) {
            Island island = {};
            island.may_sleep = 1;
            if (!s.islands.push(island)) return AGES_ERR_OUT_OF_MEMORY;
            s.island_of[slot] = s.islands.size() - 1;
        } else {
            s.island_of[slot] = s.island_of[root];
        }
        world.body_step[slot].island = s.island_of[slot];
        s.local_of[slot] = s.islands[s.island_of[slot]].body_count++;
    }
    uint32_t at = 0;
    for (Island& island : s.islands) {
        island.body_begin = at;
        at += island.body_count;
    }
    if (!s.island_bodies.resize(at)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        const uint32_t island = world.body_step[slot].island;
        if (island != kNoBody) s.island_bodies[s.islands[island].body_begin + s.local_of[slot]] = slot;
    }

    // ---- constraints and joints per island, awake state ----
    auto island_of_edge = [&](uint32_t a, uint32_t b) {
        if ((a != kNoBody && world.is_disabled(a)) || (b != kNoBody && world.is_disabled(b))) return kNoBody;
        if (a != kNoBody && world.is_dynamic(a)) return world.body_step[a].island;
        if (b != kNoBody && world.is_dynamic(b)) return world.body_step[b].island;
        return kNoBody;
    };
    auto touch_kinematic = [&](Island& island, uint32_t slot) {
        if (slot == kNoBody || !world.is_moving_kinematic(slot)) return;
        island.awake = 1;
        island.may_sleep = 0;
    };
    uint32_t contact_total = 0, joint_total = 0;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const ConstraintHead& h = s.pool[s.order[i]].h;
        if (h.flags & kConstraintProbe) continue;
        const uint32_t island = island_of_edge(h.slot0, h.slot1);
        if (island == kNoBody) continue;
        ++s.islands[island].constraint_count;
        ++contact_total;
        touch_kinematic(s.islands[island], h.slot0);
        touch_kinematic(s.islands[island], h.slot1);
    }
    for (uint32_t i = 0; i < joint_slots; ++i) {
        JointEdge e;
        if (!joints_edge(*world.joints, i, e) || !e.enabled) continue;
        const uint32_t island = island_of_edge(e.body_slot0, e.body_slot1);
        if (island == kNoBody) continue;
        ++s.islands[island].joint_count;
        ++joint_total;
        touch_kinematic(s.islands[island], e.body_slot0);
        touch_kinematic(s.islands[island], e.body_slot1);
    }
    uint32_t contact_at = 0, joint_at = 0, longest = 0;
    for (Island& island : s.islands) {
        island.constraint_begin = contact_at;
        island.joint_begin = joint_at;
        contact_at += island.constraint_count;
        joint_at += island.joint_count;
        if (island.constraint_count + island.joint_count > longest)
            longest = island.constraint_count + island.joint_count;
        island.constraint_count = island.joint_count = 0;
    }
    if (!s.island_constraints.resize(contact_total) || !s.island_joints.resize(joint_total) ||
        !s.sort_keys.resize(longest))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < s.order.size(); ++i) {
        const ConstraintHead& h = s.pool[s.order[i]].h;
        if (h.flags & kConstraintProbe) continue;
        const uint32_t k = island_of_edge(h.slot0, h.slot1);
        if (k == kNoBody) continue;
        Island& island = s.islands[k];
        s.island_constraints[island.constraint_begin + island.constraint_count++] = {0, s.order[i]};
    }
    for (uint32_t i = 0; i < joint_slots; ++i) {
        JointEdge e;
        if (!joints_edge(*world.joints, i, e) || !e.enabled) continue;
        const uint32_t k = island_of_edge(e.body_slot0, e.body_slot1);
        if (k == kNoBody) continue;
        Island& island = s.islands[k];
        s.island_joints[island.joint_begin + island.joint_count++] = {1, i};
    }

    // ---- wake, levels, order ----
    for (Island& island : s.islands) {
        int32_t counter = 0;
        for (uint32_t i = 0; i < island.body_count; ++i) {
            const uint32_t slot = s.island_bodies[island.body_begin + i];
            if (!world.is_asleep(slot)) island.awake = 1;
            if (world.body_status[slot].island_sleep_counter > counter)
                counter = world.body_status[slot].island_sleep_counter;
        }
        for (uint32_t i = 0; i < island.body_count; ++i) {
            const uint32_t slot = s.island_bodies[island.body_begin + i];
            if (island.awake && world.is_asleep(slot)) world.wake(slot);
            world.body_status[slot].island_sleep_counter = counter;
        }
        if (!island.awake) continue;
        if (!assign_levels(world, island)) return AGES_ERR_OUT_OF_MEMORY;
        sort_by_key(s.sort_keys.data(), s.island_constraints.data() + island.constraint_begin, island.constraint_count);
        sort_by_key(s.sort_keys.data() + island.constraint_count, s.island_joints.data() + island.joint_begin,
                    island.joint_count);
    }
    return AGES_OK;
}

void islands_update_sleep(World& world, Real dt)
{
    CollisionState& s = *world.collisions;
    s.sleeping.clear();
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (!world.is_awake(slot)) continue;
        BodyMotion& m = world.body_motion[slot];
        const Vec3 v = (m.p - m.x) / dt;
        const Vec3 w = angular_velocity_between(m.r, m.q, dt);
        m.v_smooth += (v - m.v_smooth) * kSleepSmoothing;
        m.w_smooth += (w - m.w_smooth) * kSleepSmoothing;
    }
    if (world.config.flags & AGES_PHYS_WORLD_NO_SLEEP) return;

    auto can_sleep = [&](uint32_t slot) {
        const BodyMass& mass = world.body_mass[slot];
        return !(world.body_config[slot].flags & AGES_PHYS_BODY_NEVER_SLEEP) && mass.sleep_linear_sq > 0 &&
               mass.sleep_angular_sq > 0;
    };
    auto count_up = [](int32_t counter, int32_t threshold) {
        int32_t next = counter + 1;
        if (next > threshold) next = threshold;
        return next > kMaxSleepCounter ? kMaxSleepCounter : next;
    };

    for (const Island& island : s.islands) {
        if (!island.awake) continue;
        bool within = true;
        int32_t threshold = 0;
        for (uint32_t i = 0; i < island.body_count; ++i) {
            const uint32_t slot = s.island_bodies[island.body_begin + i];
            const BodyMass& mass = world.body_mass[slot];
            const BodyMotion& m = world.body_motion[slot];
            BodyStatus& status = world.body_status[slot];
            if (mass.sleep_counter_threshold > threshold) threshold = mass.sleep_counter_threshold;
            if (!can_sleep(slot) || m.v_smooth.size_squared() > mass.sleep_linear_sq ||
                m.w_smooth.size_squared() > mass.sleep_angular_sq) {
                within = false;
                status.sleep_counter = 0;
            } else {
                status.sleep_counter = count_up(status.sleep_counter, mass.sleep_counter_threshold);
            }
        }
        const uint32_t first = s.island_bodies[island.body_begin];
        int32_t counter = world.body_status[first].island_sleep_counter;
        bool sleep = false;
        if (within && island.may_sleep) {
            ++counter;
            if (counter > threshold) {
                sleep = true;
                counter = 0;
            }
        } else {
            counter = 0;
        }
        for (uint32_t i = 0; i < island.body_count; ++i) {
            const uint32_t slot = s.island_bodies[island.body_begin + i];
            world.body_status[slot].island_sleep_counter = counter;
            if (sleep) s.sleeping.push(slot);
        }
    }

    // Bodies with no contacts or joints sleep on their own.
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (!world.is_awake(slot) || world.body_step[slot].island != kNoBody || !can_sleep(slot)) continue;
        const BodyMass& mass = world.body_mass[slot];
        BodyMotion& m = world.body_motion[slot];
        BodyStatus& status = world.body_status[slot];
        m.v_smooth = m.v;
        m.w_smooth = m.w;
        if (m.v_smooth.size_squared() > mass.sleep_linear_sq || m.w_smooth.size_squared() > mass.sleep_angular_sq)
            continue;
        const int32_t threshold = mass.sleep_counter_threshold < kMaxSleepCounter ? mass.sleep_counter_threshold
                                                                                  : kMaxSleepCounter;
        if (status.sleep_counter < kMaxSleepCounter) ++status.sleep_counter;
        if (status.sleep_counter > threshold) {
            status.sleep_counter = 0;
            s.sleeping.push(slot);
        }
    }
}

void islands_apply_sleep(World& world)
{
    for (uint32_t slot : world.collisions->sleeping) {
        world.body_status[slot].bits |= kBodyAsleep;
        BodyMotion& m = world.body_motion[slot];
        m.v = m.w = m.v_smooth = m.w_smooth = Vec3();
    }
    world.collisions->sleeping.clear();
}

}  // namespace phys
}  // namespace ages
