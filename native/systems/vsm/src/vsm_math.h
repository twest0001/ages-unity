// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Small double-precision vector and matrix helpers for the VSM library.
// Matrices use the row-vector layout (p' = p * M, m[row][col]). A column-major,
// column-vector float[16] (the public structs) has the same flat order, so
// from_flat() reads either one without transposing.
#ifndef AGES_VSM_MATH_H
#define AGES_VSM_MATH_H

#include <float.h>
#include <stdint.h>

#include "ages/ages_abi.h"

namespace ages {
namespace vsm {

struct D3 {
    double x, y, z;
};

inline D3 d3(double x, double y, double z) { return D3{x, y, z}; }
inline D3 d3(const double* v) { return D3{v[0], v[1], v[2]}; }
inline D3 d3(const float* v) { return D3{v[0], v[1], v[2]}; }
inline D3 d3(ages_vec3 v) { return D3{v.x, v.y, v.z}; }
inline D3 add(D3 a, D3 b) { return d3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline D3 sub(D3 a, D3 b) { return d3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline D3 mul(D3 a, double s) { return d3(a.x * s, a.y * s, a.z * s); }
inline D3 neg(D3 a) { return d3(-a.x, -a.y, -a.z); }
inline double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline D3 cross(D3 a, D3 b)
{
    return d3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline double length(D3 a) { return __builtin_sqrt(dot(a, a)); }
inline D3 normalize(D3 a, D3 fallback)
{
    const double l = length(a);
    return l > 1e-12 ? mul(a, 1.0 / l) : fallback;
}

// UE-style helpers (RoundToDouble is floor(x + 0.5)).
inline double round_half_up(double v) { return __builtin_floor(v + 0.5); }
inline double lerp(double a, double b, double t) { return a + t * (b - a); }
inline double clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double max_d(double a, double b) { return a > b ? a : b; }
inline double min_d(double a, double b) { return a < b ? a : b; }
inline bool is_finite(double v) { return __builtin_isfinite(v) != 0; }

inline uint32_t round_up_pow2(uint32_t v)
{
    uint32_t p = 1;
    while (p < v && p < 0x80000000u) p <<= 1;
    return p;
}
inline uint32_t div_up(uint32_t a, uint32_t b) { return (a + b - 1u) / b; }

// Double as two floats whose sum is (nearly) the value.
inline void split_double(double v, float* hi, float* lo)
{
    *hi = static_cast<float>(v);
    *lo = static_cast<float>(v - static_cast<double>(*hi));
}

struct M4 {
    double m[4][4];
};

inline M4 zero4()
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i][j] = 0.0;
    return r;
}
inline M4 identity4()
{
    M4 r = zero4();
    for (int i = 0; i < 4; ++i) r.m[i][i] = 1.0;
    return r;
}
inline M4 from_flat(const float* f)
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i][j] = f[i * 4 + j];
    return r;
}
// Row-vector product: apply a, then b.
inline M4 mul(const M4& a, const M4& b)
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return r;
}
inline M4 transpose(const M4& a)
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i][j] = a.m[j][i];
    return r;
}
inline M4 scale4(double x, double y, double z)
{
    M4 r = identity4();
    r.m[0][0] = x;
    r.m[1][1] = y;
    r.m[2][2] = z;
    return r;
}
inline M4 translate4(D3 t)
{
    M4 r = identity4();
    r.m[3][0] = t.x;
    r.m[3][1] = t.y;
    r.m[3][2] = t.z;
    return r;
}
// Gauss-Jordan with partial pivoting; the zero matrix for a singular input.
inline M4 inverse(const M4& in)
{
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 8; ++j) a[i][j] = j < 4 ? in.m[i][j] : (j - 4 == i ? 1.0 : 0.0);
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (__builtin_fabs(a[r][c]) > __builtin_fabs(a[p][c])) p = r;
        if (!(__builtin_fabs(a[p][c]) > 0.0)) return zero4();
        for (int j = 0; j < 8; ++j) {
            const double t = a[c][j];
            a[c][j] = a[p][j];
            a[p][j] = t;
        }
        const double d = 1.0 / a[c][c];
        for (int j = 0; j < 8; ++j) a[c][j] *= d;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
        }
    }
    M4 out;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out.m[i][j] = a[i][j + 4];
    return out;
}
// p * M for a point (w = 1).
inline D3 transform_point(D3 p, const M4& m, double* w)
{
    const D3 r = d3(p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
                    p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
                    p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]);
    if (w) *w = p.x * m.m[0][3] + p.y * m.m[1][3] + p.z * m.m[2][3] + m.m[3][3];
    return r;
}
// Same memory order as the source matrix (row 0 first).
inline void store_flat(const M4& m, float* out)
{
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<float>(m.m[i][j]);
}
// The public GPU-record convention: row i of the column-vector matrix, so that
// p'.i = dot(row_i, p). That is column i of the row-vector matrix.
inline void store_rows(const M4& m, float* out)
{
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<float>(m.m[j][i]);
}

}  // namespace vsm
}  // namespace ages

#endif
