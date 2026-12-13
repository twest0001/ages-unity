// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDStiffness.h, PBDWeightMap.h, PBDSpringConstraints*.h, XPBDSpringConstraints.h, SoftsSpring.h,
//   PBDAxialSpringConstraints*.h, XPBDAxialSpringConstraints.h, XPBDBendingConstraints.cpp, PBDLongRangeConstraints*.h, PBDSphericalConstraint.h, PBDAnimDriveConstraint.h,
//   PerParticleDampVelocity.h, VelocityField.h and their .cpp files;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothConstraints.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The non-collision constraints and forces of one instance. AGES changes: the 5.9
// constraint classes are plain structs, the lookup tables are rebuilt from the
// current config each substep, and parallel loops run through parallel_chunks.
// AGES addition: each set carries an optional per-constraint `off` mask (empty = all on)
// that tearing (src/runtime.cpp) fills; a constraint with off[c] != 0 is skipped.
#ifndef AGES_CLOTH_CONSTRAINTS_HPP
#define AGES_CLOTH_CONSTRAINTS_HPP

#include "ages/cloth/solver.hpp"
#include "ages/core/array.hpp"
#include "ages/epic/ages_cloth_config.h"

#include "asset_view.hpp"

namespace ages {
namespace cloth {

constexpr int32_t kTableSize = 16;              // FPBDStiffness::DefaultTableSize
constexpr int32_t kParallelConstraintCount = 100;

// Per-constraint (or per-particle) index into a 16-entry table; empty = no weight map.
struct WeightIndices {
    Array<uint8_t> idx;
};
struct Table {
    Real v[kTableSize];
    Real at(const WeightIndices& w, int32_t i) const { return w.idx.size() ? v[w.idx[uint32_t(i)]] : v[0]; }
};

struct SpringSet {
    Array<int32_t> pairs;          // colour by colour
    Array<int32_t> offsets;        // colour c is [offsets[c], offsets[c + 1])
    Array<Real> dists;
    Array<Real> lambdas;           // XPBD only
    WeightIndices weights;
    Array<uint8_t> off;            // AGES: empty, or one byte per constraint (torn = 1)
    int32_t count() const { return int32_t(dists.size()); }
};

struct AreaSet {
    Array<int32_t> tris;           // 3 per constraint, colour by colour
    Array<int32_t> offsets;
    Array<Real> barys, dists;
    Array<Real> lambdas;           // XPBD only
    WeightIndices weights;
    Array<uint8_t> off;            // AGES: as SpringSet::off
    int32_t count() const { return int32_t(dists.size()); }
};

struct BendingSet {                // dihedral elements: shared edge (0, 1), opposite points (2, 3)
    Array<int32_t> quads;          // 4 per constraint, colour by colour
    Array<int32_t> offsets;
    Array<Real> rest;              // rest angles, radians
    Array<Real> rest_sin, rest_cos; // sin and cos of each rest angle
    Array<Real> buckle_cos;        // cos of the angle past which a fold buckles, for buckle_ratio
    Real buckle_ratio = -1;
    Array<uint8_t> buckled;        // decided at the start of each substep
    Array<Real> lambdas;           // XPBD only
    WeightIndices stiffness, buckling_stiffness;
    Array<uint8_t> off;            // AGES: as SpringSet::off
    int32_t count() const { return int32_t(rest.size()); }
};

struct ClothConstraints {
    BendingSet elements;           // used instead of `bending` when the config asks for elements
    SpringSet edge, bending;
    AreaSet area;
    WeightIndices tether_stiffness, tether_scale;
    WeightIndices anim_stiffness, anim_damping;
    WeightIndices drag, lift, outer_drag, outer_lift, pressure;
    uint32_t xpbd = 0;
    const uint8_t* torn_triangles = nullptr;   // AGES: per sim triangle, set by tearing; torn ones get no wind force
    void init(Host host);
};

// MAIN only: builds every set for `lod` with the reference pose and inverse masses.
bool constraints_build(Host host, const LodView& lod, const ages_cloth_config& config, ClothConstraints& out);

// External forces: gravity plus wind drag, lift and pressure into the velocity.
void external_forces_apply(const ClothConstraints& c, const LodView& lod, const ages_cloth_config& config,
                           ParticlesRange& p, const Vec3& gravity, const Vec3& wind_velocity, Real wind_density, Real dt,
                           Real component_scale = 1);
void local_damping_apply(ParticlesRange& p, Real coefficient);
void global_damping_step(ParticlesRange& p, Real damping, Real solver_frequency, Real dt);

// Once per substep, before the iterations.
void tethers_apply(const ClothConstraints& c, const LodView& lod, const ages_cloth_config& config, ParticlesRange& p,
                   const Parallel& par, Real dt, int32_t iterations);
void constraints_begin_substep(ClothConstraints& c, const ages_cloth_config& config, const ParticlesRange& p);
// One PBD iteration: edge springs, bending, area, max distance, backstop, anim drive.
void constraints_iterate(ClothConstraints& c, const LodView& lod, const ages_cloth_config& config, ParticlesRange& p,
                         const Parallel& par, Real dt, int32_t iterations);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_CONSTRAINTS_HPP
