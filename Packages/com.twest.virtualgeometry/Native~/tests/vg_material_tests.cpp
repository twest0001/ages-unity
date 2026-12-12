// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Native checks of the meshoptimizer calls the virtual geometry builder (Editor/Builder/VGMeshBuilder.cs) makes for
// materials, with the same options and vertex flags:
//   1. trim sheet: the seam-crossing retry (Permissive) with UV-seam vertices tagged Protect never stretches a triangle
//      over two UV islands; without Protect (the old retry) it does, which smeared the showcase pyramid's trim sheets.
//   2. faceted: normal-only seams still collapse in the protected retry (the LOD count the retry exists for).
//   3. masked cards: with LockBorder and without Prune (masked slots) every leaf card survives simplification with its
//      full area and UVs; without them cards collapse along their open borders into slivers (far-foliage speckles).
//   4. tangents: meshopt_generateTangents follows Unity's convention (bitangent = cross(n, t) * w) on plain and
//      mirrored UVs, as the resolve's normal mapping assumes.
// Prints one AGES-PASS / AGES-FAIL line per check; exit code = number of failures.
#include "../meshoptimizer/src/meshoptimizer.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace
{
int g_failures = 0;

void check(bool ok, const char* name, const char* detail)
{
    printf("AGES-%s vg %s: %s\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok)
        g_failures++;
}

struct Vertex
{
    float p[3];
    float n[3];
    float uv[2];
};

struct Mesh
{
    std::vector<Vertex> vertices;
    std::vector<unsigned int> indices;
    std::vector<int> island; // per vertex: UV island (trim region / card) it belongs to
};

const unsigned char kLock = meshopt_SimplifyVertex_Lock;
const unsigned char kProtect = meshopt_SimplifyVertex_Protect;

// Vertices sharing a position but not a UV: the builder's uvSeam test (exact compare, by position).
std::vector<unsigned char> uvSeamFlags(const Mesh& m)
{
    std::vector<unsigned int> remap(m.vertices.size());
    meshopt_generatePositionRemap(remap.data(), &m.vertices[0].p[0], m.vertices.size(), sizeof(Vertex));
    std::vector<bool> seam(m.vertices.size(), false);
    for (size_t i = 0; i < m.vertices.size(); ++i)
    {
        const Vertex& a = m.vertices[i];
        const Vertex& b = m.vertices[remap[i]];
        if (a.uv[0] != b.uv[0] || a.uv[1] != b.uv[1])
            seam[remap[i]] = true;
    }
    std::vector<unsigned char> flags(m.vertices.size(), 0);
    for (size_t i = 0; i < m.vertices.size(); ++i)
        if (seam[remap[i]])
            flags[i] = kProtect;
    return flags;
}

// The builder's call: positions + normal attributes (weight 0.5, UV weight 0), absolute error, no error limit.
std::vector<unsigned int> simplify(const Mesh& m, size_t targetTriangles, unsigned int options, const std::vector<unsigned char>* flags)
{
    std::vector<float> attributes(m.vertices.size() * 3);
    for (size_t i = 0; i < m.vertices.size(); ++i)
        memcpy(&attributes[i * 3], m.vertices[i].n, 12);
    const float weights[3] = {0.5f, 0.5f, 0.5f};
    std::vector<unsigned int> out(m.indices.size());
    float error = 0.f;
    size_t count = meshopt_simplifyWithAttributes(out.data(), m.indices.data(), m.indices.size(), &m.vertices[0].p[0], m.vertices.size(),
        sizeof(Vertex), attributes.data(), 12, weights, 3, flags ? flags->data() : nullptr, targetTriangles * 3, 3.0e38f, options, &error);
    out.resize(count);
    return out;
}

int smeared(const Mesh& m, const std::vector<unsigned int>& tris)
{
    int bad = 0;
    for (size_t t = 0; t < tris.size(); t += 3)
    {
        int a = m.island[tris[t]], b = m.island[tris[t + 1]], c = m.island[tris[t + 2]];
        if (a != b || b != c)
            bad++;
    }
    return bad;
}

double area(const Mesh& m, const std::vector<unsigned int>& tris)
{
    double sum = 0;
    for (size_t t = 0; t < tris.size(); t += 3)
    {
        const float* a = m.vertices[tris[t]].p;
        const float* b = m.vertices[tris[t + 1]].p;
        const float* c = m.vertices[tris[t + 2]].p;
        double u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        double x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
        sum += 0.5 * sqrt(x * x + y * y + z * z);
    }
    return sum;
}

// A stepped pyramid shell of n x n-subdivided faces: every face is its own UV island (a region of a 4x4 trim sheet)
// with its own face normal, as exported trim-sheet architecture is. Interior vertices are free; face borders are
// UV seams (and normal seams).
Mesh trimPyramid(int steps, int n)
{
    Mesh m;
    int islandId = 0;
    auto face = [&](const float o[3], const float du[3], const float dv[3], float bump)
    {
        float nx = du[1] * dv[2] - du[2] * dv[1], ny = du[2] * dv[0] - du[0] * dv[2], nz = du[0] * dv[1] - du[1] * dv[0];
        float len = sqrtf(nx * nx + ny * ny + nz * nz);
        int region = islandId % 16;
        float u0 = 0.25f * (region % 4), v0 = 0.25f * (region / 4);
        unsigned int base = unsigned(m.vertices.size());
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i)
            {
                float s = float(i) / n, t = float(j) / n;
                // A gentle bulge inside the face (zero on its border) so simplification has error to spend.
                float h = bump * sinf(3.14159f * s) * sinf(3.14159f * t);
                Vertex v;
                for (int k = 0; k < 3; ++k)
                    v.p[k] = o[k] + du[k] * s + dv[k] * t;
                v.p[0] += nx / len * h; v.p[1] += ny / len * h; v.p[2] += nz / len * h;
                v.n[0] = nx / len; v.n[1] = ny / len; v.n[2] = nz / len;
                v.uv[0] = u0 + 0.24f * s; v.uv[1] = v0 + 0.24f * t;
                m.vertices.push_back(v);
                m.island.push_back(islandId);
            }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                unsigned int a = base + j * (n + 1) + i, b = a + 1, c = a + (n + 1), d = c + 1;
                unsigned int q[6] = {a, b, d, a, d, c};
                m.indices.insert(m.indices.end(), q, q + 6);
            }
        islandId++;
    };
    for (int s = 0; s < steps; ++s)
    {
        float half = float(steps - s), y0 = float(s), y1 = float(s + 1);
        // four risers (vertical) and the tread ring's four sides, as quads facing outwards
        for (int side = 0; side < 4; ++side)
        {
            float c = side < 2 ? 1.f : -1.f;
            bool alongX = side % 2 == 0;
            float o[3], du[3], dv[3] = {0, 1, 0};
            if (alongX) { o[0] = -half * c; o[1] = y0; o[2] = half * c; du[0] = 2 * half * c; du[1] = 0; du[2] = 0; }
            else { o[0] = half * c; o[1] = y0; o[2] = half * c; du[0] = 0; du[1] = 0; du[2] = -2 * half * c; }
            face(o, du, dv, 0.05f);
            float inner = half - 1.f;
            if (inner > 0.f)
            {
                float ot[3], ut[3], vt[3];
                if (alongX) { ot[0] = -half * c; ot[1] = y1; ot[2] = half * c; ut[0] = 2 * half * c; ut[1] = 0; ut[2] = 0; vt[0] = 0; vt[1] = 0; vt[2] = -c; }
                else { ot[0] = half * c; ot[1] = y1; ot[2] = half * c; ut[0] = 0; ut[1] = 0; ut[2] = -2 * half * c; vt[0] = -c; vt[1] = 0; vt[2] = 0; }
                face(ot, ut, vt, 0.02f);
            }
        }
    }
    return m;
}

// A displaced grid exported faceted: every triangle has its own three vertices (face normal), UVs continuous.
Mesh facetedGrid(int n)
{
    Mesh m;
    auto P = [&](int i, int j, float* p)
    {
        float x = 10.f * i / n - 5.f, z = 10.f * j / n - 5.f;
        p[0] = x; p[1] = 0.4f * sinf(x) * cosf(z); p[2] = z;
    };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
        {
            int c[6][2] = {{i, j}, {i + 1, j + 1}, {i + 1, j}, {i, j}, {i, j + 1}, {i + 1, j + 1}};
            for (int t = 0; t < 2; ++t)
            {
                Vertex v[3];
                for (int k = 0; k < 3; ++k)
                {
                    P(c[t * 3 + k][0], c[t * 3 + k][1], v[k].p);
                    v[k].uv[0] = float(c[t * 3 + k][0]) / n; v[k].uv[1] = float(c[t * 3 + k][1]) / n;
                }
                float u[3] = {v[1].p[0] - v[0].p[0], v[1].p[1] - v[0].p[1], v[1].p[2] - v[0].p[2]};
                float w[3] = {v[2].p[0] - v[0].p[0], v[2].p[1] - v[0].p[1], v[2].p[2] - v[0].p[2]};
                float nx = u[1] * w[2] - u[2] * w[1], ny = u[2] * w[0] - u[0] * w[2], nz = u[0] * w[1] - u[1] * w[0];
                float len = sqrtf(nx * nx + ny * ny + nz * nz);
                for (int k = 0; k < 3; ++k)
                {
                    v[k].n[0] = nx / len; v[k].n[1] = ny / len; v[k].n[2] = nz / len;
                    m.indices.push_back(unsigned(m.vertices.size()));
                    m.vertices.push_back(v[k]);
                    m.island.push_back(0);
                }
            }
        }
    return m;
}

// A curved grid exported with per-face UVs: every quad is its own trim-sheet region (UV island), normals smooth. Every
// interior vertex is a UV seam where four islands meet.
Mesh perFaceUvGrid(int n)
{
    Mesh m;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
        {
            int region = (i * 7 + j * 3) % 16;
            float u0 = 0.25f * (region % 4), v0 = 0.25f * (region / 4);
            unsigned int base = unsigned(m.vertices.size());
            int c[4][2] = {{i, j}, {i + 1, j}, {i + 1, j + 1}, {i, j + 1}};
            for (int k = 0; k < 4; ++k)
            {
                Vertex v;
                float x = 10.f * c[k][0] / n - 5.f, z = 10.f * c[k][1] / n - 5.f;
                v.p[0] = x; v.p[1] = 0.6f * sinf(0.7f * x) * cosf(0.5f * z); v.p[2] = z;
                float dx = 0.42f * cosf(0.7f * x) * cosf(0.5f * z), dz = -0.3f * sinf(0.7f * x) * sinf(0.5f * z);
                float len = sqrtf(dx * dx + 1.f + dz * dz);
                v.n[0] = -dx / len; v.n[1] = 1.f / len; v.n[2] = -dz / len;
                v.uv[0] = u0 + 0.24f * (c[k][0] - i); v.uv[1] = v0 + 0.24f * (c[k][1] - j);
                m.vertices.push_back(v);
                m.island.push_back(j * n + i);
            }
            unsigned int q[6] = {base, base + 2, base + 1, base, base + 3, base + 2};
            m.indices.insert(m.indices.end(), q, q + 6);
        }
    return m;
}

// Separate leaf cards (two triangles each, UVs 0..1) scattered on a ground grid: a masked foliage part.
Mesh cards(int count)
{
    Mesh m;
    unsigned int seed = 12345;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.f; };
    for (int c = 0; c < count; ++c)
    {
        float x = rnd() * 20.f - 10.f, z = rnd() * 20.f - 10.f, y = rnd() * 2.f, s = 0.05f + 0.1f * rnd(), a = rnd() * 6.283f;
        float ux = cosf(a) * s, uz = sinf(a) * s;
        unsigned int base = unsigned(m.vertices.size());
        float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int k = 0; k < 4; ++k)
        {
            Vertex v;
            float sx = corners[k][0] * 2.f - 1.f, sy = corners[k][1] * 2.f;
            v.p[0] = x + ux * sx; v.p[1] = y + s * sy; v.p[2] = z + uz * sx;
            v.n[0] = -sinf(a); v.n[1] = 0; v.n[2] = cosf(a);
            v.uv[0] = corners[k][0]; v.uv[1] = corners[k][1];
            m.vertices.push_back(v);
            m.island.push_back(c);
        }
        unsigned int q[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        m.indices.insert(m.indices.end(), q, q + 6);
    }
    return m;
}

void testTrimSheet()
{
    unsigned int permissive = meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune;
    char text[320];
    // Subdivided faces: the protected retry simplifies inside every face and leaves the islands' borders alone.
    {
        Mesh m = trimPyramid(4, 8);
        size_t triangles = m.indices.size() / 3;
        std::vector<unsigned char> protect = uvSeamFlags(m);
        auto fixed = simplify(m, triangles / 4, permissive, &protect);
        int bad = smeared(m, fixed);
        double a0 = area(m, m.indices), a1 = area(m, fixed);
        snprintf(text, sizeof text, "%zu tris (8x8 per face) -> %zu tris (%.0f%%), %d span two UV islands, area %+.2f%%", triangles,
            fixed.size() / 3, 100.0 * fixed.size() / 3 / triangles, bad, 100.0 * (a1 - a0) / a0);
        check(bad == 0 && fixed.size() / 3 < triangles * 0.6 && fabs(a1 - a0) / a0 < 0.02, "trim sheet protected retry simplifies", text);
    }
    // Per-face UVs (or a coarse level whose faces are down to a few triangles): every step must cross UV seams. The
    // old retry (no Protect) does and stretches triangles over islands; the protected retry keeps every triangle in its
    // island (a group that cannot simplify then stays as it is: the builder carries it forward unchanged).
    {
        Mesh m = perFaceUvGrid(16);
        size_t triangles = m.indices.size() / 3;
        std::vector<unsigned char> none(m.vertices.size(), 0);
        std::vector<unsigned char> protect = uvSeamFlags(m);
        auto old = simplify(m, triangles / 4, permissive, &none);
        auto fixed = simplify(m, triangles / 4, permissive, &protect);
        int oldBad = smeared(m, old), fixedBad = smeared(m, fixed);
        snprintf(text, sizeof text, "%zu tris (per-face UVs): old retry -> %zu tris, %d span two UV islands", triangles, old.size() / 3, oldBad);
        check(oldBad > 0, "trim sheet control (old retry smears)", text);
        snprintf(text, sizeof text, "protected retry -> %zu tris, %d span two UV islands", fixed.size() / 3, fixedBad);
        check(fixedBad == 0, "trim sheet protected retry never smears", text);
    }
}

void testFaceted()
{
    Mesh m = facetedGrid(48);
    size_t triangles = m.indices.size() / 3;
    std::vector<unsigned char> protect = uvSeamFlags(m);
    int protectedCount = 0;
    for (unsigned char f : protect) protectedCount += f != 0;
    auto strict = simplify(m, triangles / 4, meshopt_SimplifyErrorAbsolute, nullptr);
    auto retry = simplify(m, triangles / 4, meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune, &protect);
    char text[256];
    snprintf(text, sizeof text, "%zu tris, %d protected vertices; strict -> %zu tris, protected retry -> %zu tris", triangles, protectedCount,
        strict.size() / 3, retry.size() / 3);
    check(protectedCount == 0 && strict.size() / 3 > triangles * 0.85 && retry.size() / 3 < triangles * 0.4, "faceted normal seams collapse", text);
}

void testMaskedCards()
{
    Mesh m = cards(400);
    size_t triangles = m.indices.size() / 3;
    std::vector<unsigned char> protect = uvSeamFlags(m);
    // The builder's options for a masked slot: open borders locked, no pruning (both passes).
    unsigned int masked = meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyLockBorder;
    auto kept = simplify(m, triangles / 4, masked, &protect);
    auto opaque = simplify(m, triangles / 4, meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune, &protect);
    double a0 = area(m, m.indices), aKept = area(m, kept), aOpaque = area(m, opaque);
    std::set<int> cardsLeft;
    for (unsigned int v : kept) cardsLeft.insert(m.island[v]);
    char text[256];
    snprintf(text, sizeof text, "%zu tris; masked options -> %zu tris, %zu/400 cards, area %.1f%%, %d smeared; opaque options -> %zu tris, area %.1f%%",
        triangles, kept.size() / 3, cardsLeft.size(), 100.0 * aKept / a0, smeared(m, kept), opaque.size() / 3, 100.0 * aOpaque / a0);
    check(cardsLeft.size() == 400 && fabs(aKept - a0) / a0 < 0.001 && smeared(m, kept) == 0 && aOpaque < a0 * 0.8, "masked cards keep coverage", text);
}

void testTangents()
{
    // Quad in the XY plane facing +Z; UV u along +X, v along +Y. Second copy with U mirrored.
    float pos[4][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    float nrm[4][3] = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    float uvMirror[4][2] = {{1, 0}, {0, 0}, {0, 1}, {1, 1}};
    unsigned int idx[6] = {0, 1, 2, 0, 2, 3};
    float t[6 * 4], tm[6 * 4];
    meshopt_generateTangents(t, idx, 6, &pos[0][0], 4, 12, &nrm[0][0], 12, &uv[0][0], 8, 0);
    meshopt_generateTangents(tm, idx, 6, &pos[0][0], 4, 12, &nrm[0][0], 12, &uvMirror[0][0], 8, 0);
    bool ok = true;
    for (int c = 0; c < 6; ++c)
    {
        // bitangent = cross(n, t) * w must point along +V (= +Y) in both cases
        float by = (nrm[0][2] * t[c * 4 + 0] - nrm[0][0] * t[c * 4 + 2]) * t[c * 4 + 3];
        float bym = (nrm[0][2] * tm[c * 4 + 0] - nrm[0][0] * tm[c * 4 + 2]) * tm[c * 4 + 3];
        ok &= fabsf(t[c * 4] - 1.f) < 1e-4f && t[c * 4 + 3] > 0.f && by > 0.99f;
        ok &= fabsf(tm[c * 4] + 1.f) < 1e-4f && tm[c * 4 + 3] < 0.f && bym > 0.99f;
    }
    char text[256];
    snprintf(text, sizeof text, "plain t=(%.2f,%.2f,%.2f) w=%+.0f, mirrored t=(%.2f,%.2f,%.2f) w=%+.0f; bitangent = cross(n,t)*w = +V in both",
        t[0], t[1], t[2], t[3], tm[0], tm[1], tm[2], tm[3]);
    check(ok, "tangents follow Unity's convention", text);
}
} // namespace

int main()
{
    testTrimSheet();
    testFaceted();
    testMaskedCards();
    testTangents();
    printf("vg material tests: %d failure(s)\n", g_failures);
    return g_failures;
}
