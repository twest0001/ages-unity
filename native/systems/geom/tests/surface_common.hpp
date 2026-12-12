// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared pieces of the surface op tests: a plugin fixture, test meshes written
// straight into the library's mesh objects, and a byte dump of a mesh.
#ifndef AGES_GEOM_TEST_SURFACE_COMMON_HPP
#define AGES_GEOM_TEST_SURFACE_COMMON_HPP

#include <math.h>

#include <map>
#include <utility>
#include <vector>

#include "src/ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "test_host.hpp"

AGES_PLUGIN_ENTRY(geom);  // defined by plugin.cpp

namespace surface_test {

using ages::geom::FDynamicMesh3;
using ages::geom::FIndex3i;

struct Vec {
    double x, y, z;
};
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double length(Vec a) { return sqrt(dot(a, a)); }
inline Vec normalized(Vec a)
{
    const double l = length(a);
    return l > 0 ? Vec{a.x / l, a.y / l, a.z / l} : a;
}

// An indexed mesh in host order: outward = cross(b - a, c - a) (AGES_GEOM_FACING_AB_AC).
// UVs are per corner so that seams can be expressed; equal values weld.
struct TriMesh {
    std::vector<Vec> positions;
    std::vector<int> indices;     // 3 per triangle
    std::vector<float> uvs;       // 2 per corner
    std::vector<float> normals;   // 3 per corner
    int triangle(int a, int b, int c)
    {
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
        return (int)indices.size() / 3 - 1;
    }
    void corner(Vec n, double u, double v)
    {
        normals.insert(normals.end(), {(float)n.x, (float)n.y, (float)n.z});
        uvs.insert(uvs.end(), {(float)u, (float)v});
    }
};

// Unit sphere from a subdivided octahedron-like grid: level n gives 8 * n * n triangles.
inline TriMesh sphere(int n, double noise = 0.0)
{
    TriMesh m;
    std::map<std::pair<long, std::pair<long, long>>, int> weld;
    auto vertex = [&](Vec p) {
        const auto key = std::make_pair(lround(p.x * 1e7), std::make_pair(lround(p.y * 1e7), lround(p.z * 1e7)));
        auto it = weld.find(key);
        if (it != weld.end()) return it->second;
        const int id = (int)m.positions.size();
        const Vec u = normalized(p);
        const double r = 1.0 + noise * sin(17.0 * u.x) * sin(13.0 * u.y) * sin(11.0 * u.z);
        m.positions.push_back({u.x * r, u.y * r, u.z * r});
        weld[key] = id;
        return id;
    };
    for (int octant = 0; octant < 8; ++octant) {
        const double sx = octant & 1 ? -1 : 1, sy = octant & 2 ? -1 : 1, sz = octant & 4 ? -1 : 1;
        auto at = [&](int i, int j) {
            const int k = n - i - j;
            return vertex(normalized({sx * i / n, sy * j / n, sz * k / n}));
        };
        auto emit = [&](int a, int b, int c) {
            const Vec face = cross(m.positions[b] - m.positions[a], m.positions[c] - m.positions[a]);
            const Vec centre = {m.positions[a].x + m.positions[b].x + m.positions[c].x,
                                m.positions[a].y + m.positions[b].y + m.positions[c].y,
                                m.positions[a].z + m.positions[b].z + m.positions[c].z};
            if (dot(face, centre) < 0) {
                const int t = b;
                b = c;
                c = t;
            }
            m.triangle(a, b, c);
            const int corners[3] = {a, b, c};
            for (int v : corners) {
                const Vec p = normalized(m.positions[v]);
                // Octahedral-style planar UVs, one island per octant.
                const double d = fabs(p.x) + fabs(p.y) + fabs(p.z);
                m.corner(p, 0.25 * (octant & 3) + 0.2 * fabs(p.x) / d, 0.5 * (octant >> 2) + 0.4 * fabs(p.y) / d);
            }
        };
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j + i < n; ++j) {
                emit(at(i, j), at(i + 1, j), at(i, j + 1));
                if (i + j + 2 <= n) emit(at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
            }
        }
    }
    return m;
}

// Unit cube with per-face normals and one UV square per face.
inline TriMesh cube()
{
    TriMesh m;
    for (int i = 0; i < 8; ++i) m.positions.push_back({(double)(i & 1), (double)((i >> 1) & 1), (double)((i >> 2) & 1)});
    const int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int f = 0; f < 6; ++f) {
        const int* q = faces[f];
        Vec n = normalized(cross(m.positions[q[1]] - m.positions[q[0]], m.positions[q[2]] - m.positions[q[0]]));
        const double u0 = (f % 3) / 3.0, v0 = (f / 3) / 2.0;
        const double uv[4][2] = {{u0, v0}, {u0 + 0.3, v0}, {u0 + 0.3, v0 + 0.45}, {u0, v0 + 0.45}};
        const int tris[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (const auto& t : tris) {
            m.triangle(q[t[0]], q[t[1]], q[t[2]]);
            for (int c : t) m.corner(n, uv[c][0], uv[c][1]);
        }
    }
    return m;
}

// A wavy height field whose right half has mirrored UVs (tangent w = -1 there).
inline TriMesh mirrored_wave(int n)
{
    TriMesh m;
    auto height = [](double x, double z) { return 0.15 * sin(7 * x) * cos(5 * z) + 0.05 * sin(23 * x + z); };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const double x = (double)i / n, z = (double)j / n;
            m.positions.push_back({x, height(x, z), z});
        }
    }
    auto emit = [&](int a, int b, int c, bool mirrored) {
        m.triangle(a, b, c);
        const int corners[3] = {a, b, c};
        for (int v : corners) {
            const Vec p = m.positions[v];
            const double e = 1e-5;
            const Vec nrm = normalized({-(height(p.x + e, p.z) - height(p.x - e, p.z)) / (2 * e), 1.0,
                                        -(height(p.x, p.z + e) - height(p.x, p.z - e)) / (2 * e)});
            m.corner(nrm, mirrored ? 1.0 - p.x : p.x, p.z);
        }
    };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            const bool mirrored = i >= n / 2;
            // +y is outward.
            emit(a, c, b, mirrored);
            emit(b, c, d, mirrored);
        }
    }
    return m;
}

// Writes src as the library stores it: b and c swapped (outward = cross(c - a, b - a)),
// UV and normal overlays welded where a vertex has equal values.
inline void to_dynamic_mesh(const TriMesh& src, FDynamicMesh3& mesh, bool with_normals = true, bool with_uvs = true)
{
    mesh.Clear();
    for (const Vec& p : src.positions) mesh.AppendVertex(FVector3d(p.x, p.y, p.z));
    mesh.EnableAttributes();
    mesh.Attributes()->SetNumUVLayers(with_uvs ? 1 : 0);
    auto* normals = mesh.Attributes()->PrimaryNormals();
    auto* uvs = with_uvs ? mesh.Attributes()->GetUVLayer(0) : nullptr;
    std::map<std::pair<int, std::pair<float, std::pair<float, float>>>, int> normal_ids, uv_ids;
    const int order[3] = {0, 2, 1};
    for (size_t t = 0; t < src.indices.size() / 3; ++t) {
        FIndex3i tri, ntri, uvtri;
        for (int k = 0; k < 3; ++k) {
            const size_t corner = 3 * t + order[k];
            const int v = src.indices[corner];
            tri[k] = v;
            if (with_normals) {
                const float* n = &src.normals[3 * corner];
                const auto key = std::make_pair(v, std::make_pair(n[0], std::make_pair(n[1], n[2])));
                auto it = normal_ids.find(key);
                ntri[k] = it != normal_ids.end() ? it->second
                                                 : (normal_ids[key] = normals->AppendElement(FVector3f(n[0], n[1], n[2])));
            }
            if (with_uvs) {
                const float* u = &src.uvs[2 * corner];
                const auto key = std::make_pair(v, std::make_pair(u[0], std::make_pair(u[1], 0.0f)));
                auto it = uv_ids.find(key);
                uvtri[k] = it != uv_ids.end() ? it->second : (uv_ids[key] = uvs->AppendElement(FVector2f(u[0], u[1])));
            }
        }
        const int tid = mesh.AppendTriangle(tri.A, tri.B, tri.C);
        CHECK(tid >= 0);
        if (with_normals) normals->SetTriangle(tid, ntri);
        if (with_uvs) uvs->SetTriangle(tid, uvtri);
    }
}

// Everything a host could see of a mesh, for byte comparisons.
inline std::vector<uint8_t> dump(const FDynamicMesh3& mesh)
{
    std::vector<uint8_t> out;
    auto put = [&](const void* p, size_t n) {
        out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
    };
    auto put_int = [&](int v) { put(&v, sizeof(v)); };
    for (int v : mesh.VertexIndicesItr()) {
        const FVector3d p = mesh.GetVertex(v);
        put_int(v);
        put(&p.X, sizeof(double));
        put(&p.Y, sizeof(double));
        put(&p.Z, sizeof(double));
    }
    for (int t : mesh.TriangleIndicesItr()) {
        const FIndex3i tri = mesh.GetTriangle(t);
        put_int(t);
        put_int(tri.A);
        put_int(tri.B);
        put_int(tri.C);
    }
    const auto* attributes = mesh.Attributes();
    if (!attributes) return out;
    auto put_overlay = [&](const auto* overlay) {
        for (int e : overlay->ElementIndicesItr()) {
            const auto value = overlay->GetElement(e);  // packed floats
            put_int(e);
            put_int(overlay->GetParentVertex(e));
            put(&value, sizeof(value));
        }
        for (int t : mesh.TriangleIndicesItr()) {
            const FIndex3i tri = overlay->GetTriangle(t);
            put_int(tri.A);
            put_int(tri.B);
            put_int(tri.C);
        }
    };
    for (int i = 0; i < attributes->NumNormalLayers(); ++i) put_overlay(attributes->GetNormalLayer(i));
    for (int i = 0; i < attributes->NumUVLayers(); ++i) put_overlay(attributes->GetUVLayer(i));
    return out;
}

// Two-sided sampled distance between two surfaces (vertices, edge midpoints and
// triangle centroids of each against the other).
inline double hausdorff(const FDynamicMesh3& a, const FDynamicMesh3& b)
{
    double worst = 0.0;
    auto one_way = [&](const FDynamicMesh3& from, const FDynamicMesh3& to) {
        ages::geom::FDynamicMeshAABBTree3 tree(&to, true);
        auto sample = [&](const FVector3d& p) {
            double d = 0.0;
            CHECK(tree.FindNearestTriangle(p, d) >= 0);
            if (d > worst) worst = d;
        };
        for (int v : from.VertexIndicesItr()) sample(from.GetVertex(v));
        for (int e : from.EdgeIndicesItr()) sample(from.GetEdgePoint(e, 0.5));
        for (int t : from.TriangleIndicesItr()) sample(from.GetTriCentroid(t));
    };
    one_way(a, b);
    one_way(b, a);
    return sqrt(worst);
}

// Signed volume with the library's facing (outward = cross(c - a, b - a)).
inline double volume(const FDynamicMesh3& mesh)
{
    double six = 0.0;
    for (int t : mesh.TriangleIndicesItr()) {
        FVector3d a, b, c;
        mesh.GetTriVertices(t, a, b, c);
        six += dot({a.X, a.Y, a.Z}, cross({c.X, c.Y, c.Z}, {b.X, b.Y, b.Z}));
    }
    return six / 6.0;
}

// One plugin instance over a counting host (threads > 0: 4-thread parallel_for).
struct Fixture {
    TestHost host;
    const ages_geom_api* api = nullptr;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Fixture(int threads = 0) : host(threads)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_geom_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Fixture()
    {
        desc->shutdown(ctx);
        CHECK(host.live.load() == 0);
    }
    ages_geom_mesh create()
    {
        ages_geom_mesh mesh{};
        CHECK(api->mesh_create(ctx, 0, &mesh) == AGES_OK);
        return mesh;
    }
    ages_geom_mesh create(const TriMesh& src, bool with_normals = true, bool with_uvs = true)
    {
        const ages_geom_mesh mesh = create();
        to_dynamic_mesh(src, get(mesh), with_normals, with_uvs);
        return mesh;
    }
    FDynamicMesh3& get(ages_geom_mesh mesh)
    {
        ages::geom::MeshObject* object = ages::geom::find_mesh(ctx, mesh);
        CHECK(object != nullptr);
        return object->Mesh;
    }
};

// A zeroed options or exec struct with its header set.
template <class T>
T options(uint32_t version)
{
    T t{};
    t.size = sizeof(T);
    t.version = version;
    return t;
}

}  // namespace surface_test

#endif
