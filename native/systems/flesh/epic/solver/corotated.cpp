// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/XPBDCorotatedConstraints.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/XPBDCorotatedConstraints.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// XPBD fixed corotated constraints [Stomakhin et al. 2012] for one tet at a time
// (ApplyInSerial: GetPolarDelta, apply, GetDeterminantDelta, apply). Changed:
// Mat3 in mathematical order, SI units, no metric recording, guards for
// zero stiffness, volume and denominator, optional two-sided volume constraint.
#include "ages/flesh/solver.hpp"

#include "src/fmath.hpp"

namespace ages {
namespace flesh {
namespace {

constexpr float kTolerance = 1e-3f; // dimensionless
// 1 / UE_SMALL_NUMBER in UE's stiffness unit (kg/(cm s^2) = 100 Pa).
constexpr float kRigidStiffnessPa = 1e10f;

// grad[1..3] = columns of a; grad[0] = minus their sum.
void vertex_gradients(const Mat3& a, ages_vec3 grad[4])
{
    for (int k = 0; k < 3; ++k) grad[k + 1] = ages_vec3{a.m[0][k], a.m[1][k], a.m[2][k]};
    grad[0] = ages_vec3{-(a.m[0][0] + a.m[0][1] + a.m[0][2]),
                        -(a.m[1][0] + a.m[1][1] + a.m[1][2]),
                        -(a.m[2][0] + a.m[2][1] + a.m[2][2])};
}

// One XPBD update of constraint value c with the given compliance.
void apply(const Particles& particles, const uint32_t tet[4], const ages_vec3 grad[4],
           float c, float compliance, float* multiplier)
{
    float den = compliance;
    for (int k = 0; k < 4; ++k) {
        const ages_vec3 g = grad[k];
        den += particles.inv_mass[tet[k]] * (g.x * g.x + g.y * g.y + g.z * g.z);
    }
    if (!(den > 0.0f)) return;
    const float delta = (-c - compliance * *multiplier) / den;
    *multiplier += delta;
    for (int k = 0; k < 4; ++k) {
        // Kinematic vertices are shared by tets of one colour: never write them.
        if (particles.inv_mass[tet[k]] == 0.0f) continue;
        const float s = particles.inv_mass[tet[k]] * delta;
        ages_vec3& p = particles.p[tet[k]];
        p.x += grad[k].x * s;
        p.y += grad[k].y * s;
        p.z += grad[k].z * s;
    }
}

void solve_polar(const TetSet& set, const Particles& particles, float dt, uint32_t e)
{
    const float mu = set.mu[e];
    if (!(mu > 0.0f)) return;
    const Mat3 dm_inv = set.dm_inv[e];
    const Mat3 fe = mat3_mul(tet_edges(particles.p, set.tets[e]), dm_inv);
    Mat3 re, se;
    polar_decompose(fe, &re, &se);
    const float scale = pow_pos(set.alpha_j[e], 1.0f / 3.0f);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) re.m[i][j] *= scale;
    const Mat3 d = mat3_sub(fe, re);
    float c = 0.0f;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) c += d.m[i][j] * d.m[i][j];
    c = fsqrt(c);
    if (c < kTolerance) return;
    Mat3 a = mat3_mul(d, mat3_transpose(dm_inv));
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) a.m[i][j] /= c;
    ages_vec3 grad[4];
    vertex_gradients(a, grad);
    const float compliance = mu > kRigidStiffnessPa ? 0.0f : 1.0f / (dt * dt * mu * set.rest_volume[e]);
    apply(particles, set.tets[e], grad, c, compliance, &set.multipliers[2 * e]);
}

void solve_determinant(const TetSet& set, const Particles& particles, float dt, uint32_t e)
{
    const float lambda = set.lambda[e];
    if (!(lambda > 0.0f)) return;
    const Mat3 dm_inv = set.dm_inv[e];
    const Mat3 fe = mat3_mul(tet_edges(particles.p, set.tets[e]), dm_inv);
    const float c = mat3_det(fe) - set.alpha_j[e];
    // 5.9 corrects only expansion past alpha_j; two_sided_volume also resists
    // compression.
    if ((set.two_sided_volume ? fabsolute(c) : c) < kTolerance) return;
    ages_vec3 grad[4];
    vertex_gradients(mat3_mul(mat3_cofactor(fe), mat3_transpose(dm_inv)), grad);
    const float compliance = lambda > kRigidStiffnessPa ? 0.0f : 2.0f / (dt * dt * lambda * set.rest_volume[e]);
    apply(particles, set.tets[e], grad, c, compliance, &set.multipliers[2 * e + 1]);
}

} // namespace

void solve_tets(const TetSet& set, const Particles& particles, float dt, uint32_t begin, uint32_t end)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t e = begin; e < end; ++e) {
        if (!(set.rest_volume[e] > 0.0f)) continue;
        solve_polar(set, particles, dt, e);
        solve_determinant(set, particles, dt, e);
    }
}

} // namespace flesh
} // namespace ages
