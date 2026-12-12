// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/MassProperties.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "mass.hpp"

#include "../cook/cook.hpp"
#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

struct Sym {
    Sym33 m;
    Vec3 mul(const Vec3& v) const
    {
        return Vec3(m.xx * v.x + m.xy * v.y + m.xz * v.z, m.xy * v.x + m.yy * v.y + m.yz * v.z,
                    m.xz * v.x + m.yz * v.y + m.zz * v.z);
    }
};

// Eigenvector of the eigenvalue: the largest column of the cofactor matrix.
Vec3 cofactor_column(const Sym33& a, Real eigenvalue)
{
    const Real xx = a.xx - eigenvalue, yy = a.yy - eigenvalue, zz = a.zz - eigenvalue;
    const Vec3 c0(xx, a.xy, a.xz), c1(a.xy, yy, a.yz), c2(a.xz, a.yz, zz);
    const Vec3 x0 = Vec3::cross(c1, c2), x1 = Vec3::cross(c2, c0), x2 = Vec3::cross(c0, c1);
    const Real s0 = x0.size_squared(), s1 = x1.size_squared(), s2 = x2.size_squared();
    Vec3 best = x0;
    Real size = s0;
    if (s1 > size) { best = x1; size = s1; }
    if (s2 > size) { best = x2; size = s2; }
    return size > 0 ? best / dm::sqrt(size) : Vec3(1, 0, 0);  // AGES-AXIS-OK: arbitrary eigenvector
}

}  // namespace

Rotation3 rotation_from_axes(const Vec3& x, const Vec3& y, const Vec3& z)
{
    // Columns of the rotation matrix are the images of the local axes.
    const Real m00 = x.x, m10 = x.y, m20 = x.z;
    const Real m01 = y.x, m11 = y.y, m21 = y.z;
    const Real m02 = z.x, m12 = z.y, m22 = z.z;
    const Real trace = m00 + m11 + m22;
    Rotation3 q;
    if (trace > 0) {
        const Real s = dm::sqrt(trace + 1) * 2;
        q = Rotation3((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4);
    } else if (m00 > m11 && m00 > m22) {
        const Real s = dm::sqrt(1 + m00 - m11 - m22) * 2;
        q = Rotation3(s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s);
    } else if (m11 > m22) {
        const Real s = dm::sqrt(1 + m11 - m00 - m22) * 2;
        q = Rotation3((m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s);
    } else {
        const Real s = dm::sqrt(1 + m22 - m00 - m11) * 2;
        q = Rotation3((m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s);
    }
    return q.get_normalized();
}

Sym33 rotate_inertia(const Rotation3& r, const Vec3& d)
{
    const Vec3 a = r.rotate_vector(Vec3(1, 0, 0));  // AGES-AXIS-OK: mass-frame basis
    const Vec3 b = r.rotate_vector(Vec3(0, 1, 0));  // AGES-AXIS-OK: mass-frame basis
    const Vec3 c = r.rotate_vector(Vec3(0, 0, 1));  // AGES-AXIS-OK: mass-frame basis
    Sym33 s;
    s.xx = d.x * a.x * a.x + d.y * b.x * b.x + d.z * c.x * c.x;
    s.yy = d.x * a.y * a.y + d.y * b.y * b.y + d.z * c.y * c.y;
    s.zz = d.x * a.z * a.z + d.y * b.z * b.z + d.z * c.z * c.z;
    s.xy = d.x * a.x * a.y + d.y * b.x * b.y + d.z * c.x * c.y;
    s.xz = d.x * a.x * a.z + d.y * b.x * b.z + d.z * c.x * c.z;
    s.yz = d.x * a.y * a.z + d.y * b.y * b.z + d.z * c.y * c.z;
    return s;
}

void diagonalize_inertia(const Sym33& in, Vec3& out_diagonal, Rotation3& out_rotation)
{
    out_diagonal = Vec3(in.xx, in.yy, in.zz);
    out_rotation = Rotation3();
    const Real off2 = in.xy * in.xy + in.xz * in.xz + in.yz * in.yz;
    const Real trace = (in.xx + in.yy + in.zz) / 3;
    if (trace <= kSmallNumber) return;
    if (off2 / (trace * trace) < kSmallNumber) return;

    const Real dx = in.xx - trace, dy = in.yy - trace, dz = in.zz - trace;
    const Real size = dm::sqrt((dx * dx + dy * dy + dz * dz + 2 * off2) / 6);
    const Real a = dx / size, b = dy / size, c = dz / size;
    const Real d = in.xy / size, e = in.xz / size, f = in.yz / size;
    const Real half_det = (a * (b * c - f * f) - d * (d * c - f * e) + e * (d * f - b * e)) / 2;
    const Real angle = half_det <= -1 ? kPi / 3 : (half_det >= 1 ? Real(0) : dm::acos(half_det) / 3);
    const Real m00 = trace + 2 * size * dm::cos(angle);
    const Real m11 = trace + 2 * size * dm::cos(angle + (2 * kPi / 3));
    const Real m22 = 3 * trace - m00 - m11;

    // Solve the best separated eigenvalue first.
    const bool swap = !((m00 - m11) > (m11 - m22));
    const Vec3 e0 = cofactor_column(in, swap ? m22 : m00);
    const Vec3 orthogonal = e0.get_orthogonal_vector().get_safe_normal();
    const Vec3 other = Vec3::cross(e0, orthogonal);

    const Sym m = {in};
    const Vec3 mo = m.mul(orthogonal), mx = m.mul(other);
    const Real shift = swap ? m00 : m22;
    const Real r00 = Vec3::dot(mo, orthogonal) - shift;
    const Real r10 = Vec3::dot(mx, orthogonal);
    const Real r11 = Vec3::dot(mx, other) - shift;
    const Real scale0 = r11 * r11 + r10 * r10;
    const Real scale1 = r00 * r00 + r10 * r10;
    const Real sq0 = dm::sqrt(scale0), sq1 = dm::sqrt(scale1);

    Vec3 e1, e2;
    if (sq0 < kKindaSmallNumber && sq1 < kKindaSmallNumber) {
        e1 = orthogonal;
        e2 = Vec3::cross(e0, orthogonal).get_safe_normal();
    } else {
        Real u = 1, v = 0;
        if (scale0 > scale1) {
            u = r11 / sq0;
            v = -r10 / sq0;
        } else if (scale1 > 0) {
            u = -r10 / sq1;
            v = r00 / sq1;
        }
        e2 = (orthogonal * u + other * v).get_safe_normal();
        e1 = Vec3::cross(e2, e0).get_safe_normal();
    }

    out_diagonal = Vec3(m00, m11, m22);
    out_rotation = swap ? rotation_from_axes(e2, e1, -e0) : rotation_from_axes(e0, e1, e2);
}

}  // namespace core

bool combine_mass_properties(const MassProperties* props, const RigidTransform3* local, uint32_t count,
                             MassProperties& out)
{
    out = MassProperties();
    out.inertia_tensor_diagonal = Vec3();
    out.rotation_of_mass = Rotation3();
    out.center_of_mass = Vec3();
    out.volume = 0;
    out.mass = 0;
    if (!props || !local || count == 0) return false;

    Vec3 weighted;
    for (uint32_t i = 0; i < count; ++i) {
        out.volume += props[i].volume;
        out.mass += props[i].mass;
        weighted += local[i].transform_position_no_scale(props[i].center_of_mass) * props[i].mass;
    }
    if (!(out.mass > kSmallNumber)) return false;
    out.center_of_mass = weighted / out.mass;

    core::Sym33 total = {0, 0, 0, 0, 0, 0};
    for (uint32_t i = 0; i < count; ++i) {
        const Rotation3 r = local[i].rotation * props[i].rotation_of_mass;
        const core::Sym33 s = core::rotate_inertia(r, props[i].inertia_tensor_diagonal);
        const Vec3 p = local[i].transform_position_no_scale(props[i].center_of_mass) - out.center_of_mass;
        const Real m = props[i].mass;
        total.xx += s.xx + m * (p.y * p.y + p.z * p.z);
        total.yy += s.yy + m * (p.z * p.z + p.x * p.x);
        total.zz += s.zz + m * (p.x * p.x + p.y * p.y);
        total.xy += s.xy - m * p.x * p.y;
        total.xz += s.xz - m * p.x * p.z;
        total.yz += s.yz - m * p.y * p.z;
    }
    if (count == 1 && local[0].rotation.x == 0 && local[0].rotation.y == 0 && local[0].rotation.z == 0 &&
        props[0].rotation_of_mass.x == 0 && props[0].rotation_of_mass.y == 0 && props[0].rotation_of_mass.z == 0) {
        out.inertia_tensor_diagonal = props[0].inertia_tensor_diagonal;
        return true;
    }
    core::diagonalize_inertia(total, out.inertia_tensor_diagonal, out.rotation_of_mass);
    return true;
}

}  // namespace phys
}  // namespace ages
