// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GJK.h, EPA.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_GJK_HPP
#define AGES_PHYS_CORE_GJK_HPP

#include "gjk_warm_start.hpp"
#include "support.hpp"

namespace ages {
namespace phys {
namespace core {

// Rigid transform taking B's space into A's space.
struct RelativeXf {
    Rotation3 q;
    Vec3 t;
    Vec3 point(const Vec3& p) const { return q.rotate_vector(p) + t; }
    Vec3 inverse_point(const Vec3& p) const { return q.unrotate_vector(p - t); }
};

// Closest or deepest features of two margin shapes, all in A's space.
struct GjkResult {
    Real phi;          // signed separation of the surfaces (negative: penetrating)
    Vec3 normal;       // unit, from A towards B
    Vec3 point_a;      // on A's surface
    Vec3 point_b;      // on B's surface
    int32_t vertex_a;  // last support vertex ids
    int32_t vertex_b;
};

// Signed distance by GJK, with EPA when the cores overlap. thickness is added to
// A's margin. warm may be null.
void gjk_penetration(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Real thickness,
                     GjkResult& out, GjkWarmStart* warm = nullptr);

struct GjkCastHit {
    Real time;         // along dir; <= 0 on initial overlap (negative depth when mtd asked)
    Vec3 normal;       // unit, surface normal of A towards B (A's space)
    Vec3 position;     // on A's surface (A's space)
    bool initial_overlap;
};

// Move B from xf along the unit direction dir (A's space) and find the first touch
// with A, within length (GJKRaycast2, by conservative advancement).
bool gjk_cast(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Vec3& dir, Real length,
              Real thickness, bool compute_mtd, GjkCastHit& out);

// EPA on two overlapping cores, seeded with a GJK simplex. out_depth >= 0 and
// out_normal points from A towards B. False if no polytope could be built.
struct Simplex;
bool epa(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Simplex& seed, Real& out_depth,
         Vec3& out_normal, Vec3& out_a, Vec3& out_b);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
