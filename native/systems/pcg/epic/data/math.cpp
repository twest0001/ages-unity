// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/{Quat,Rotator,RotationTranslationMatrix,Box}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

float atan2_deg(double y, double x)
{
    return ages::dmath::atan2(static_cast<float>(y), static_cast<float>(x)) * static_cast<float>(180.0 / kPiD);
}

Quat qbetween(Vec3 from, Vec3 to)
{
    const double d = dot(from, to);
    if (d < -1.0 + 1e-10) {  // opposite: any perpendicular axis
        Vec3 axis = cross(v3(1, 0, 0), from);
        if (length_sq(axis) < 1e-10) axis = cross(v3(0, 1, 0), from);
        axis = normalize(axis);
        return Quat{axis.x, axis.y, axis.z, 0.0};
    }
    const Vec3 c = cross(from, to);
    return qnormalize(Quat{c.x, c.y, c.z, 1.0 + d});
}

Quat qnlerp(Quat a, Quat b, double t)
{
    const double sign = (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) < 0 ? -1.0 : 1.0;
    return qnormalize(Quat{a.x + (b.x * sign - a.x) * t, a.y + (b.y * sign - a.y) * t, a.z + (b.z * sign - a.z) * t,
                           a.w + (b.w * sign - a.w) * t});
}

Quat qfrom_axes(Vec3 cx, Vec3 cy, Vec3 cz)
{
    const double m00 = cx.x, m10 = cx.y, m20 = cx.z;
    const double m01 = cy.x, m11 = cy.y, m21 = cy.z;
    const double m02 = cz.x, m12 = cz.y, m22 = cz.z;
    Quat q;
    const double tr = m00 + m11 + m22;
    if (tr > 0.0) {
        const double s = dsqrt(tr + 1.0) * 2.0;
        q = Quat{(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25 * s};
    } else if (m00 > m11 && m00 > m22) {
        const double s = dsqrt(1.0 + m00 - m11 - m22) * 2.0;
        q = Quat{0.25 * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const double s = dsqrt(1.0 + m11 - m00 - m22) * 2.0;
        q = Quat{(m01 + m10) / s, 0.25 * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const double s = dsqrt(1.0 + m22 - m00 - m11) * 2.0;
        q = Quat{(m02 + m20) / s, (m12 + m21) / s, 0.25 * s, (m10 - m01) / s};
    }
    return qnormalize(q);
}

Quat qfrom_euler(Vec3 pyr)
{
    // yaw: forward (+y) towards right (+x) is a negative turn about up (+z).
    const Quat yaw = qaxis_angle(v3(0, 0, 1), -pyr.y);
    const Quat pitch = qaxis_angle(v3(1, 0, 0), pyr.x);
    const Quat roll = qaxis_angle(v3(0, 1, 0), pyr.z);
    return qnormalize(qmul(yaw, qmul(pitch, roll)));
}

Vec3 qto_euler(Quat q)
{
    const Vec3 fwd = qrotate(q, v3(0, 1, 0));
    const Vec3 right = qrotate(q, v3(1, 0, 0));
    const Vec3 up = qrotate(q, v3(0, 0, 1));
    const double flat = dsqrt(fwd.x * fwd.x + fwd.y * fwd.y);
    Vec3 out;
    out.x = atan2_deg(fwd.z, flat);
    if (flat > 1e-6) {
        out.y = atan2_deg(fwd.x, fwd.y);
        out.z = atan2_deg(-right.z, up.z);
    } else {  // looking straight up or down: put the whole turn into yaw
        out.y = atan2_deg(-right.y, right.x);
        out.z = 0.0;
    }
    return out;
}

Box box_transform(const Box& b, const Xform& t)
{
    if (!box_valid(b)) return box_empty();
    Box out = box_empty();
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner = v3((i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z);
        box_add(out, xpoint(t, corner));
    }
    return out;
}

}  // namespace pcg
}  // namespace ages
