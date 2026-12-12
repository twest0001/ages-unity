// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/ImplicitQRSVD.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// polar_decompose through the implicit-shift QR SVD of ImplicitQRSVD.h (float,
// scalar). Changed: Mat3 in mathematical order instead of PMatrix, a bounded QR
// loop, a guarded Wilkinson shift, identity for non-finite input.
#include "ages/flesh/solver.hpp"

#include "src/fmath.hpp"

namespace ages {
namespace flesh {
namespace {

constexpr float kEpsilon = 1.1920928955078125e-7f;
constexpr int kMaxQrSteps = 64;

struct Givens {
    int i, k;
    float c, s;

    // ( c -s ; s c ) (a ; b) = (* ; 0)
    void compute(float a, float b)
    {
        const float d = a * a + b * b;
        c = 1.0f;
        s = 0.0f;
        if (d != 0.0f) {
            const float t = 1.0f / fsqrt(d);
            c = a * t;
            s = -b * t;
        }
    }
    // ( c -s ; s c ) (a ; b) = (0 ; *)
    void compute_unconventional(float a, float b)
    {
        const float d = a * a + b * b;
        c = 0.0f;
        s = 1.0f;
        if (d != 0.0f) {
            const float t = 1.0f / fsqrt(d);
            s = a * t;
            c = b * t;
        }
    }
    void rotate_rows(Mat3& a) const
    {
        for (int j = 0; j < 3; ++j) {
            const float t1 = a.m[i][j], t2 = a.m[k][j];
            a.m[i][j] = c * t1 - s * t2;
            a.m[k][j] = s * t1 + c * t2;
        }
    }
    void rotate_columns(Mat3& a) const
    {
        for (int j = 0; j < 3; ++j) {
            const float t1 = a.m[j][i], t2 = a.m[j][k];
            a.m[j][i] = c * t1 - s * t2;
            a.m[j][k] = s * t1 + c * t2;
        }
    }
};

void swap_f(float& a, float& b)
{
    const float t = a;
    a = b;
    b = t;
}

// 2x2 SVD of (a00 a01 ; a10 a11): u and v as Givens rotations, sigma by
// decreasing magnitude (the second may be negative).
void svd2(float a00, float a01, float a10, float a11, Givens& u, float sigma[2], Givens& v)
{
    // Polar decomposition first: A = U S with S symmetric.
    const float x0 = a00 + a11, x1 = a10 - a01;
    const float den = fsqrt(x0 * x0 + x1 * x1);
    u.c = 1.0f;
    u.s = 0.0f;
    if (den != 0.0f) {
        u.c = x0 / den;
        u.s = -x1 / den;
    }
    const float x = u.c * a00 - u.s * a10;
    const float y = u.c * a01 - u.s * a11;
    const float z = u.s * a01 + u.c * a11;

    float cosine = 1.0f, sine = 0.0f;
    if (fabsolute(y) < kEpsilon) {
        sigma[0] = x;
        sigma[1] = z;
    } else {
        const float tau = 0.5f * (x - z);
        const float w = fsqrt(tau * tau + y * y);
        const float t = tau > 0.0f ? y / (tau + w) : y / (tau - w);
        cosine = 1.0f / fsqrt(t * t + 1.0f);
        sine = -t * cosine;
        const float c2 = cosine * cosine;
        const float csy = 2.0f * cosine * sine * y;
        const float s2 = sine * sine;
        sigma[0] = c2 * x - csy + s2 * z;
        sigma[1] = s2 * x + csy + c2 * z;
    }
    if (sigma[0] < sigma[1]) {
        swap_f(sigma[0], sigma[1]);
        v.c = -sine;
        v.s = cosine;
    } else {
        v.c = cosine;
        v.s = sine;
    }
    const float nc = u.c * v.c - u.s * v.s;
    const float ns = u.s * v.c + u.c * v.s;
    u.c = nc;
    u.s = ns;
}

// Chase the bulge of an upper-bidiagonal-with-one-extra matrix.
void zero_chase(Mat3& h, Mat3& u, Mat3& v)
{
    Givens r1{0, 1, 1.0f, 0.0f}, r2{1, 2, 1.0f, 0.0f}, r3{1, 2, 1.0f, 0.0f};
    r1.compute(h.m[0][0], h.m[1][0]);
    if (h.m[1][0] != 0.0f)
        r2.compute(h.m[0][0] * h.m[0][1] + h.m[1][0] * h.m[1][1],
                   h.m[0][0] * h.m[0][2] + h.m[1][0] * h.m[1][2]);
    else
        r2.compute(h.m[0][1], h.m[0][2]);
    r1.rotate_rows(h);
    r2.rotate_columns(h);
    r2.rotate_columns(v);
    r3.compute(h.m[1][1], h.m[2][1]);
    r3.rotate_rows(h);
    r1.rotate_columns(u);
    r3.rotate_columns(u);
}

void make_upper_bidiagonal(Mat3& h, Mat3& u, Mat3& v)
{
    u = mat3_identity();
    v = mat3_identity();
    Givens r{1, 2, 1.0f, 0.0f};
    r.compute(h.m[1][0], h.m[2][0]);
    r.rotate_rows(h);
    r.rotate_columns(u);
    zero_chase(h, u, v);
}

float wilkinson_shift(float a1, float b1, float a2)
{
    const float d = 0.5f * (a1 - a2);
    const float bs = b1 * b1;
    const float den = fabsolute(d) + fsqrt(d * d + bs);
    const float sign = d > 0.0f ? 1.0f : (d < 0.0f ? -1.0f : 0.0f);
    return den != 0.0f ? a2 - sign * bs / den : a2;
}

// 2x2 block starting at t (0 or 1); the remaining diagonal entry is final.
void process(int t, const Mat3& b, Mat3& u, float sigma[3], Mat3& v)
{
    const int other = t == 1 ? 0 : 2;
    sigma[other] = b.m[other][other];
    Givens gu{0, 1, 1.0f, 0.0f}, gv{0, 1, 1.0f, 0.0f};
    float s[2];
    svd2(b.m[t][t], b.m[t][t + 1], b.m[t + 1][t], b.m[t + 1][t + 1], gu, s, gv);
    sigma[t] = s[0];
    sigma[t + 1] = s[1];
    gu.i += t;
    gu.k += t;
    gv.i += t;
    gv.k += t;
    gu.rotate_columns(u);
    gv.rotate_columns(v);
}

void flip_sign(int i, Mat3& u, float sigma[3])
{
    sigma[i] = -sigma[i];
    for (int r = 0; r < 3; ++r) u.m[r][i] = -u.m[r][i];
}

void swap_columns(Mat3& a, int i, int k)
{
    for (int r = 0; r < 3; ++r) swap_f(a.m[r][i], a.m[r][k]);
}

void negate_column(Mat3& a, int i)
{
    for (int r = 0; r < 3; ++r) a.m[r][i] = -a.m[r][i];
}

void sort0(Mat3& u, float sigma[3], Mat3& v)
{
    if (fabsolute(sigma[1]) >= fabsolute(sigma[2])) {
        if (sigma[1] < 0.0f) {
            flip_sign(1, u, sigma);
            flip_sign(2, u, sigma);
        }
        return;
    }
    if (sigma[2] < 0.0f) {
        flip_sign(1, u, sigma);
        flip_sign(2, u, sigma);
    }
    swap_f(sigma[1], sigma[2]);
    swap_columns(u, 1, 2);
    swap_columns(v, 1, 2);
    if (sigma[1] > sigma[0]) {
        swap_f(sigma[0], sigma[1]);
        swap_columns(u, 0, 1);
        swap_columns(v, 0, 1);
    } else {
        negate_column(u, 2);
        negate_column(v, 2);
    }
}

void sort1(Mat3& u, float sigma[3], Mat3& v)
{
    if (fabsolute(sigma[0]) >= sigma[1]) {
        if (sigma[0] < 0.0f) {
            flip_sign(0, u, sigma);
            flip_sign(2, u, sigma);
        }
        return;
    }
    swap_f(sigma[0], sigma[1]);
    swap_columns(u, 0, 1);
    swap_columns(v, 0, 1);
    if (fabsolute(sigma[1]) < fabsolute(sigma[2])) {
        swap_f(sigma[1], sigma[2]);
        swap_columns(u, 1, 2);
        swap_columns(v, 1, 2);
    } else {
        negate_column(u, 1);
        negate_column(v, 1);
    }
    if (sigma[1] < 0.0f) {
        flip_sign(1, u, sigma);
        flip_sign(2, u, sigma);
    }
}

// a = u * diag(sigma) * v^T with u and v rotations; |sigma| decreasing, only the
// last may be negative.
void svd3(const Mat3& a, Mat3& u, float sigma[3], Mat3& v)
{
    sigma[0] = sigma[1] = sigma[2] = 0.0f;
    Mat3 b = a;
    make_upper_bidiagonal(b, u, v);

    float alpha1 = b.m[0][0], beta1 = b.m[0][1], alpha2 = b.m[1][1];
    float alpha3 = b.m[2][2], beta2 = b.m[1][2];
    float gamma1 = alpha1 * beta1, gamma2 = alpha2 * beta2;
    float tol = 0.5f * fsqrt(alpha1 * alpha1 + alpha2 * alpha2 + alpha3 * alpha3 + beta1 * beta1 + beta2 * beta2);
    tol = kEpsilon * (tol > 1.0f ? tol : 1.0f);

    Givens r{0, 1, 1.0f, 0.0f};
    for (int step = 0; step < kMaxQrSteps && fabsolute(beta2) > tol && fabsolute(beta1) > tol &&
                       fabsolute(alpha1) > tol && fabsolute(alpha2) > tol && fabsolute(alpha3) > tol;
         ++step) {
        const float mu = wilkinson_shift(alpha2 * alpha2 + beta1 * beta1, gamma2, alpha3 * alpha3 + beta2 * beta2);
        r.compute(alpha1 * alpha1 - mu, gamma1);
        r.rotate_columns(b);
        r.rotate_columns(v);
        zero_chase(b, u, v);
        alpha1 = b.m[0][0];
        beta1 = b.m[0][1];
        alpha2 = b.m[1][1];
        alpha3 = b.m[2][2];
        beta2 = b.m[1][2];
        gamma1 = alpha1 * beta1;
        gamma2 = alpha2 * beta2;
    }

    if (fabsolute(beta2) <= tol) {
        process(0, b, u, sigma, v);
        sort0(u, sigma, v);
    } else if (fabsolute(beta1) <= tol) {
        process(1, b, u, sigma, v);
        sort1(u, sigma, v);
    } else if (fabsolute(alpha2) <= tol) {
        Givens r1{1, 2, 1.0f, 0.0f};
        r1.compute_unconventional(b.m[1][2], b.m[2][2]);
        r1.rotate_rows(b);
        r1.rotate_columns(u);
        process(0, b, u, sigma, v);
        sort0(u, sigma, v);
    } else if (fabsolute(alpha3) <= tol) {
        Givens r1{1, 2, 1.0f, 0.0f}, r2{0, 2, 1.0f, 0.0f};
        r1.compute(b.m[1][1], b.m[1][2]);
        r1.rotate_columns(b);
        r1.rotate_columns(v);
        r2.compute(b.m[0][0], b.m[0][2]);
        r2.rotate_columns(b);
        r2.rotate_columns(v);
        process(0, b, u, sigma, v);
        sort0(u, sigma, v);
    } else {
        // alpha1 <= tol, or the step limit was hit.
        Givens r1{0, 1, 1.0f, 0.0f}, r2{0, 2, 1.0f, 0.0f};
        r1.compute_unconventional(b.m[0][1], b.m[1][1]);
        r1.rotate_rows(b);
        r1.rotate_columns(u);
        r2.compute_unconventional(b.m[0][2], b.m[2][2]);
        r2.rotate_rows(b);
        r2.rotate_columns(u);
        process(1, b, u, sigma, v);
        sort1(u, sigma, v);
    }
}

} // namespace

void polar_decompose(const Mat3& f, Mat3* rotation, Mat3* stretch)
{
    float sum = 0.0f;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) sum += fabsolute(f.m[i][j]);
    if (!(sum < __builtin_huge_valf())) { // NaN or infinity
        *rotation = mat3_identity();
        *stretch = mat3_identity();
        return;
    }
    Mat3 u, v;
    float sigma[3];
    svd3(f, u, sigma, v);
    const Mat3 vt = mat3_transpose(v);
    *rotation = mat3_mul(u, vt);
    Mat3 scaled = v;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) scaled.m[i][j] *= sigma[j];
    *stretch = mat3_mul(scaled, vt);
}

} // namespace flesh
} // namespace ages
