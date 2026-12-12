// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Math/Poisson.h (ComputeFiberField, Laplacian)
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Math/Krylov.h (LanczosCG)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Modifications: serial, only the muscle's own tets and vertices, plain conjugate
// gradients on the matrix-free Laplacian, and a basis instead of a direction.
#include "ages/flesh/fiber.hpp"

namespace ages {
namespace flesh {
namespace {

constexpr uint32_t kNone = 0xFFFFFFFFu;

struct Element {
    uint32_t v[4];   // local vertex indices
    float grad[4][3]; // gradient of each linear shape function (Dm^-T grad_N_hat)
    float measure;
};

float inner(const float* a, const float* b, uint32_t n)
{
    double s = 0.0;
    for (uint32_t i = 0; i < n; ++i) s += double(a[i]) * double(b[i]);
    return float(s);
}

// out = L in, with the rows and columns of fixed vertices removed when `project`.
void laplacian(const Array<Element>& elements, const Array<uint8_t>& fixed, const float* in, float* out, uint32_t n,
               bool project)
{
    for (uint32_t i = 0; i < n; ++i) out[i] = 0.0f;
    for (const Element& e : elements) {
        float g[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t k = 0; k < 4; ++k) {
            const float u = project && fixed[e.v[k]] ? 0.0f : in[e.v[k]];
            for (uint32_t a = 0; a < 3; ++a) g[a] += e.grad[k][a] * u;
        }
        for (uint32_t k = 0; k < 4; ++k)
            out[e.v[k]] += (e.grad[k][0] * g[0] + e.grad[k][1] * g[1] + e.grad[k][2] * g[2]) * e.measure;
    }
    if (project)
        for (uint32_t i = 0; i < n; ++i)
            if (fixed[i]) out[i] = 0.0f;
}

ages_vec3 normalized(ages_vec3 v, ages_vec3 fallback)
{
    const float len = __builtin_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!(len > 1e-10f)) return fallback;
    return {v.x / len, v.y / len, v.z / len};
}

ages_vec3 cross(ages_vec3 a, ages_vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

Mat3 basis(ages_vec3 f)
{
    const ages_vec3 helper = __builtin_fabsf(f.x) < 0.9f ? ages_vec3{1.0f, 0.0f, 0.0f} : ages_vec3{0.0f, 1.0f, 0.0f};
    const ages_vec3 s = normalized(cross(f, helper), {0.0f, 0.0f, 1.0f});
    const ages_vec3 t = cross(f, s);
    return {{{f.x, s.x, t.x}, {f.y, s.y, t.y}, {f.z, s.z, t.z}}};
}

} // namespace

ages_result fiber_field(Host host, const ages_vec3* rest, uint32_t vertex_count, const uint32_t (*tets)[4],
                        const uint32_t* muscle_tets, uint32_t muscle_tet_count, const uint32_t* origins,
                        uint32_t origin_count, const uint32_t* insertions, uint32_t insertion_count, Mat3* out_fibers)
{
    if (!origin_count || !insertion_count || !muscle_tet_count) return AGES_ERR_INVALID_ARG;

    Array<uint32_t> local(host);
    Array<Element> elements(host);
    if (!local.resize(vertex_count) || !elements.resize(muscle_tet_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < vertex_count; ++i) local[i] = kNone;
    uint32_t n = 0;
    for (uint32_t e = 0; e < muscle_tet_count; ++e) {
        const uint32_t* tet = tets[muscle_tets[e]];
        Element& element = elements[e];
        for (uint32_t k = 0; k < 4; ++k) {
            if (local[tet[k]] == kNone) local[tet[k]] = n++;
            element.v[k] = local[tet[k]];
        }
        const Mat3 dm = tet_edges(rest, tet);
        Mat3 inverse;
        if (!mat3_inverse(dm, &inverse)) inverse = mat3_identity();
        element.measure = __builtin_fabsf(mat3_det(dm)) / 6.0f;
        // Dm^-T applied to grad_N_hat = (-1,-1,-1), (1,0,0), (0,1,0), (0,0,1).
        for (uint32_t a = 0; a < 3; ++a) {
            element.grad[1][a] = inverse.m[0][a];
            element.grad[2][a] = inverse.m[1][a];
            element.grad[3][a] = inverse.m[2][a];
            element.grad[0][a] = -(inverse.m[0][a] + inverse.m[1][a] + inverse.m[2][a]);
        }
    }

    // u = 1 on the origin, 2 on the insertion; those vertices are fixed.
    Array<float> u(host), r(host), d(host), q(host), bc(host);
    Array<uint8_t> fixed(host);
    if (!u.resize(n) || !r.resize(n) || !d.resize(n) || !q.resize(n) || !bc.resize(n) || !fixed.resize(n))
        return AGES_ERR_OUT_OF_MEMORY;
    uint32_t fixed_origins = 0, fixed_insertions = 0;
    for (uint32_t i = 0; i < origin_count; ++i)
        if (local[origins[i]] != kNone) {
            bc[local[origins[i]]] = 1.0f;
            fixed[local[origins[i]]] = 1;
            ++fixed_origins;
        }
    for (uint32_t i = 0; i < insertion_count; ++i)
        if (local[insertions[i]] != kNone) {
            bc[local[insertions[i]]] = 2.0f;
            fixed[local[insertions[i]]] = 1;
            ++fixed_insertions;
        }

    if (fixed_origins && fixed_insertions) {
        // Solve L_free u = -(L bc)_free.
        laplacian(elements, fixed, bc.data(), r.data(), n, false);
        for (uint32_t i = 0; i < n; ++i) {
            r[i] = fixed[i] ? 0.0f : -r[i];
            d[i] = r[i];
        }
        float rr = inner(r.data(), r.data(), n);
        const float stop = rr * 1e-12f;
        for (uint32_t it = 0; it < 400u && rr > stop && rr > 0.0f; ++it) {
            laplacian(elements, fixed, d.data(), q.data(), n, true);
            const float dq = inner(d.data(), q.data(), n);
            if (!(dq > 0.0f)) break;
            const float alpha = rr / dq;
            for (uint32_t i = 0; i < n; ++i) {
                u[i] += alpha * d[i];
                r[i] -= alpha * q[i];
            }
            const float next = inner(r.data(), r.data(), n);
            const float beta = next / rr;
            rr = next;
            for (uint32_t i = 0; i < n; ++i) d[i] = r[i] + beta * d[i];
        }
        for (uint32_t i = 0; i < n; ++i)
            if (fixed[i]) u[i] = bc[i];
    }

    ages_vec3 from{0.0f, 0.0f, 0.0f}, to{0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < origin_count; ++i) {
        from.x += rest[origins[i]].x / float(origin_count);
        from.y += rest[origins[i]].y / float(origin_count);
        from.z += rest[origins[i]].z / float(origin_count);
    }
    for (uint32_t i = 0; i < insertion_count; ++i) {
        to.x += rest[insertions[i]].x / float(insertion_count);
        to.y += rest[insertions[i]].y / float(insertion_count);
        to.z += rest[insertions[i]].z / float(insertion_count);
    }
    const ages_vec3 along = normalized({to.x - from.x, to.y - from.y, to.z - from.z}, {1.0f, 0.0f, 0.0f});

    for (uint32_t e = 0; e < muscle_tet_count; ++e) {
        const Element& element = elements[e];
        ages_vec3 g{0.0f, 0.0f, 0.0f};
        for (uint32_t k = 0; k < 4; ++k) {
            g.x += element.grad[k][0] * u[element.v[k]];
            g.y += element.grad[k][1] * u[element.v[k]];
            g.z += element.grad[k][2] * u[element.v[k]];
        }
        out_fibers[e] = basis(normalized(g, along));
    }
    return AGES_OK;
}

} // namespace flesh
} // namespace ages
