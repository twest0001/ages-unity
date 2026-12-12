// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PerParticleDampVelocity.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PerParticleDampVelocity.cpp
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDSoftBodyCollisionConstraint.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Substep pieces. Changed: no libm; the angular term of local damping uses
// omega x r (the 5.9 code crosses r x omega, which also damps rigid rotation);
// friction assumes a collider at rest.
#include "ages/flesh/solver.hpp"

#include "ages/core/dmath.hpp"
#include "src/fmath.hpp"

namespace ages {
namespace flesh {

DampingStep global_damping(float damping, float dt)
{
    const float d = damping < 0.0f ? 0.0f : (damping > 1.0f ? 1.0f : damping);
    if (d > 1.0f - 1e-4f) return DampingStep{0.0f, 0.0f};
    if (!(d > 1e-6f)) return DampingStep{1.0f, dt};
    const float log_per_second = ln_pos(1.0f - d) * 60.0f;
    const float pow_dt = pow_pos(1.0f - d, dt * 60.0f);
    return DampingStep{pow_dt, (pow_dt - 1.0f) / log_per_second};
}

void damp_local(const ages_vec3* x, ages_vec3* v, const float* inv_mass, uint32_t count, float coefficient)
{
    if (!(coefficient > 0.0f)) return;
    const float k = coefficient < 1.0f ? coefficient : 1.0f;
    ages_vec3 xcm{0.0f, 0.0f, 0.0f}, vcm{0.0f, 0.0f, 0.0f};
    float mass = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        if (inv_mass[i] == 0.0f) continue;
        const float m = 1.0f / inv_mass[i];
        xcm = dmath::add(xcm, dmath::scale(x[i], m));
        vcm = dmath::add(vcm, dmath::scale(v[i], m));
        mass += m;
    }
    if (!(mass > 0.0f)) return;
    xcm = dmath::scale(xcm, 1.0f / mass);
    vcm = dmath::scale(vcm, 1.0f / mass);

    ages_vec3 l{0.0f, 0.0f, 0.0f};
    Mat3 inertia = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}};
    for (uint32_t i = 0; i < count; ++i) {
        if (inv_mass[i] == 0.0f) continue;
        const float m = 1.0f / inv_mass[i];
        const ages_vec3 r = dmath::sub(x[i], xcm);
        l = dmath::add(l, dmath::cross(r, dmath::scale(v[i], m)));
        const float rr = dmath::dot(r, r);
        const float c[3] = {r.x, r.y, r.z};
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) inertia.m[a][b] += m * ((a == b ? rr : 0.0f) - c[a] * c[b]);
    }
    ages_vec3 omega{0.0f, 0.0f, 0.0f};
    Mat3 inverse;
    if (mat3_det(inertia) > 1e-30f && mat3_inverse(inertia, &inverse)) omega = mat3_mul_vec(inverse, l);

    for (uint32_t i = 0; i < count; ++i) {
        if (inv_mass[i] == 0.0f) continue;
        const ages_vec3 r = dmath::sub(x[i], xcm);
        const ages_vec3 rigid = dmath::add(vcm, dmath::cross(omega, r));
        v[i] = dmath::add(v[i], dmath::scale(dmath::sub(rigid, v[i]), k));
    }
}

void apply_friction(ages_vec3* p, ages_vec3 x, ages_vec3 n, float max_correction)
{
    const ages_vec3 d = dmath::sub(*p, x);
    const ages_vec3 tangent = dmath::sub(d, dmath::scale(n, dmath::dot(d, n)));
    const float length = dmath::length(tangent);
    if (!(length >= 1e-8f) || !(max_correction > 0.0f)) return;
    const float correction = max_correction < length ? max_correction : length;
    *p = dmath::sub(*p, dmath::scale(tangent, correction / length));
}

} // namespace flesh
} // namespace ages
