// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/SoftsEvolution.h,
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothingSimulationSolver.h,
//   ChaosClothingSimulationCloth.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// One cloth instance: one soft-body group of 5.9's FEvolution with its own
// particle arrays, plus the per-cloth state of FClothingSimulationCloth.
#ifndef AGES_CLOTH_INSTANCE_HPP
#define AGES_CLOTH_INSTANCE_HPP

#include "ages/cloth/solver.hpp"
#include "ages/core/array.hpp"

#include "asset_view.hpp"
#include "epic/constraints/constraints.hpp"

namespace ages {
namespace cloth {

// 5.9 simulates in a scaled space (LocalSpaceScale): particles stay in unscaled
// component units, world = local space location + scale * solver. The component
// scale is uniform and positive; anything else reads its first factor.
inline Real solver_scale(const RigidTransform3& component_to_world)
{
    const Real s = component_to_world.scale.x;   // AGES-AXIS-OK: uniform solver geometry scale
    return s > Real(1.e-6) ? s : Real(1);
}

struct InstanceCollision;
struct Runtime;   // AGES: runtime pins and tearing (src/runtime.hpp)

struct Instance {
    Host host;

    // Particles (particles.hpp views over these).
    Array<Vec3> x, v, v_prev;
    Array<PAndInvM> p_inv_m;
    Array<Real> m, inv_m;
    Array<Vec3> normals, old_animation_positions, animation_positions, interpolated_animation_positions;
    Array<Vec3> old_animation_normals, animation_normals, interpolated_animation_normals, animation_velocities;

    // What the instance simulates. The pointed-to objects outlive the instance.
    const LodView* lod = nullptr;
    const AssetView* asset = nullptr;            // null (solver tests): the sim mesh follows the component rigidly
    const ages_cloth_config* config = nullptr;
    const uint32_t* bone_map = nullptr;          // asset bone -> instance bone
    InstanceCollision* collision = nullptr;      // null: no collision
    Runtime* runtime = nullptr;                  // AGES: null = no runtime pins or tearing
    ClothConstraints constraints;
    Array<SkinMatrix> skin;                      // sized on MAIN to the asset's bone count

    // Reference space and frame state that persists between steps.
    RigidTransform3 reference_transform = RigidTransform3::identity();   // world, unit scale
    Vec3 applied_velocity;                       // world, cm/s
    Vec3 applied_angular_velocity;               // world, rad/s
    Real smoothed_dt = Real(1.0 / 30.0);         // 5.9 time-step smoothing

    // Last step's results (instance_info, instance_read_particles, bounds).
    uint32_t state_flags = 0;                    // AGES_CLOTH_STATE_* of the last step
    int32_t iterations_used = 0;
    int32_t substeps_used = 0;
    int32_t kinematic_count = 0;
    uint32_t has_state = 0;                      // 0 until the first step
    uint32_t reset_requested = 0;
    double time = 0;                             // simulated seconds
    AABB3 bounds{Vec3(0), Vec3(0)};              // solver space
    Vec3 local_space_location;                   // solver origin in world space (cm, not scaled)
    RigidTransform3 component_to_world = RigidTransform3::identity();

    explicit Instance(Host h)
        : host(h), x(h), v(h), v_prev(h), p_inv_m(h), m(h), inv_m(h), normals(h), old_animation_positions(h),
          animation_positions(h), interpolated_animation_positions(h), old_animation_normals(h),
          animation_normals(h), interpolated_animation_normals(h), animation_velocities(h), skin(h)
    {
    }

    int32_t particle_count() const { return int32_t(x.size()); }

    // Sizes every particle array to `count` (zeroed). MAIN only.
    bool resize_particles(uint32_t count);
    ParticlesRange particles();
};

// Sizes the particle arrays for `lod`, starts from its reference pose and builds the
// constraints. `lod` and `config` are kept by pointer. MAIN only.
ages_result instance_init(Instance& inst, const LodView& lod, const ages_cloth_config& config);
void instance_request_reset(Instance& inst);   // the next step starts from the animation pose
uint64_t instance_state_bytes(const Instance& inst);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_INSTANCE_HPP
