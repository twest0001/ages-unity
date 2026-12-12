// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// units.hpp - the one place where host units become the cloth library's internal
// scale (docs/systems/cloth/DESIGN.md section 8). Our own code; lead-owned contract.
//
// The ported solver keeps Unreal Engine's scale, as phys does: centimetres,
// kilograms, seconds. Every tuned 5.9 constant (0.1 cm kinematic threshold,
// thicknesses, teleport distance, self-collision cull factors, epsilons) stays
// exactly as Epic wrote it. Axes are NOT changed: the internal frame is the host's
// own frame, only scaled, and the few places 5.9 assumes +Z up take their up
// vector from ages_space (the "up" member below). Conversion happens only in src/
// (ABI glue); nothing in epic/ multiplies by a unit factor.
//
// k = 100 * meters_per_unit  (host length unit -> cm). Mass, time and angles are
// not scaled. Quantity table (host -> internal):
//   length, position, thickness, distance maps, velocity, acceleration    x k
//   area density: config kg/m^2 -> internal kg/cm^2                          x 1e-4
//   fluid (wind) density: ABI kg/m^3 -> internal kg/cm^3                     x 1e-6
//   stiffness in [0, 1] (PBD) and XPBD stiffness in 5.9's internal unit      unscaled
//   damping coefficients, drag, lift, pressure coefficients, ratios          unscaled
// Gravity: config default is -up * 9.80665 m/s^2, converted like an acceleration.
#ifndef AGES_CLOTH_UNITS_HPP
#define AGES_CLOTH_UNITS_HPP

#include "ages/ages_abi.h"
#include "ages/cloth/math.hpp"

namespace ages {
namespace cloth {

struct Units {
    Real k = 100;        // host length -> internal cm
    Real inv_k = 0.01f;
    Vec3 up = Vec3(0, 0, 1);   // host up, unit; replaces 5.9's FVector::UpVector

    static Units from_space(const ages_space& space)
    {
        Units u;
        u.k = Real(space.meters_per_unit) * Real(100);
        u.inv_k = Real(1) / u.k;
        u.up = Vec3(space.up.x, space.up.y, space.up.z);
        return u;
    }

    Real length_in(float v) const { return Real(v) * k; }
    float length_out(Real v) const { return float(v * inv_k); }
    Vec3 vec_in(const ages_vec3& v) const { return Vec3(v.x * k, v.y * k, v.z * k); }
    ages_vec3 vec_out(const Vec3& v) const
    {
        ages_vec3 r = {v.x * inv_k, v.y * inv_k, v.z * inv_k};
        return r;
    }
    RigidTransform3 transform_in(const ages_transform& t) const
    {
        RigidTransform3 r;
        r.rotation = Rotation3::from_ages(t.rot);
        r.translation = vec_in(t.pos);
        r.scale = Vec3(t.scale.x, t.scale.y, t.scale.z);   // scale is a ratio: unscaled
        return r;
    }
    static Real area_density_in(float kg_per_m2) { return Real(kg_per_m2) * Real(1.e-4); }
    static Real fluid_density_in(float kg_per_m3) { return Real(kg_per_m3) * Real(1.e-6); }
    static Vec3 dir_in(const ages_vec3& v) { return Vec3(v.x, v.y, v.z); }   // unit vectors, normals, rad/s
    static ages_vec3 dir_out(const Vec3& v)
    {
        ages_vec3 r = {v.x, v.y, v.z};
        return r;
    }
    Vec3 default_gravity() const { return up * Real(-980.665); }   // 5.9 (0, 0, -980.665) cm/s^2 in host axes
};

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_UNITS_HPP
