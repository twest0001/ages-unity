// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The order-dependent ParallelFor sites (docs/systems/geom/parallel-sites.md):
// each gives the same bytes serially and on a 4-thread parallel_for.
#include "src/ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "test_geom.hpp"

AGES_PLUGIN_ENTRY(geom);

using namespace ages::geom;

namespace {

constexpr int kSide = 101;  // vertices per side: several chunks of 1024

int vid(int x, int y) { return y * kSide + x; }

// A bumpy grid with one shared normal and UV element per vertex.
void grid(FDynamicMesh3& mesh)
{
    Rng rng(5);
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
            mesh.AppendVertex(FVector3d(x + rng.range(-0.3f, 0.3f), y + rng.range(-0.3f, 0.3f), rng.range(-1, 1)));
    for (int y = 0; y + 1 < kSide; ++y)
        for (int x = 0; x + 1 < kSide; ++x) {
            mesh.AppendTriangle(vid(x, y), vid(x + 1, y), vid(x + 1, y + 1));
            mesh.AppendTriangle(vid(x, y), vid(x + 1, y + 1), vid(x, y + 1));
        }
    mesh.EnableAttributes();
    for (int v = 0; v < mesh.MaxVertexID(); ++v) {
        mesh.Attributes()->PrimaryNormals()->AppendElement(FVector3f(0, 0, 1));
        mesh.Attributes()->PrimaryUV()->AppendElement(FVector2f(0, 0));
    }
    for (int t : mesh.TriangleIndicesItr()) {
        const FIndex3i tri = mesh.GetTriangle(t);
        CHECK(mesh.Attributes()->PrimaryNormals()->SetTriangle(t, tri) == EMeshResult::Ok);
        CHECK(mesh.Attributes()->PrimaryUV()->SetTriangle(t, tri) == EMeshResult::Ok);
    }
}

// Gives every third vertex a second UV element on parts of its fan, so that each
// element is used by two separate runs of triangles (a bowtie in the overlay).
void make_bowties(FDynamicMesh3& mesh)
{
    FDynamicMeshUVOverlay* uv = mesh.Attributes()->PrimaryUV();
    for (int y = 1; y + 1 < kSide; y += 3)
        for (int x = 1; x + 1 < kSide; x += 3) {
            const int v = vid(x, y);
            const int other = uv->AppendElement(FVector2f(1, 1));
            TArray<int> tris;
            TArray<int> groups;
            TArray<bool> loop;
            CHECK(mesh.GetVtxContiguousTriangles(v, tris, groups, loop) == EMeshResult::Ok);
            CHECK(tris.Num() == 6);
            for (int i : {1, 2, 4, 5}) {
                const FIndex3i tri = mesh.GetTriangle(tris[i]);
                FIndex3i elements = uv->GetTriangle(tris[i]);
                elements[tri.IndexOf(v)] = other;
                CHECK(uv->SetTriangle(tris[i], elements) == EMeshResult::Ok);
            }
        }
}

template <class Overlay>
std::vector<uint8_t> bytes(const Overlay& overlay, const FDynamicMesh3& mesh)
{
    std::vector<uint8_t> out;
    const auto put = [&](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    for (int e : overlay.ElementIndicesItr()) {
        const auto value = overlay.GetElement(e);
        const int parent = overlay.GetParentVertex(e);
        put(&e, sizeof(e));
        put(&parent, sizeof(parent));
        put(&value, sizeof(value));
    }
    for (int t : mesh.TriangleIndicesItr()) {
        const FIndex3i tri = overlay.GetTriangle(t);
        put(&tri, sizeof(tri));
    }
    return out;
}

}  // namespace

int main()
{
    Geom g(4);

    {  // the meshes are freed before the leak check
        FDynamicMesh3 serial;
        grid(serial);
        make_bowties(serial);
        CHECK(FMeshNormals::QuickRecomputeOverlayNormals(serial));
        serial.Attributes()->PrimaryUV()->SplitBowties();
        CHECK(g.host.parallel_calls.load() == 0);
        const auto normals = bytes(*serial.Attributes()->PrimaryNormals(), serial);
        const auto uvs = bytes(*serial.Attributes()->PrimaryUV(), serial);
        CHECK(serial.Attributes()->PrimaryUV()->ElementCount() > kSide * kSide + 33 * 33);

        int normal_diffs = 0, uv_diffs = 0;
        ages::portcore::parallel_enable();
        for (int round = 0; round < 8; ++round) {
            FDynamicMesh3 mesh;
            grid(mesh);
            make_bowties(mesh);
            CHECK(FMeshNormals::QuickRecomputeOverlayNormals(mesh));
            mesh.Attributes()->PrimaryUV()->SplitBowties();
            normal_diffs += bytes(*mesh.Attributes()->PrimaryNormals(), mesh) != normals;
            uv_diffs += bytes(*mesh.Attributes()->PrimaryUV(), mesh) != uvs;
        }
        ages::portcore::parallel_disable();
        CHECK(g.host.parallel_calls.load() > 0);
        std::printf("rounds differing from serial: normals %d, split bowties %d\n", normal_diffs, uv_diffs);
        CHECK(normal_diffs == 0);
        CHECK(uv_diffs == 0);
    }
    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom parallel_sites\n");
    return 0;
}
