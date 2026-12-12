// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Collision/PBDCollisionConstraint.cpp
//           (margins and tolerances, TryRestoreManifold, AssignSavedManifoldPoints),
//           Collision/ParticlePairMidPhase.cpp, Collision/CollisionFilter handling,
//           Private/Chaos/ChaosPhysicalMaterial combine rules (PhysicsCore)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: particle-pair and shape-pair midphase objects become a merge of the sorted
// broadphase pairs with the key-sorted constraint index. Static polytope margins
// are applied to a copy of the shape reference. Manifolds larger than 8 points are
// reduced to the deepest point and the farthest spread.
#include <string.h>

#include "../ccd/ccd.hpp"
#include "collision_state.hpp"
#include "joints_api.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "parallel.hpp"

namespace ages {
namespace phys {
namespace {

constexpr float kRestitutionThreshold = 1000;     // cm/s^2, times dt
constexpr Real kBackFaceCullTolerance = 0.05;
constexpr int32_t kSinkCapacity = 64;
constexpr uint32_t kScratchTriangles = 1024;
constexpr uint32_t kNarrowGrain = 16;

// FCollisionTolerances.
constexpr Real kContactPositionToleranceScale = 0.8;
constexpr Real kShapePositionToleranceScale0 = 0.5;
constexpr Real kShapePositionToleranceScaleN = 0.2;
constexpr Real kShapeRotationThreshold0 = 0.9998;
constexpr Real kShapeRotationThresholdN = 0.9999;
// p.Chaos.Collision.Manifold.Friction*PositionTolerance
constexpr float kFrictionExactTolerance = 0.2f;
constexpr float kFrictionNearTolerance = 1.0f;

Real max_abs_extent(const GeomRef& g)
{
    const Vec3 e = geom_bounds(g).extents();
    Real m = dm::abs(e.x);
    if (dm::abs(e.y) > m) m = dm::abs(e.y);
    if (dm::abs(e.z) > m) m = dm::abs(e.z);   // AGES-AXIS-OK: largest of the three extents
    return m;
}

bool is_quadratic(const GeomRef& g) { return g.type == GeomType::Sphere || g.type == GeomType::Capsule; }

// The shape with another margin: a box keeps its outer size.
GeomRef with_margin(const GeomRef& g, Real margin)
{
    GeomRef out = g;
    if (g.type == GeomType::Box) {
        const Vec3 half = g.p1 + Vec3(g.margin, g.margin, g.margin);
        if (margin > half.x) margin = half.x;
        if (margin > half.y) margin = half.y;
        if (margin > half.z) margin = half.z;   // AGES-AXIS-OK: smallest of the three half extents
        out.margin = margin;
        out.p1 = half - Vec3(margin, margin, margin);
        out.p0 = -out.p1;
    } else if (g.type == GeomType::Convex) {
        out.margin = margin;
    }
    return out;
}

// InitMarginsAndTolerances.
void margins_and_tolerance(GeomRef& g0, GeomRef& g1, bool dynamic0, bool dynamic1, Real& out_tolerance)
{
    const bool q0 = is_quadratic(g0), q1 = is_quadratic(g1);
    if (!q0 && !q1) {
        const Real size0 = max_abs_extent(g0), size1 = max_abs_extent(g1);
        out_tolerance = Real(0.1) * (size0 < size1 ? size0 : size1);
        const Real m0 = dynamic0 ? g0.margin : Real(0);
        const Real m1 = dynamic1 ? g1.margin : Real(0);
        if (m0 == 0) {
            g0 = with_margin(g0, 0);
            g1 = with_margin(g1, m1);
        } else if (m1 == 0) {
            g0 = with_margin(g0, m0);
            g1 = with_margin(g1, 0);
        } else {
            const Real m = m0 < m1 ? m0 : m1;
            g0 = with_margin(g0, m);
            g1 = with_margin(g1, m);
        }
    } else if (q0 && q1) {
        out_tolerance = Real(0.05) * (g0.radius < g1.radius ? g0.radius : g1.radius);
    } else if (q0) {
        out_tolerance = Real(0.05) * g0.radius;
        g1 = with_margin(g1, 0);
    } else {
        out_tolerance = Real(0.05) * g1.radius;
        g0 = with_margin(g0, 0);
    }
}

bool try_restore(Constraint& c, const RigidTransform3& tm0, const RigidTransform3& tm1)
{
    ConstraintHead& h = c.h;
    if (!(h.flags & kConstraintCanRestore)) return false;
    const Real position_tolerance = kContactPositionToleranceScale * h.collision_tolerance;
    const Real shape_tolerance =
        (h.num_points ? kShapePositionToleranceScaleN : kShapePositionToleranceScale0) * h.collision_tolerance;
    const Real rotation_threshold = h.num_points ? kShapeRotationThresholdN : kShapeRotationThreshold0;
    if (!(shape_tolerance > 0)) return false;
    const Vec3 d = (tm0.translation - tm1.translation) - h.last_pos_delta;
    if (dm::abs(d.x) > shape_tolerance || dm::abs(d.y) > shape_tolerance ||
        dm::abs(d.z) > shape_tolerance)   // AGES-AXIS-OK: component-wise nearly-zero test
        return false;
    const Rotation3 rot = tm0.rotation.inverse() * tm1.rotation;
    const Rotation3& last = h.last_rot_delta;
    if (!(rot.x * last.x + rot.y * last.y + rot.z * last.z + rot.w * last.w > rotation_threshold)) return false;
    if (!h.num_points) return true;

    const RigidTransform3 rel = tm0.get_relative_transform(tm1);
    const Real tolerance_sq = position_tolerance * position_tolerance;
    uint32_t active = h.num_points;
    for (uint32_t i = 0; i < h.num_points; ++i) {
        ManifoldPoint& p = c.points[i];
        if (p.flags & kPointDisabled) {
            --active;
            continue;
        }
        const Vec3 contact0_in1 = rel.transform_position_no_scale(Vec3(p.initial[0]));
        const Vec3 contact1 = Vec3(p.initial[1]);
        const Vec3 normal = Vec3(p.contact.shape_contact_normal);
        const Vec3 delta = contact0_in1 - contact1;
        const Real phi = Vec3::dot(delta, normal);
        const Vec3 lateral = delta - normal * phi;
        if (lateral.size_squared() < tolerance_sq) {
            p.contact.shape_contact_points[1] = Vec3f(contact0_in1 - normal * phi);
            p.contact.phi = float(phi);
            p.flags &= ~kPointInitialContact;
        } else {
            p.flags = (p.flags | kPointDisabled) & ~kPointInitialContact;
            --active;
        }
    }
    const uint32_t expected = h.num_points < 4 ? h.num_points : 4;
    return active >= expected;
}

// Reduce to kConstraintPoints: the deepest, then the farthest from those taken.
int32_t reduce_points(ContactPointf* points, int32_t count)
{
    int32_t deepest = 0;
    for (int32_t i = 1; i < count; ++i)
        if (points[i].phi < points[deepest].phi) deepest = i;
    ContactPointf swap = points[0];
    points[0] = points[deepest];
    points[deepest] = swap;
    for (int32_t taken = 1; taken < kConstraintPoints; ++taken) {
        int32_t best = taken;
        float best_distance = -1;
        for (int32_t i = taken; i < count; ++i) {
            float nearest = 3.0e38f;
            for (int32_t j = 0; j < taken; ++j) {
                const Vec3f d(points[i].shape_contact_points[1].x - points[j].shape_contact_points[1].x,
                              points[i].shape_contact_points[1].y - points[j].shape_contact_points[1].y,
                              points[i].shape_contact_points[1].z - points[j].shape_contact_points[1].z);
                const float sq = d.size_squared();
                if (sq < nearest) nearest = sq;
            }
            if (nearest > best_distance) {
                best_distance = nearest;
                best = i;
            }
        }
        swap = points[taken];
        points[taken] = points[best];
        points[best] = swap;
    }
    return kConstraintPoints;
}

// Rounds to the sort grid. A body that has blown up can give NaN or huge values,
// which must not reach the integer conversion.
int64_t grid_key(Real v)
{
    constexpr Real kLimit = 9.0e18;
    if (!(v > -kLimit)) return INT64_MIN;
    if (!(v < kLimit)) return INT64_MAX;
    return int64_t(v < 0 ? v - Real(0.5) : v + Real(0.5));
}

// ADAPT: Gauss-Seidel results depend on the order of the points, and the manifold
// generator's order follows the coordinate axes. Order them by where they are in
// the host's right/forward/up frame instead, so every axis convention solves the
// same physical sequence. Positions are compared on a 0.01 cm grid.
void order_points(const World& world, const RigidTransform3& tm1, ContactPointf* points, int32_t count)
{
    const Context& ctx = *world.ctx;
    int64_t keys[kConstraintPoints][3];
    for (int32_t i = 0; i < count; ++i) {
        const Vec3 at = tm1.transform_position_no_scale(Vec3(points[i].shape_contact_points[1]));
        const Vec3* frame[3] = {&ctx.right, &ctx.forward, &ctx.up};
        for (int a = 0; a < 3; ++a) keys[i][a] = grid_key(Vec3::dot(at, *frame[a]) * 100);
    }
    auto before = [&](int32_t a, int32_t b) {
        for (int k = 0; k < 3; ++k)
            if (keys[a][k] != keys[b][k]) return keys[a][k] < keys[b][k];
        return false;
    };
    for (int32_t i = 1; i < count; ++i) {
        for (int32_t j = i; j > 0 && before(j, j - 1); --j) {
            const ContactPointf point = points[j];
            points[j] = points[j - 1];
            points[j - 1] = point;
            for (int k = 0; k < 3; ++k) {
                const int64_t key = keys[j][k];
                keys[j][k] = keys[j - 1][k];
                keys[j - 1][k] = key;
            }
        }
    }
}

float distance_sq(const Vec3f& a, const Vec3f& b)
{
    const Vec3f d = a - b;
    return d.size_squared();
}

// FindSimpleSavedManifoldPoint / AssignSavedManifoldPoints.
void assign_saved(Constraint& c, bool quadratic0, bool quadratic1)
{
    const uint32_t n = c.h.num_saved;
    for (uint32_t i = 0; i < c.h.num_points; ++i) {
        ManifoldPoint& p = c.points[i];
        p.flags = (p.flags | kPointInitialContact) & ~(kPointHasAnchor | kPointInsideCone);
        p.anchor[0] = p.contact.shape_contact_points[0];
        p.anchor[1] = p.contact.shape_contact_points[1];
        if (!n) continue;
        float best = kFrictionNearTolerance * kFrictionNearTolerance;
        int32_t found = -1;
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t j = (i + k) % n;
            const float d0 = distance_sq(c.saved[j].points[0], p.contact.shape_contact_points[0]);
            const float d1 = distance_sq(c.saved[j].points[1], p.contact.shape_contact_points[1]);
            float d = d0 < d1 ? d0 : d1;
            if (quadratic0 && !quadratic1) d = d0;
            if (quadratic1 && !quadratic0) d = d1;
            if (d < kFrictionExactTolerance * kFrictionExactTolerance) {
                found = int32_t(j);
                break;
            }
            if (d < best) {
                best = d;
                found = int32_t(j);
            }
        }
        if (found >= 0) {
            p.anchor[0] = c.saved[found].points[0];
            p.anchor[1] = c.saved[found].points[1];
            p.flags = (p.flags | kPointHasAnchor) & ~kPointInitialContact;
        }
    }
}

float combine(Real a, Real b, int32_t mode)
{
    switch (mode) {
    case AGES_PHYS_COMBINE_MIN: return float(a < b ? a : b);
    case AGES_PHYS_COMBINE_MULTIPLY: return float(a * b);
    case AGES_PHYS_COMBINE_MAX: return float(a > b ? a : b);
    default: return float((a + b) * Real(0.5));
    }
}

void mix_materials(const World& world, Constraint& c, const Shape& s0, const Shape& s1)
{
    const int32_t face = c.h.num_points ? c.points[0].contact.face_index : -1;
    const Material& a = world.ctx->material_of(s0, face);
    const Material& b = world.ctx->material_of(s1, face);
    const int32_t fm = a.friction_combine > b.friction_combine ? a.friction_combine : b.friction_combine;
    const int32_t rm = a.restitution_combine > b.restitution_combine ? a.restitution_combine : b.restitution_combine;
    c.h.friction_dynamic = combine(a.friction, b.friction, fm);
    c.h.friction_static = combine(a.friction > a.static_friction ? a.friction : a.static_friction,
                                  b.friction > b.static_friction ? b.friction : b.static_friction, fm);
    c.h.restitution = combine(a.restitution, b.restitution, rm);
    c.h.restitution_threshold = kRestitutionThreshold;
    c.h.base_friction_impulse = combine(a.base_friction_impulse, b.base_friction_impulse, fm);
}

RigidTransform3 predicted_actor(const World& world, uint32_t slot)
{
    RigidTransform3 t;
    t.rotation = world.body_motion[slot].q;
    t.translation = world.body_motion[slot].p;
    return t;
}

void narrowphase(World& world, Constraint& c, ContactScratch* scratch)
{
    const BodyConfig& body0 = world.body_config[c.h.slot0];
    const BodyConfig& body1 = world.body_config[c.h.slot1];
    const Shape& s0 = body0.shapes[c.h.shape0];
    const Shape& s1 = body1.shapes[c.h.shape1];
    const RigidTransform3 tm0 = s0.local * predicted_actor(world, c.h.slot0);
    const RigidTransform3 tm1 = s1.local * predicted_actor(world, c.h.slot1);

    GeomRef g0 = s0.geom, g1 = s1.geom;
    margins_and_tolerance(g0, g1, world.is_dynamic(c.h.slot0), world.is_dynamic(c.h.slot1), c.h.collision_tolerance);

    if (!try_restore(c, tm0, tm1)) {
        ContactPointf points[kSinkCapacity];
        ManifoldSink sink = {points, kSinkCapacity, 0};
        ManifoldSettings settings = {};
        settings.cull_distance = c.h.cull_distance;
        settings.mesh_back_face_cull_tolerance = kBackFaceCullTolerance;
        settings.flags = kManifoldCullBackFaces;
        if ((body0.flags | body1.flags) & AGES_PHYS_BODY_SMOOTH_EDGES) settings.flags |= kManifoldSmoothEdges;
        generate_manifold(g0, tm0, g1, tm1, settings, &c.warm, scratch, sink);
        int32_t count = sink.count < kSinkCapacity ? sink.count : kSinkCapacity;
        if (count > kConstraintPoints) count = reduce_points(points, count);
        order_points(world, tm1, points, count);
        for (int32_t i = 0; i < count; ++i) {
            ManifoldPoint& p = c.points[i];
            memset(static_cast<void*>(&p), 0, sizeof(p));
            p.contact = points[i];
            p.contact._pad0 = 0;
            p.initial[0] = points[i].shape_contact_points[0];
            p.initial[1] = points[i].shape_contact_points[1];
            p.flags = kPointInitialContact;
        }
        c.h.num_points = uint32_t(count);
        c.h.last_pos_delta = tm0.translation - tm1.translation;
        c.h.last_rot_delta = tm0.rotation.inverse() * tm1.rotation;
        c.h.flags |= kConstraintCanRestore;
    }
    assign_saved(c, is_quadratic(g0), is_quadratic(g1));
    mix_materials(world, c, s0, s1);
}

bool body_pair_allowed(const World& world, uint32_t a, uint32_t b)
{
    if (a == b || world.is_disabled(a) || world.is_disabled(b)) return false;
    if (!world.is_dynamic(a) && !world.is_dynamic(b)) return false;
    const int32_t ga = world.body_config[a].collision_group;
    const int32_t gb = world.body_config[b].collision_group;
    if (ga == -1 || gb == -1 || (ga && gb && ga != gb)) return false;
    const uint64_t key = (uint64_t(a) << 32) | b;
    uint32_t lo = 0, hi = world.ignore_pairs.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (world.ignore_pairs[mid] < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < world.ignore_pairs.size() && world.ignore_pairs[lo] == key) return false;
    return !joints_collision_disabled(*world.joints, a, b);
}

bool shape_pair_allowed(const Shape& a, const Shape& b, bool& out_probe)
{
    const uint32_t solid = AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_PROBE;
    if (!(a.def.flags & solid) || !(b.def.flags & solid)) return false;
    out_probe = ((a.def.flags | b.def.flags) & AGES_PHYS_SHAPE_PROBE) != 0;
    const uint64_t mask_a = a.def.filter.block_mask | (out_probe ? a.def.filter.overlap_mask : 0);
    const uint64_t mask_b = b.def.filter.block_mask | (out_probe ? b.def.filter.overlap_mask : 0);
    return ((mask_a >> b.def.filter.channel) & 1) && ((mask_b >> a.def.filter.channel) & 1);
}

}  // namespace

bool ccd_pair_filter(const World& world, uint32_t slot0, uint32_t shape0, uint32_t slot1, uint32_t shape1)
{
    bool probe = false;
    return body_pair_allowed(world, slot0, slot1) &&
           shape_pair_allowed(world.body_config[slot0].shapes[shape0], world.body_config[slot1].shapes[shape1],
                              probe) &&
           !probe;
}

uint32_t constraint_allocate(CollisionState& state)
{
    uint32_t index;
    if (!state.free_list.empty()) {
        index = state.free_list.back();
        state.free_list.pop();
    } else {
        index = state.pool.size();
        if (!state.pool.resize(index + 1)) return kNoBody;
    }
    memset(static_cast<void*>(&state.pool[index]), 0, sizeof(Constraint));
    return index;
}

void constraint_release(World& world, uint32_t index)
{
    constraint_end_touching(world, world.collisions->pool[index]);
    world.collisions->free_list.push(index);
}

ages_result collision_detect(World& world, Real dt)
{
    CollisionState& state = *world.collisions;
    const ages_host_api* host = world.ctx->host.api();
    uint64_t t0 = host->time_ns ? host->time_ns(host->user) : 0;

    // ---- broadphase ----
    const uint32_t scratch_bytes = world.slot_count() * 16 + 65536;
    if (!state.pair_scratch.resize(scratch_bytes)) return AGES_ERR_OUT_OF_MEMORY;
    if (state.pairs.size() < 2 * world.bodies.size() + 64 && !state.pairs.resize(2 * world.bodies.size() + 64))
        return AGES_ERR_OUT_OF_MEMORY;
    uint64_t total = world.partition.collect_pairs(state.pairs.data(), state.pairs.size() / 2,
                                                   state.pair_scratch.data(), state.pair_scratch.size());
    if (total > state.pairs.size() / 2) {
        if (total > 0x3FFFFFFFu || !state.pairs.resize(uint32_t(total + total / 4) * 2)) return AGES_ERR_OUT_OF_MEMORY;
        total = world.partition.collect_pairs(state.pairs.data(), state.pairs.size() / 2, state.pair_scratch.data(),
                                              state.pair_scratch.size());
    }
    uint64_t t1 = host->time_ns ? host->time_ns(host->user) : 0;

    // ---- midphase: merge shape pairs with the constraints of the last substep ----
    // ADAPT: a body meets many others; its first shape's world bounds are computed
    // once per substep instead of once per pair (the same values).
    const uint32_t slots = world.slot_count();
    if (state.shape0_stamp.size() < slots) {
        const uint32_t was = state.shape0_stamp.size();
        if (!state.shape0_stamp.resize(slots) || !state.shape0_bounds.resize(slots)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = was; i < slots; ++i) state.shape0_stamp[i] = 0;
    }
    if (++state.bounds_stamp == 0) {
        for (uint32_t i = 0; i < state.shape0_stamp.size(); ++i) state.shape0_stamp[i] = 0;
        state.bounds_stamp = 1;
    }
    const auto shape_bounds = [&](uint32_t slot, uint32_t index, const Shape& shape, const RigidTransform3& actor) {
        if (index != 0) return geom_world_bounds(shape.geom, shape.local * actor);
        if (state.shape0_stamp[slot] != state.bounds_stamp) {
            state.shape0_bounds[slot] = geom_world_bounds(shape.geom, shape.local * actor);
            state.shape0_stamp[slot] = state.bounds_stamp;
        }
        return state.shape0_bounds[slot];
    };
    state.new_order.clear();
    state.work.clear();
    uint32_t old = 0;
    const uint32_t old_count = state.order.size();
    ages_result result = AGES_OK;
    // A constraint with no candidate pair stays while both its bodies rest.
    auto retire = [&](uint32_t index) {
        const ConstraintHead& h = state.pool[index].h;
        const bool resting = !body_is_active(world, h.slot0) && !body_is_active(world, h.slot1) &&
                             !world.is_disabled(h.slot0) && !world.is_disabled(h.slot1);
        if (!resting)
            constraint_release(world, index);
        else if (!state.new_order.push(index))
            result = AGES_ERR_OUT_OF_MEMORY;
    };

    for (uint64_t i = 0; i < total; ++i) {
        uint32_t a = uint32_t(state.pairs[uint32_t(2 * i)]);
        uint32_t b = uint32_t(state.pairs[uint32_t(2 * i + 1)]);
        if (a > b) {
            const uint32_t s = a;
            a = b;
            b = s;
        }
        if (!(body_is_active(world, a) || body_is_active(world, b))) continue;
        if (!body_pair_allowed(world, a, b)) continue;

        const BodyConfig& body0 = world.body_config[a];
        const BodyConfig& body1 = world.body_config[b];
        Real cull = world.config.cull_distance;
        if ((body0.flags | body1.flags) & AGES_PHYS_BODY_MACD)
            cull += (world.body_motion[a].v - world.body_motion[b].v).size() * dt;
        const RigidTransform3 actor0 = predicted_actor(world, a);
        const RigidTransform3 actor1 = predicted_actor(world, b);

        for (uint32_t s0 = 0; s0 < body0.shape_count; ++s0) {
            const Shape& shape0 = body0.shapes[s0];
            AABB3 bounds0 = shape_bounds(a, s0, shape0, actor0);
            bounds0.thicken(cull);
            for (uint32_t s1 = 0; s1 < body1.shape_count; ++s1) {
                const Shape& shape1 = body1.shapes[s1];
                ConstraintHead key = {};
                key.slot0 = a;
                key.slot1 = b;
                key.shape0 = s0;
                key.shape1 = s1;
                while (old < old_count && constraint_key_less(state.pool[state.order[old]].h, key))
                    retire(state.order[old++]);
                const bool existing = old < old_count && !constraint_key_less(key, state.pool[state.order[old]].h);

                bool probe = false;
                if (!shape_pair_allowed(shape0, shape1, probe) ||
                    !bounds0.intersects(shape_bounds(b, s1, shape1, actor1))) {
                    if (existing) constraint_release(world, state.order[old++]);
                    continue;
                }
                uint32_t index;
                if (existing) {
                    index = state.order[old++];
                    state.pool[index].h.flags &= ~kConstraintNew;
                } else {
                    index = constraint_allocate(state);
                    if (index == kNoBody) return AGES_ERR_OUT_OF_MEMORY;
                    ConstraintHead& h = state.pool[index].h;
                    h.slot0 = a;
                    h.slot1 = b;
                    h.shape0 = s0;
                    h.shape1 = s1;
                    h.sort_key = state.next_sort_key++;
                    h.flags = kConstraintNew;
                }
                ConstraintHead& h = state.pool[index].h;
                h.cull_distance = cull;
                h.flags &= ~(kConstraintProbe | kConstraintNotify);
                if (probe) h.flags |= kConstraintProbe;
                if ((shape0.def.flags | shape1.def.flags) & AGES_PHYS_SHAPE_NOTIFY) h.flags |= kConstraintNotify;
                if (!state.new_order.push(index) || !state.work.push(index)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }
    while (old < old_count) retire(state.order[old++]);
    if (result != AGES_OK) return result;

    // ---- narrowphase ----
    const uint32_t workers = phys_worker_count(world);
    uint64_t per_worker = contact_scratch_bytes(kScratchTriangles);
    per_worker = (per_worker + 63) & ~uint64_t(63);
    if (per_worker && !state.contact_scratch.resize(uint32_t(per_worker * workers))) return AGES_ERR_OUT_OF_MEMORY;
    phys_parallel_for(world, state.work.size(), kNarrowGrain, [&](uint32_t begin, uint32_t end, uint32_t worker) {
        ContactScratch* scratch =
            per_worker ? contact_scratch_init(state.contact_scratch.data() + per_worker * worker, per_worker) : nullptr;
        for (uint32_t i = begin; i < end; ++i) narrowphase(world, state.pool[state.work[i]], scratch);
    });

    // Drop pairs without points.
    uint32_t kept = 0;
    for (uint32_t i = 0; i < state.new_order.size(); ++i) {
        const uint32_t index = state.new_order[i];
        if (state.pool[index].h.num_points)
            state.new_order[kept++] = index;
        else
            constraint_release(world, index);
    }
    state.new_order.resize(kept);
    state.order.swap(state.new_order);

    if (host->time_ns) {
        world.stats.time_broadphase_ns += t1 - t0;
        world.stats.time_narrowphase_ns += host->time_ns(host->user) - t1;
    }
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
