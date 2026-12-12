// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ported mesh under 10k random edits per shape: it stays valid, compacts,
// and survives a state round trip. Then copy, append, transform and fill.
#include "src/ops_internal.hpp"

#include <memory>

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "test_geom.hpp"

AGES_PLUGIN_ENTRY(geom);

using ages::geom::FDynamicMesh3;
using ages::geom::MeshObject;
using ages::geom::EMeshResult;

namespace {

void random_edits(FDynamicMesh3& mesh, Rng& rng, int edits)
{
    int done[4] = {0, 0, 0, 0};
    for (int i = 0; i < edits; ++i) {
        const int kind = static_cast<int>(rng.below(4));
        if (kind == 3) {
            const int t = static_cast<int>(rng.below(mesh.MaxTriangleID()));
            if (mesh.IsTriangle(t) && mesh.TriangleCount() < 4000) {
                FDynamicMesh3::FPokeTriangleInfo info;
                done[3] += mesh.PokeTriangle(t, info) == EMeshResult::Ok;
            }
            continue;
        }
        const int e = static_cast<int>(rng.below(mesh.MaxEdgeID()));
        if (!mesh.IsEdge(e)) continue;
        if (kind == 0 && mesh.TriangleCount() < 4000) {
            FDynamicMesh3::FEdgeSplitInfo info;
            done[0] += mesh.SplitEdge(e, info) == EMeshResult::Ok;
        } else if (kind == 1) {
            // The overlays cannot flip a seam; Unreal's callers skip those too.
            if (mesh.Attributes() && mesh.Attributes()->IsSeamEdge(e)) continue;
            FDynamicMesh3::FEdgeFlipInfo info;
            done[1] += mesh.FlipEdge(e, info) == EMeshResult::Ok;
        } else if (kind == 2 && mesh.TriangleCount() > 100) {
            const auto v = mesh.GetEdgeV(e);
            FDynamicMesh3::FEdgeCollapseInfo info;
            done[2] += mesh.CollapseEdge(v.A, v.B, info) == EMeshResult::Ok;
        }
    }
    for (int d : done) CHECK(d > edits / 20);
}

}  // namespace

int main()
{
    auto plugin = std::make_unique<Geom>();
    Rng rng(7);
    const ages_geom_mesh m = rich_mesh(*plugin, 16, 24);
    for (int round = 0; round < 5; ++round) {
        Geom& g = *plugin;
        MeshObject* object = ages::geom::find_mesh(g.ctx, m);
        random_edits(object->Mesh, rng, 2000);
        CHECK(object->Mesh.CheckValidity(FDynamicMesh3::FValidityOptions(true, true),
                                         ages::geom::EValidityCheckFailMode::ReturnOnly));
        CHECK(!(g.inspect(m).problems & AGES_GEOM_PROBLEM_INVALID));

        // A mesh with holes in its ids is accepted back, bytes unchanged. The
        // same edits then give the same mesh before and after the round trip
        // (free lists and one-ring order survived).
        const std::vector<uint8_t> blob = save_state(g);
        Rng twin = rng;
        random_edits(object->Mesh, rng, 500);
        const Exported expected = export_mesh(g, m, AGES_GEOM_EXPORT_SOURCE_IDS);

        plugin.reset();
        plugin = std::make_unique<Geom>();
        CHECK(load_state(*plugin, blob) == AGES_OK);
        CHECK(save_state(*plugin) == blob);
        random_edits(ages::geom::find_mesh(plugin->ctx, m)->Mesh, twin, 500);
        CHECK(export_mesh(*plugin, m, AGES_GEOM_EXPORT_SOURCE_IDS) == expected);
    }
    Geom& g = *plugin;

    const ages_geom_mesh_info before = g.info(m);
    const ages_geom_mesh_check shape = g.inspect(m);
    CHECK(before.max_triangle_id > before.triangle_count);
    CHECK(g.api->mesh_compact(g.ctx, m) == AGES_OK);
    ages_geom_mesh_info after = g.info(m);
    CHECK(after.max_vertex_id == after.vertex_count && after.max_triangle_id == after.triangle_count &&
          after.max_edge_id == after.edge_count);
    CHECK(after.triangle_count == before.triangle_count && after.change_stamp > before.change_stamp);
    CHECK(std::fabs(g.inspect(m).area - shape.area) < 1e-9);
    CHECK(ages::geom::find_mesh(g.ctx, m)->Mesh.CheckValidity(FDynamicMesh3::FValidityOptions(true, true),
                                                            ages::geom::EValidityCheckFailMode::ReturnOnly));

    // Copy, then append a moved copy onto it.
    const ages_geom_mesh copy = g.mesh();
    CHECK(g.api->mesh_copy(g.ctx, m, copy) == AGES_OK);
    CHECK(export_mesh(g, copy) == export_mesh(g, m));
    ages_transform move{};
    move.pos = {10, 0, 0};
    move.rot = {0, 0, 0, 1};
    move.scale = {1, 1, 1};
    CHECK(g.api->mesh_append(g.ctx, copy, m, &move) == AGES_OK);
    ages_geom_mesh_info both = g.info(copy);
    CHECK(both.triangle_count == 2 * after.triangle_count && both.uv_layer_count == 3);
    CHECK(both.attributes == after.attributes);
    CHECK(std::fabs(both.bounds_max.x - (after.bounds_max.x + 10)) < 1e-4f);
    // Appending a mesh to itself.
    CHECK(g.api->mesh_append(g.ctx, copy, copy, &move) == AGES_OK);
    CHECK(g.info(copy).triangle_count == 4 * after.triangle_count);

    // A mirroring transform keeps a closed shape outward.
    CHECK(g.primitive(copy, AGES_GEOM_PRIM_BOX, {1, 2, 3}) == AGES_OK);
    move.scale = {-2, 2, 2};
    CHECK(g.api->mesh_transform(g.ctx, copy, &move) == AGES_OK);
    CHECK(std::fabs(g.inspect(copy).volume - 48) < 1e-5);
    move.rot = {0, 0, 0, 0};
    CHECK(g.api->mesh_transform(g.ctx, copy, &move) == AGES_ERR_INVALID_ARG);

    CHECK(g.api->mesh_fill_triangles(g.ctx, copy, AGES_GEOM_KEY_MATERIAL, 9) == AGES_OK);
    CHECK(g.api->mesh_fill_triangles(g.ctx, copy, 5, 9) == AGES_ERR_INVALID_ARG);
    const Exported filled = export_mesh(g, copy, AGES_GEOM_EXPORT_BY_MATERIAL);
    CHECK(filled.submeshes.size() == 1 && filled.submeshes[0].material_id == 9);

    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom mesh\n");
    return 0;
}
