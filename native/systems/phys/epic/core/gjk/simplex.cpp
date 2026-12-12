// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Simplex.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the index-based line/triangle/tetrahedron solvers, with the surviving
// vertices compacted into the caller's simplex.

#include "simplex.hpp"

#include <float.h>

#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

struct Sub {
    int32_t num;
    int32_t idx[4];
    Real bary[4];   // by position in idx
};

bool sign_match(Real a, Real b) { return (a > 0 && b > 0) || (a < 0 && b < 0); }

// LineSimplexFindOrigin
Vec3 line_closest(const Vec3* w, int32_t i0, int32_t i1, Sub& out)
{
    const Vec3 x0 = w[i0], x1 = w[i1];
    const Vec3 e = x1 - x0;
    const Real d = Vec3::dot(-x0, e);
    if (d <= 0) {
        out = Sub{1, {i0}, {1}};
        return x0;
    }
    const Real e2 = e.size_squared();
    if (e2 <= d || e2 <= DBL_MIN) {
        out = Sub{1, {i1}, {1}};
        return x1;
    }
    Real t = d / e2;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    out = Sub{2, {i0, i1}, {1 - t, t}};
    return x0 + e * t;
}

// TriangleSimplexFindOrigin
Vec3 triangle_closest(const Vec3* w, int32_t i0, int32_t i1, int32_t i2, Sub& out)
{
    const Vec3 x0 = w[i0], x1 = w[i1], x2 = w[i2];
    const Vec3 normal = Vec3::cross(x1 - x0, x2 - x0);
    const Real n2 = normal.size_squared();
    const Real eps2 = (x0 * DBL_MIN).size_squared();
    if (eps2 >= n2) return line_closest(w, i0, i1, out);

    const Vec3 n_over = normal / n2;
    const Vec3 p = normal * Vec3::dot(x0, n_over);   // origin projected onto the plane

    // Pick the projection plane with the largest determinant.
    Real det_m = 0, max_abs = 0;
    int32_t best_u = kIndexNone, best_v = 0;
    int32_t u = 1, v = 2;
    for (int32_t axis = 0; axis < 3; ++axis) {
        const Real det = x1[u] * x2[v] - x2[u] * x1[v] + x2[u] * x0[v] - x0[u] * x2[v] + x0[u] * x1[v] - x1[u] * x0[v];
        const Real abs_det = dm::abs(det);
        if (best_u == kIndexNone || abs_det > max_abs) {
            max_abs = abs_det;
            det_m = det;
            best_u = u;
            best_v = v;
        }
        u = v;
        v = axis;
    }

    const Vec3 q0 = x0 - p, q1 = x1 - p, q2 = x2 - p;
    const Real cof[3] = {q1[best_u] * q2[best_v] - q2[best_u] * q1[best_v],
                         -q0[best_u] * q2[best_v] + q2[best_u] * q0[best_v],
                         q0[best_u] * q1[best_v] - q1[best_u] * q0[best_v]};
    const int32_t edges[3][2] = {{i1, i2}, {i0, i2}, {i0, i1}};

    bool inside = true;
    Real min_d2 = 0;
    bool have = false;
    Vec3 best_point;
    Sub best_sub = {};
    for (int32_t i = 0; i < 3; ++i) {
        if (sign_match(det_m, cof[i])) continue;
        inside = false;
        Sub sub;
        const Vec3 c = line_closest(w, edges[i][0], edges[i][1], sub);
        const Real d2 = c.size_squared();
        if (!have || d2 < min_d2) {
            have = true;
            min_d2 = d2;
            best_point = c;
            best_sub = sub;
        }
    }
    if (inside) {
        const Real inv = 1 / det_m;
        out = Sub{3, {i0, i1, i2}, {cof[0] * inv, cof[1] * inv, cof[2] * inv}};
        return p;
    }
    out = best_sub;
    return best_point;
}

// TetrahedronSimplexFindOrigin
Vec3 tetrahedron_closest(const Vec3* w, Sub& out)
{
    const Vec3 x0 = w[0], x1 = w[1], x2 = w[2], x3 = w[3];
    const Real cof[4] = {-Vec3::dot(x1, Vec3::cross(x2, x3)), Vec3::dot(x0, Vec3::cross(x2, x3)),
                         -Vec3::dot(x0, Vec3::cross(x1, x3)), Vec3::dot(x0, Vec3::cross(x1, x2))};
    const Real det_m = (cof[0] + cof[1]) + (cof[2] + cof[3]);
    const int32_t faces[4][3] = {{1, 2, 3}, {0, 2, 3}, {0, 1, 3}, {0, 1, 2}};

    bool inside = true;
    bool have = false;
    Real min_d2 = 0;
    Vec3 best_point;
    Sub best_sub = {};
    for (int32_t i = 0; i < 4; ++i) {
        if (sign_match(det_m, cof[i])) continue;
        inside = false;
        Sub sub;
        const Vec3 c = triangle_closest(w, faces[i][0], faces[i][1], faces[i][2], sub);
        const Real d2 = c.size_squared();
        if (!have || d2 < min_d2) {
            have = true;
            min_d2 = d2;
            best_point = c;
            best_sub = sub;
        }
    }
    if (inside) {
        out = Sub{4, {0, 1, 2, 3}, {cof[0] / det_m, cof[1] / det_m, cof[2] / det_m, cof[3] / det_m}};
        return Vec3();
    }
    out = best_sub;
    return best_point;
}

}  // namespace

Vec3 simplex_closest_to_origin(Simplex& s)
{
    Sub sub = {1, {0}, {1}};
    Vec3 closest = s.w[0];
    if (s.num == 2) closest = line_closest(s.w, 0, 1, sub);
    else if (s.num == 3) closest = triangle_closest(s.w, 0, 1, 2, sub);
    else if (s.num == 4) closest = tetrahedron_closest(s.w, sub);

    Vec3 w[4], a[4], b[4];
    for (int32_t i = 0; i < sub.num; ++i) {
        w[i] = s.w[sub.idx[i]];
        a[i] = s.a[sub.idx[i]];
        b[i] = s.b[sub.idx[i]];
    }
    for (int32_t i = 0; i < sub.num; ++i) {
        s.w[i] = w[i];
        s.a[i] = a[i];
        s.b[i] = b[i];
        s.bary[i] = sub.bary[i];
    }
    s.num = sub.num;
    return closest;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
