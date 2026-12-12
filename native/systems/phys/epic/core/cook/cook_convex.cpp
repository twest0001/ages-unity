// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h (FConvex construction),
//           Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/MassProperties.cpp
//           (CalculateVolumeAndCenterOfMass, CalculateInertiaAndRotationOfMass)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "../convex/hull.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "../shapes/mass.hpp"
#include "blob.hpp"
#include "cook.hpp"

namespace ages {
namespace phys {
namespace {

constexpr Real kMergeDistance = Real(1);          // FConvex: DistanceTolerance
constexpr Real kExactMergeDistance = Real(1e-3);  // AGES_PHYS_COOK_NO_SIMPLIFY
constexpr uint32_t kFlagNoSimplify = 2;           // AGES_PHYS_COOK_NO_SIMPLIFY

// Volume, centre of mass and principal inertia of the hull at density 1, from the
// signed tetrahedra between a reference vertex and the face triangles.
bool hull_mass(const core::Hull& hull, ConvexData& out)
{
    const Vec3 r(hull.triangle_corners[0]);
    Real volume = 0;
    Vec3 moment;
    Real xx = 0, yy = 0, zz = 0, xy = 0, xz = 0, yz = 0;
    for (uint32_t t = 0; t + 2 < hull.triangle_corners.size(); t += 3) {
        const Vec3 a = Vec3(hull.triangle_corners[t]) - r;
        const Vec3 b = Vec3(hull.triangle_corners[t + 1]) - r;
        const Vec3 c = Vec3(hull.triangle_corners[t + 2]) - r;
        const Real v = Vec3::dot(a, Vec3::cross(b, c)) / 6;
        const Vec3 s = a + b + c;
        volume += v;
        moment += s * (v / 4);
        const Real k = v / 20;
        xx += k * (a.x * a.x + b.x * b.x + c.x * c.x + s.x * s.x);
        yy += k * (a.y * a.y + b.y * b.y + c.y * c.y + s.y * s.y);
        zz += k * (a.z * a.z + b.z * b.z + c.z * c.z + s.z * s.z);
        xy += k * (a.x * a.y + b.x * b.y + c.x * c.y + s.x * s.y);
        xz += k * (a.x * a.z + b.x * b.z + c.x * c.z + s.x * s.z);
        yz += k * (a.y * a.z + b.y * b.z + c.y * c.z + s.y * s.z);
    }
    if (!(volume > kSmallNumber)) return false;
    const Vec3 d = moment / volume;
    // Second moments about the centre of mass, then I = tr(C) - C.
    xx -= volume * d.x * d.x;
    yy -= volume * d.y * d.y;
    zz -= volume * d.z * d.z;
    xy -= volume * d.x * d.y;
    xz -= volume * d.x * d.z;
    yz -= volume * d.y * d.z;
    const core::Sym33 inertia = {yy + zz, xx + zz, xx + yy, -xy, -xz, -yz};
    out.volume = volume;
    out.center_of_mass = r + d;
    core::diagonalize_inertia(inertia, out.inertia, out.rotation_of_mass);
    return true;
}

}  // namespace

ages_result cook_convex(const ages_host_api* api, const ConvexCookInput& in, ages::Array<uint8_t>& out_blob)
{
    if (!api || !in.points || in.count < 4 || in.count > 65536u) return AGES_ERR_INVALID_ARG;
    if (in.margin != in.margin) return AGES_ERR_INVALID_ARG;
    const Host host(api);
    core::Hull hull(host);
    const Real merge = (in.flags & kFlagNoSimplify) ? kExactMergeDistance : kMergeDistance;
    const ages_result r = core::build_hull(host, in.points, in.count, merge, hull);
    if (r != AGES_OK) return r;

    ConvexData data;
    memset(static_cast<void*>(&data), 0, sizeof data);
    data.vertex_count = hull.vertices.size();
    data.face_count = hull.faces.size();
    data.face_index_count = hull.indices.size();
    data.bounds = AABB3::empty_aabb();
    for (const Vec3f& v : hull.vertices) data.bounds.grow_to_include(Vec3(v));
    if (!hull_mass(hull, data)) return AGES_ERR_INVALID_ARG;

    // The default hull is sharp; a requested margin may use half the inner radius.
    Real inner = data.bounds.extents().max_abs();
    for (const ConvexPlane& p : hull.planes) {
        const Real d = Real(p.d) - Vec3::dot(Vec3(p.n), data.center_of_mass);
        if (d < inner) inner = d;
    }
    Real margin = in.margin > 0 ? in.margin : Real(0);
    if (margin > inner / 2) margin = inner > 0 ? inner / 2 : Real(0);
    data.margin = margin;

    core::BlobBuilder blob(out_blob);
    uint32_t root = 0;
    bool ok = blob.begin() && blob.reserve(sizeof data, root);
    ok = ok && blob.section(hull.vertices.data(), hull.vertices.size() * sizeof(Vec3f), data.vertices_offset);
    ok = ok && blob.section(hull.planes.data(), hull.planes.size() * sizeof(ConvexPlane), data.planes_offset);
    ok = ok && blob.section(hull.faces.data(), hull.faces.size() * sizeof(ConvexFace), data.faces_offset);
    ok = ok && blob.section(hull.indices.data(), hull.indices.size(), data.indices_offset);
    ok = ok && blob.section(hull.vertex_planes.data(), hull.vertex_planes.size(), data.vertex_planes_offset);
    if (ok) memcpy(blob.at(root), &data, sizeof data);
    ok = ok && blob.finish(core::kBlobConvex, core::kConvexCookVersion);
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

}  // namespace phys
}  // namespace ages
