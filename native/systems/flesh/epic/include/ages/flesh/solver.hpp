// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/XPBDCorotatedConstraints.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/XPBDCorotatedConstraints.cpp
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/ImplicitQRSVD.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GraphColoring.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Solver kernels of the flesh system: the contract between track A (implements,
// in epic/solver/) and tracks B and C (call). C++17, no exceptions, no RTTI, no
// std containers. Everything here works in metres, kilograms and seconds.
#ifndef AGES_FLESH_SOLVER_HPP
#define AGES_FLESH_SOLVER_HPP

#include "ages/ages_abi.h"
#include "ages/core/array.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace flesh {

// Row/column order is mathematical: m[row][col], vectors are columns, a*b applies
// b first. NOT Chaos PMatrix's operator order (DESIGN section 5).
struct Mat3 {
    float m[3][3];
};

Mat3 mat3_identity();
Mat3 mat3_mul(const Mat3& a, const Mat3& b);
Mat3 mat3_transpose(const Mat3& a);
Mat3 mat3_sub(const Mat3& a, const Mat3& b);
ages_vec3 mat3_mul_vec(const Mat3& a, ages_vec3 v);
float mat3_det(const Mat3& a);
bool mat3_inverse(const Mat3& a, Mat3* out); // false when singular
Mat3 mat3_cofactor(const Mat3& a);           // det(a) * inverse(a)^T, defined for singular a

// Edge matrix of a tet: column i = x[tet[i+1]] - x[tet[0]].
Mat3 tet_edges(const ages_vec3* x, const uint32_t tet[4]);

// f = rotation * stretch, with det(rotation) = +1 even when f is inverted.
void polar_decompose(const Mat3& f, Mat3* rotation, Mat3* stretch);

// Greedy colouring: two tets of one colour share no vertex with inv_mass > 0.
// order[i] = original tet index of the i-th tet; color_start has colour count + 1
// entries. Deterministic. False only when out of memory.
bool color_tets(Host host, const uint32_t (*tets)[4], uint32_t tet_count,
                const float* inv_mass, uint32_t vertex_count,
                Array<uint32_t>* order, Array<uint32_t>* color_start);

struct TetSet {
    uint32_t count;
    const uint32_t (*tets)[4];   // colour order
    const Mat3* dm_inv;          // current rest shape (muscles edit a per-instance copy)
    const float* rest_volume;    // > 0
    const float* mu;             // Pa
    const float* lambda;         // Pa
    const float* alpha_j;
    float* multipliers;          // 2 per tet: [2i] polar, [2i+1] determinant
    bool two_sided_volume;       // AGES_FLESH_PARAM_TWO_SIDED_VOLUME
};

struct Particles {
    ages_vec3* p;                // predicted position, edited by constraints
    const float* inv_mass;       // 0 = kinematic
    uint32_t count;
};

// Polar then determinant constraint for tets [begin, end). The caller keeps each
// call inside one colour when calls run concurrently.
void solve_tets(const TetSet& set, const Particles& particles, float dt, uint32_t begin, uint32_t end);

// Muscle rest-shape edit (ModifyDmInverseFromMuscleLength). fiber's first column
// is the fiber direction; length_ratio >= 1 returns dm_inv_rest unchanged.
Mat3 muscle_dm_inv(const Mat3& dm_inv_rest, const Mat3& fiber, float length_ratio, float contraction_volume_scale);
// Linear length-based activation (UpdateLengthBasedMuscleActivation without a
// curve): 0 at rest length or longer, 1 at `threshold` times the rest length.
float length_based_activation(float length_ratio, float threshold);
// Inflation (ModifyDmInverseSaveFromInflationVolumeScale), applied once at load.
Mat3 inflate_dm_inv(const Mat3& dm_inv_rest, const Mat3& fiber, float inflation_volume_scale);

// Global damping over one substep (CalculateGlobalDamping at 60 Hz): `damping`
// is the fraction of velocity removed per 1/60 s. The predicted position is
// x + v * integrated; v is then multiplied by pow_dt.
struct DampingStep {
    float pow_dt;
    float integrated;
};
DampingStep global_damping(float damping, float dt);

// Blends dynamic velocities toward the body's rigid motion (FPerParticleDampVelocity,
// centre of mass space). coefficient in [0, 1].
void damp_local(const ages_vec3* x, ages_vec3* v, const float* inv_mass, uint32_t count, float coefficient);

// Removes up to max_correction of the tangential displacement (*p - x) of a
// contact with unit normal n (ApplyFriction with a collider at rest).
void apply_friction(ages_vec3* p, ages_vec3 x, ages_vec3 n, float max_correction);

} // namespace flesh
} // namespace ages

#endif
