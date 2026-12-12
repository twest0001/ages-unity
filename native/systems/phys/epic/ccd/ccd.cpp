// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/CCDUtilities.cpp
//           (FCCDManager::ApplyCCD, ApplyIslandSweptConstraints2, UpdateParticleSweptConstraints,
//           ProjectCCD, FCCDHelpers::DeltaExceedsThreshold)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: see ccd.hpp. Islands are not needed with one iteration: contacts are taken
// in one global time-of-impact order (ties by body slots and shape indices).
#include "ccd.hpp"

#include "../solver/collision_state.hpp"

namespace ages {
namespace phys {
namespace {

// 5.9 CVar defaults (p.Chaos.CCD.*, p.Chaos.Collision.CCD.*).
constexpr Real kEnableThresholdBoundsScale = 0.4;
constexpr Real kAllowedDepthBoundsScale = 0.2;
constexpr int32_t kCorrectionIterations = 4;
constexpr Real kCorrectionPhiToleranceScale = 0.02;
constexpr Real kNoExtent = 1.0e30;

struct Candidate {
    uint32_t slot0, slot1, shape0, shape1;   // slot0 < slot1
    Real toi;
    Vec3 normal;                             // world, from body 1 towards body 0
    int32_t hit, used;
};

bool is_triangle_geom(const GeomRef& g) { return g.type == GeomType::TriangleMesh || g.type == GeomType::HeightField; }
bool has_ccd(const World& w, uint32_t s) { return w.is_dynamic(s) && (w.body_config[s].flags & AGES_PHYS_BODY_CCD); }
bool is_swept(const World& w, uint32_t s) { return (w.body_status[s].bits & kBodyCcdSwept) != 0; }

// Linear motion of a body this substep (V * dt); zero for statics and resting bodies.
Vec3 body_move(const World& w, uint32_t s, Real dt)
{
    if (w.is_awake(s) || w.is_moving_kinematic(s)) return w.body_motion[s].v * dt;
    return Vec3();
}

RigidTransform3 actor_at(const World& w, uint32_t s, const Vec3& position)
{
    RigidTransform3 t;
    t.rotation = w.body_motion[s].q;
    t.translation = position;
    return t;
}

// CCDAxisThreshold, mode 2: per axis the thinnest shape bound, in actor space.
// Triangle surfaces have no thickness and do not count.
bool axis_extent(const World& w, uint32_t s, Vec3& out)
{
    const BodyConfig& body = w.body_config[s];
    out = Vec3(kNoExtent, kNoExtent, kNoExtent);
    bool any = false;
    for (uint32_t i = 0; i < body.shape_count; ++i) {
        const Shape& shape = body.shapes[i];
        if (is_triangle_geom(shape.geom)) continue;
        const AABB3 b = geom_world_bounds(shape.geom, shape.local);
        for (int32_t k = 0; k < 3; ++k) {
            const Real e = b.max[k] - b.min[k];
            if (e < out[k]) out[k] = e;
        }
        any = true;
    }
    return any;
}

Real thinnest(const Vec3& v)
{
    Real m = v.x;
    if (v.y < m) m = v.y;
    if (v.z < m) m = v.z;   // AGES-AXIS-OK: smallest of the three extents
    return m;
}

bool exceeds(const Vec3& local_delta, const Vec3& threshold)
{
    for (int32_t k = 0; k < 3; ++k)
        if (__builtin_fabs(local_delta[k]) > threshold[k] * kEnableThresholdBoundsScale) return true;
    return false;
}

// FCCDHelpers::DeltaExceedsThreshold for a pair, in body 0's space.
bool pair_exceeds(const World& w, uint32_t s0, uint32_t s1, Real dt)
{
    Vec3 t0, t1;
    const bool have0 = axis_extent(w, s0, t0);
    const bool have1 = axis_extent(w, s1, t1);
    if (!have0 && !have1) return false;
    const Rotation3& q0 = w.body_motion[s0].q;
    if (have1) {
        const Vec3 r = (q0.inverse() * w.body_motion[s1].q).rotate_vector(t1);
        for (int32_t k = 0; k < 3; ++k)
            if (__builtin_fabs(r[k]) < t0[k]) t0[k] = __builtin_fabs(r[k]);
    }
    return exceeds(q0.unrotate_vector(body_move(w, s1, dt) - body_move(w, s0, dt)), t0);
}

// Smallest extent of the pair: sets the depth left for the solver.
Real pair_size(const World& w, uint32_t s0, uint32_t s1)
{
    Vec3 t;
    Real size = kNoExtent;
    if (axis_extent(w, s0, t)) size = thinnest(t);
    if (axis_extent(w, s1, t) && thinnest(t) < size) size = thinnest(t);
    return size < kNoExtent ? size : Real(0);
}

// Time of impact of a candidate over [from, 1] of the substep. A body that was
// already rewound stays at its position.
void sweep(const World& w, Candidate& c, Real from, Real dt)
{
    c.hit = 0;
    const uint32_t slots[2] = {c.slot0, c.slot1};
    const uint32_t shapes[2] = {c.shape0, c.shape1};
    const Shape* shape[2];
    Vec3 move[2];
    for (int32_t i = 0; i < 2; ++i) {
        shape[i] = &w.body_config[slots[i]].shapes[shapes[i]];
        move[i] = is_swept(w, slots[i]) ? Vec3() : body_move(w, slots[i], dt);
    }
    const int32_t a = is_triangle_geom(shape[0]->geom) ? 1 : 0;   // the mover must be convex
    const int32_t b = 1 - a;
    if (is_triangle_geom(shape[a]->geom)) return;

    const RigidTransform3 a_end = shape[a]->local * actor_at(w, slots[a], w.body_motion[slots[a]].p);
    const RigidTransform3 b_tm = shape[b]->local * actor_at(w, slots[b], w.body_motion[slots[b]].p);
    RigidTransform3 a_start = a_end;
    a_start.translation -= (move[a] - move[b]) * (Real(1) - from);

    const Real size = pair_size(w, c.slot0, c.slot1);
    ContactPoint point;
    Real toi = 0;
    if (!generate_swept_contact(shape[a]->geom, a_start, a_end, shape[b]->geom, b_tm,
                                size * kEnableThresholdBoundsScale, size * kAllowedDepthBoundsScale, point, toi))
        return;
    c.toi = from + (Real(1) - from) * toi;
    const Vec3 n = b_tm.rotation.rotate_vector(Vec3(point.shape_contact_normal));
    c.normal = a == 0 ? n : -n;
    c.hit = 1;
}

struct Collector {
    World* world;
    Array<uint64_t>* pairs;
    uint32_t mover;
    bool failed;
};

VisitResult collect(void* user, uint64_t user_data, const AABB3&)
{
    Collector& c = *static_cast<Collector*>(user);
    const uint32_t other = uint32_t(user_data);
    if (other == c.mover) return VisitResult::Continue;
    const uint32_t lo = other < c.mover ? other : c.mover;
    const uint32_t hi = other < c.mover ? c.mover : other;
    if (!has_ccd(*c.world, lo) && !has_ccd(*c.world, hi)) return VisitResult::Continue;
    if (!c.pairs->push((uint64_t(lo) << 32) | hi)) {
        c.failed = true;
        return VisitResult::Stop;
    }
    return VisitResult::Continue;
}

void sift_down(uint64_t* v, uint32_t root, uint32_t n)
{
    for (;;) {
        uint32_t child = 2 * root + 1;
        if (child >= n) return;
        if (child + 1 < n && v[child] < v[child + 1]) ++child;
        if (!(v[root] < v[child])) return;
        const uint64_t t = v[root];
        v[root] = v[child];
        v[child] = t;
        root = child;
    }
}

void sort_keys(uint64_t* v, uint32_t n)
{
    for (uint32_t i = n / 2; i-- > 0;) sift_down(v, i, n);
    for (uint32_t end = n; end > 1; --end) {
        const uint64_t t = v[0];
        v[0] = v[end - 1];
        v[end - 1] = t;
        sift_down(v, 0, end - 1);
    }
}

// FCCDManager::ClipParticleP: rewind a dynamic body to the time of impact.
void rewind(World& w, uint32_t slot, uint32_t other, const Candidate& c, Real dt)
{
    BodyMotion& m = w.body_motion[slot];
    m.p -= body_move(w, slot, dt) * (Real(1) - c.toi);
    // A fast kinematic carries the body along the contact normal for the rest of the step.
    if (w.is_moving_kinematic(other)) {
        Vec3 extent;
        const Vec3 move = body_move(w, other, dt);
        if (axis_extent(w, other, extent) && exceeds(w.body_motion[other].q.unrotate_vector(move), extent))
            m.p += c.normal * Vec3::dot(move * (Real(1) - c.toi), c.normal);
    }
    w.body_status[slot].bits |= kBodyCcdSwept;
}

bool can_rewind(const World& w, uint32_t s) { return w.is_awake(s) && !is_swept(w, s); }

}  // namespace

ages_result ccd_apply(World& world, Real dt)
{
    if (world.config.flags & AGES_PHYS_WORLD_NO_CCD) return AGES_OK;
    bool any = false;
    for (uint32_t i = 0; i < world.bodies.size() && !any; ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        any = has_ccd(world, slot) && world.is_awake(slot);
    }
    if (!any) return AGES_OK;

    // Movers: bodies fast enough to matter. Their partition bounds are stretched over
    // the whole substep first, so that two movers find each other.
    const Host host = world.ctx->host;
    Array<uint32_t> movers(host, AGES_MEM_GENERAL);
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (world.is_disabled(slot) || !(world.is_awake(slot) || world.is_moving_kinematic(slot))) continue;
        Vec3 extent;
        if (!axis_extent(world, slot, extent)) continue;
        const Vec3 move = body_move(world, slot, dt);
        // Half the threshold: two bodies slower than this cannot exceed it together.
        if (!exceeds(world.body_motion[slot].q.unrotate_vector(move) * Real(2), extent)) continue;
        if (!movers.push(slot)) return AGES_ERR_OUT_OF_MEMORY;
        AABB3 swept = world.body_bounds[slot];
        swept.min += move;
        swept.max += move;
        world.body_bounds[slot].grow_to_include(swept);
        body_sync_partition(world, slot);
    }
    if (movers.empty()) return AGES_OK;

    Array<uint64_t> pairs(host, AGES_MEM_GENERAL);
    Collector collector = {&world, &pairs, 0, false};
    OverlapVisitor visitor = {&collector, collect};
    for (uint32_t i = 0; i < movers.size(); ++i) {
        collector.mover = movers[i];
        world.partition.overlap(world.body_bounds[movers[i]], visitor);
        if (collector.failed) return AGES_ERR_OUT_OF_MEMORY;
    }
    sort_keys(pairs.data(), pairs.size());

    Array<Candidate> candidates(host, AGES_MEM_GENERAL);
    for (uint32_t i = 0; i < pairs.size(); ++i) {
        if (i && pairs[i] == pairs[i - 1]) continue;
        const uint32_t s0 = uint32_t(pairs[i] >> 32), s1 = uint32_t(pairs[i]);
        if (!pair_exceeds(world, s0, s1, dt)) continue;
        for (uint32_t a = 0; a < world.body_config[s0].shape_count; ++a) {
            for (uint32_t b = 0; b < world.body_config[s1].shape_count; ++b) {
                if (!ccd_pair_filter(world, s0, a, s1, b)) continue;
                Candidate c = {};
                c.slot0 = s0;
                c.slot1 = s1;
                c.shape0 = a;
                c.shape1 = b;
                sweep(world, c, 0, dt);
                if (!candidates.push(c)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }

    // ApplyIslandSweptConstraints2: earliest impact first; each body is rewound once.
    for (;;) {
        int32_t next = -1;
        for (uint32_t i = 0; i < candidates.size(); ++i) {
            const Candidate& c = candidates[i];
            if (c.used || !c.hit || c.toi > 1) continue;
            if (!can_rewind(world, c.slot0) && !can_rewind(world, c.slot1)) continue;
            if (next < 0 || c.toi < candidates[uint32_t(next)].toi) next = int32_t(i);
        }
        if (next < 0) break;
        Candidate& c = candidates[uint32_t(next)];
        c.used = 1;
        const bool move0 = can_rewind(world, c.slot0);
        const bool move1 = can_rewind(world, c.slot1);
        if (move0) rewind(world, c.slot0, c.slot1, c, dt);
        if (move1) rewind(world, c.slot1, c.slot0, c, dt);
        // UpdateParticleSweptConstraints: sweep the others again from here.
        for (uint32_t i = 0; i < candidates.size(); ++i) {
            Candidate& o = candidates[i];
            if (o.used) continue;
            const bool touched = (move0 && (o.slot0 == c.slot0 || o.slot1 == c.slot0)) ||
                                 (move1 && (o.slot0 == c.slot1 || o.slot1 == c.slot1));
            if (touched && (can_rewind(world, o.slot0) || can_rewind(world, o.slot1))) sweep(world, o, c.toi, dt);
        }
    }
    return AGES_OK;
}

void ccd_project(World& world, Real dt)
{
    CollisionState& state = *world.collisions;
    bool any = false;
    for (uint32_t i = 0; i < world.bodies.size() && !any; ++i) any = is_swept(world, world.bodies.index_at(i));
    if (!any) return;

    // ProjectCCD order: contacts with non-CCD dynamics first, with statics and
    // kinematics last, so that those win.
    auto category = [&world](uint32_t s0, uint32_t s1) -> int32_t {
        const uint32_t slots[2] = {s0, s1};
        for (uint32_t s : slots)
            if (!(world.body_config[s].flags & AGES_PHYS_BODY_CCD) && world.is_dynamic(s)) return 0;
        for (uint32_t s : slots)
            if (!(world.body_config[s].flags & AGES_PHYS_BODY_CCD) && !world.is_dynamic(s)) return 2;
        return 1;
    };

    for (int32_t iteration = 0; iteration < kCorrectionIterations; ++iteration) {
        bool solved = true;
        for (int32_t pass = 0; pass < 3; ++pass) {
            for (uint32_t i = 0; i < state.order.size(); ++i) {
                const Constraint& constraint = state.pool[state.order[i]];
                const ConstraintHead& h = constraint.h;
                if ((h.flags & kConstraintProbe) || !h.num_points) continue;
                if (!is_swept(world, h.slot0) && !is_swept(world, h.slot1)) continue;
                if (!has_ccd(world, h.slot0) && !has_ccd(world, h.slot1)) continue;
                if (category(h.slot0, h.slot1) != pass) continue;

                BodyMotion& m0 = world.body_motion[h.slot0];
                BodyMotion& m1 = world.body_motion[h.slot1];
                const RigidTransform3 tm0 = world.body_config[h.slot0].shapes[h.shape0].local *
                                            actor_at(world, h.slot0, m0.p);
                const RigidTransform3 tm1 = world.body_config[h.slot1].shapes[h.shape1].local *
                                            actor_at(world, h.slot1, m1.p);
                // UpdateManifoldContacts: phi of the stored points at the new poses.
                Real phi = kNoExtent, target = 0;
                Vec3 normal;
                for (uint32_t k = 0; k < h.num_points; ++k) {
                    const ManifoldPoint& p = constraint.points[k];
                    if (p.flags & kPointDisabled) continue;
                    const Vec3 n = tm1.rotation.rotate_vector(Vec3(p.contact.shape_contact_normal));
                    const Vec3 d = tm0.transform_position_no_scale(Vec3(p.contact.shape_contact_points[0])) -
                                   tm1.transform_position_no_scale(Vec3(p.contact.shape_contact_points[1]));
                    const Real point_phi = Vec3::dot(d, n);
                    if (point_phi < phi) {
                        phi = point_phi;
                        normal = n;
                        target = Real(p.target_phi);
                    }
                }
                const Real tolerance =
                    kCorrectionPhiToleranceScale * kAllowedDepthBoundsScale * pair_size(world, h.slot0, h.slot1);
                if (!(phi < target - tolerance)) continue;
                solved = false;

                const bool dynamic0 = world.is_dynamic(h.slot0), dynamic1 = world.is_dynamic(h.slot1);
                const Real bias0 = !dynamic0 ? Real(0) : (!dynamic1 ? Real(1) : Real(0.5));
                const Real bias1 = Real(1) - bias0;
                Real vn = Vec3::dot(m0.v - m1.v, normal);
                if (vn > 0) vn = 0;
                if (bias0 > 0) {
                    m0.p += normal * (-bias0 * phi);
                    m0.v -= normal * (bias0 * vn);
                }
                if (bias1 > 0) {
                    m1.p += normal * (bias1 * phi);
                    m1.v += normal * (bias1 * vn);
                }
            }
        }
        if (solved) break;
    }

    for (uint32_t i = 0; i < world.bodies.size(); ++i)
        world.body_status[world.bodies.index_at(i)].bits &= ~kBodyCcdSwept;
    (void)dt;
}

}  // namespace phys
}  // namespace ages
