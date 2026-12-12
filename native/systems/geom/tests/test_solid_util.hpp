// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the solid and voxel tests: a loaded plugin, primitive meshes built
// straight into the library's mesh objects, and mesh measurements.
#ifndef AGES_GEOM_TEST_SOLID_UTIL_HPP
#define AGES_GEOM_TEST_SOLID_UTIL_HPP

#include <math.h>

#include "src/ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "Generators/SphereGenerator.h"
#include "DynamicMeshEditor.h"
#include "MeshQueries.h"
#include "test_host.hpp"

extern "C" const ages_plugin_desc* ages_plugin_get(uint32_t host_abi_major);

namespace solidtest {

using namespace ages::geom;

struct Fixture {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_geom_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_geom_report report{};
    ages_geom_exec exec{};

    explicit Fixture(int threads = 0) : host(threads)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_geom_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        report.size = sizeof(report);
        report.version = AGES_GEOM_REPORT_VERSION;
        exec.size = sizeof(exec);
        exec.version = AGES_GEOM_EXEC_VERSION;
        exec.report = &report;
        if (threads > 0) exec.flags = AGES_GEOM_EXEC_PARALLEL;
    }

    // Shuts the library down and checks that nothing leaked.
    ~Fixture()
    {
        desc->shutdown(ctx);
        if (host.live.load() != 0) std::fprintf(stderr, "leaked %lld allocations\n", (long long)host.live.load());
        CHECK(host.live.load() == 0);
    }

    ages_geom_mesh create()
    {
        ages_geom_mesh mesh{};
        CHECK(api->mesh_create(ctx, 0, &mesh) == AGES_OK);
        return mesh;
    }

    FDynamicMesh3& mesh(ages_geom_mesh handle)
    {
        MeshObject* object = find_mesh(ctx, handle);
        CHECK(object);
        return object->Mesh;
    }

    // An axis-aligned box with `n` vertices along each edge.
    ages_geom_mesh box(const FVector3d& center, const FVector3d& extents, int n = 2)
    {
        FGridBoxMeshGenerator generator;
        generator.Box = FOrientedBox3d(center, extents);
        generator.EdgeVertices = FIndex3i(n, n, n);
        generator.Generate();
        const ages_geom_mesh handle = create();
        mesh(handle).Copy(&generator);
        return handle;
    }

    ages_geom_mesh sphere(const FVector3d& center, double radius, int n = 16)
    {
        FSphereGenerator generator;
        generator.Radius = radius;
        generator.NumPhi = n;
        generator.NumTheta = n;
        generator.Generate();
        const ages_geom_mesh handle = create();
        FDynamicMesh3& m = mesh(handle);
        m.Copy(&generator);
        for (int vid : m.VertexIndicesItr()) m.SetVertex(vid, m.GetVertex(vid) + center);
        return handle;
    }
};

// Signed volume of a closed mesh; positive when it faces outward (the library's
// internal convention).
inline double volume(const FDynamicMesh3& mesh)
{
    return TMeshQueries<FDynamicMesh3>::GetVolumeArea(mesh).X;
}

inline int boundary_edges(const FDynamicMesh3& mesh)
{
    int count = 0;
    for (int eid : mesh.EdgeIndicesItr()) count += mesh.IsBoundaryEdge(eid) ? 1 : 0;
    return count;
}

inline bool valid(const FDynamicMesh3& mesh)
{
    return mesh.CheckValidity(FDynamicMesh3::FValidityOptions(true, false), EValidityCheckFailMode::ReturnOnly);
}

// Everything an export would read, in id order. Equal hashes mean equal output.
inline uint64_t hash_mesh(const FDynamicMesh3& mesh)
{
    uint64_t h = 1469598103934665603ull;
    auto add = [&h](const void* data, size_t size) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    };
    for (int vid : mesh.VertexIndicesItr()) {
        const FVector3d v = mesh.GetVertex(vid);
        add(&vid, sizeof(vid));
        add(&v.X, sizeof(double));
        add(&v.Y, sizeof(double));
        add(&v.Z, sizeof(double));
    }
    for (int tid : mesh.TriangleIndicesItr()) {
        const FIndex3i t = mesh.GetTriangle(tid);
        const int group = mesh.HasTriangleGroups() ? mesh.GetTriangleGroup(tid) : 0;
        const int row[5] = {tid, t.A, t.B, t.C, group};
        add(row, sizeof(row));
        if (!mesh.HasAttributes()) continue;
        if (mesh.Attributes()->HasMaterialID()) {
            const int material = mesh.Attributes()->GetMaterialID()->GetValue(tid);
            add(&material, sizeof(material));
        }
        for (int layer = 0; layer < mesh.Attributes()->NumUVLayers(); ++layer) {
            const auto* uvs = mesh.Attributes()->GetUVLayer(layer);
            if (!uvs->IsSetTriangle(tid)) continue;
            const FIndex3i e = uvs->GetTriangle(tid);
            for (int j = 0; j < 3; ++j) {
                const FVector2f uv = uvs->GetElement(e[j]);
                add(&e.A, sizeof(int));
                add(&uv.X, sizeof(float));
                add(&uv.Y, sizeof(float));
            }
        }
        const auto* normals = mesh.Attributes()->PrimaryNormals();
        if (normals && normals->IsSetTriangle(tid)) {
            const FIndex3i e = normals->GetTriangle(tid);
            for (int j = 0; j < 3; ++j) {
                const FVector3f n = normals->GetElement(e[j]);
                add(&n.X, sizeof(float));
                add(&n.Y, sizeof(float));
                add(&n.Z, sizeof(float));
            }
        }
    }
    return h;
}

inline bool near(double a, double b, double relative)
{
    const double scale = fabs(a) > fabs(b) ? fabs(a) : fabs(b);
    return fabs(a - b) <= relative * (scale > 1e-30 ? scale : 1e-30);
}

// A small deterministic generator for the randomised tests.
struct Random {
    uint64_t state;
    explicit Random(uint64_t seed) : state(seed * 2654435761u + 1) {}
    uint32_t next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint32_t)(state >> 16);
    }
    double uniform(double lo, double hi) { return lo + (hi - lo) * (next() / 4294967295.0); }
};

}  // namespace solidtest

#endif
