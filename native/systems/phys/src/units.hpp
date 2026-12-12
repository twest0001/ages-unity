// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// units.hpp - the one place where host units become the library's internal scale
// (docs/systems/phys/DESIGN.md section 8). Our own code; lead-owned contract.
//
// The ported solver keeps Unreal Engine's scale: centimetres, kilograms, seconds.
// Every tuned 5.9 constant (cull distances, sleep thresholds, tolerances, epsilons)
// therefore stays exactly as Epic wrote it. Axes are NOT changed: the internal frame
// is the host's own frame, only scaled. Conversion happens only in src/ (ABI glue);
// nothing in epic/ multiplies by a unit factor.
//
// k = 100 * meters_per_unit  (host length unit -> cm). Mass, time and angles are not
// scaled. Quantity table (host -> internal):
//   length, position, velocity, acceleration, force, linear impulse      x k
//   torque, angular impulse, inertia, angular drive/limit stiffness      x k^2
//     (force mode only; acceleration-mode stiffness and damping are 1/T^2, 1/T: unscaled)
//   linear stiffness (M/T^2), linear damping (M/T)                        unscaled
//   area                                                                  x k^2
//   volume                                                                x k^3
//   density: ABI kg/m^3 -> internal kg/cm^3                               x 1e-6
#ifndef AGES_PHYS_UNITS_HPP
#define AGES_PHYS_UNITS_HPP

#include "ages/ages_abi.h"
#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

struct Units {
    Real k = 100;        // host length -> internal cm
    Real inv_k = 0.01;

    static Units from_space(const ages_space& space)
    {
        Units u;
        u.k = Real(space.meters_per_unit) * Real(100);
        u.inv_k = Real(1) / u.k;
        return u;
    }

    Real length_in(float v) const { return Real(v) * k; }
    float length_out(Real v) const { return float(v * inv_k); }
    Vec3 vec_in(const ages_vec3& v) const { return Vec3(Real(v.x) * k, Real(v.y) * k, Real(v.z) * k); }
    ages_vec3 vec_out(const Vec3& v) const
    {
        ages_vec3 r = {float(v.x * inv_k), float(v.y * inv_k), float(v.z * inv_k)};
        return r;
    }
    Real k2_in(float v) const { return Real(v) * k * k; }          // torque, angular impulse, inertia
    float k2_out(Real v) const { return float(v * inv_k * inv_k); }
    Vec3 vec_k2_in(const ages_vec3& v) const { return Vec3(Real(v.x), Real(v.y), Real(v.z)) * (k * k); }
    ages_vec3 vec_k2_out(const Vec3& v) const
    {
        const Real s = inv_k * inv_k;
        ages_vec3 r = {float(v.x * s), float(v.y * s), float(v.z * s)};
        return r;
    }
    static Real density_in(float kg_per_m3) { return Real(kg_per_m3) * Real(1.e-6); }
    static Vec3 dir_in(const ages_vec3& v) { return Vec3(Real(v.x), Real(v.y), Real(v.z)); }   // unit vectors, rad/s
    static ages_vec3 dir_out(const Vec3& v)
    {
        ages_vec3 r = {float(v.x), float(v.y), float(v.z)};
        return r;
    }
    static Rotation3 rot_in(const ages_quat& q) { return Rotation3(q.x, q.y, q.z, q.w).get_normalized(); }
    static ages_quat rot_out(const Rotation3& q)
    {
        ages_quat r = {float(q.x), float(q.y), float(q.z), float(q.w)};
        return r;
    }
};

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_UNITS_HPP
