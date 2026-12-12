// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/XPBDCorotatedConstraints.cpp
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Matrix.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The 3x3 helpers of solver.hpp, in mathematical row/column order, and the tet
// edge matrix (DsInit / Ds).
#include "ages/flesh/solver.hpp"

#include "src/fmath.hpp"

namespace ages {
namespace flesh {

Mat3 mat3_identity()
{
    return Mat3{{{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}}};
}

Mat3 mat3_mul(const Mat3& a, const Mat3& b)
{
    Mat3 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
    return r;
}

Mat3 mat3_transpose(const Mat3& a)
{
    Mat3 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[j][i];
    return r;
}

Mat3 mat3_sub(const Mat3& a, const Mat3& b)
{
    Mat3 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[i][j] - b.m[i][j];
    return r;
}

ages_vec3 mat3_mul_vec(const Mat3& a, ages_vec3 v)
{
    return ages_vec3{a.m[0][0] * v.x + a.m[0][1] * v.y + a.m[0][2] * v.z,
                     a.m[1][0] * v.x + a.m[1][1] * v.y + a.m[1][2] * v.z,
                     a.m[2][0] * v.x + a.m[2][1] * v.y + a.m[2][2] * v.z};
}

Mat3 mat3_cofactor(const Mat3& a)
{
    Mat3 c;
    c.m[0][0] = a.m[1][1] * a.m[2][2] - a.m[2][1] * a.m[1][2];
    c.m[0][1] = a.m[2][0] * a.m[1][2] - a.m[1][0] * a.m[2][2];
    c.m[0][2] = a.m[1][0] * a.m[2][1] - a.m[2][0] * a.m[1][1];
    c.m[1][0] = a.m[2][1] * a.m[0][2] - a.m[0][1] * a.m[2][2];
    c.m[1][1] = a.m[0][0] * a.m[2][2] - a.m[2][0] * a.m[0][2];
    c.m[1][2] = a.m[2][0] * a.m[0][1] - a.m[0][0] * a.m[2][1];
    c.m[2][0] = a.m[0][1] * a.m[1][2] - a.m[1][1] * a.m[0][2];
    c.m[2][1] = a.m[1][0] * a.m[0][2] - a.m[0][0] * a.m[1][2];
    c.m[2][2] = a.m[0][0] * a.m[1][1] - a.m[1][0] * a.m[0][1];
    return c;
}

float mat3_det(const Mat3& a)
{
    return a.m[0][0] * (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1])
         - a.m[0][1] * (a.m[1][0] * a.m[2][2] - a.m[1][2] * a.m[2][0])
         + a.m[0][2] * (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]);
}

bool mat3_inverse(const Mat3& a, Mat3* out)
{
    const float det = mat3_det(a);
    // Rejects zero, NaN and infinity.
    if (!(fabsolute(det) > 0.0f && fabsolute(det) < __builtin_huge_valf())) return false;
    const Mat3 c = mat3_cofactor(a);
    const float inv = 1.0f / det;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out->m[i][j] = c.m[j][i] * inv;
    return true;
}

Mat3 tet_edges(const ages_vec3* x, const uint32_t tet[4])
{
    Mat3 d;
    const ages_vec3 o = x[tet[0]];
    for (int i = 0; i < 3; ++i) {
        const ages_vec3 q = x[tet[i + 1]];
        d.m[0][i] = q.x - o.x;
        d.m[1][i] = q.y - o.y;
        d.m[2][i] = q.z - o.z;
    }
    return d;
}

} // namespace flesh
} // namespace ages
