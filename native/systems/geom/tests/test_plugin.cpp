// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin entry: init, the function table, handle rules, a ported mesh built
// through ops_internal.hpp, and a leak-free shutdown.
#include "src/ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "test_host.hpp"

AGES_PLUGIN_ENTRY(geom);  // defined by plugin.cpp

using ages::geom::FDynamicMesh3;

int main()
{
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc && ages_plugin_get(AGES_ABI_MAJOR + 1) == nullptr);
    const ages_geom_api* api = static_cast<const ages_geom_api*>(desc->api);
    CHECK(api->size == sizeof(ages_geom_api));
    // Every table entry is set.
    void* const* entries = reinterpret_cast<void* const*>(reinterpret_cast<const char*>(api) + 8);
    for (size_t i = 0; i < (sizeof(ages_geom_api) - 8) / sizeof(void*); ++i) CHECK(entries[i] != nullptr);

    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);

    ages_geom_mesh a{}, b{};
    CHECK(api->mesh_create(ctx, 7, &a) == AGES_OK && api->mesh_create(ctx, 8, &b) == AGES_OK);
    ages_geom_mesh_entry list[2];
    uint32_t count = 0;
    CHECK(api->mesh_list(ctx, list, 2, &count) == AGES_OK && count == 2 && list[1].user == 8);

    ages_geom_spatial s{};
    CHECK(api->spatial_create(ctx, a, 0, &s) == AGES_OK);
    CHECK(api->mesh_destroy(ctx, a) == AGES_ERR_STATE);
    CHECK(api->spatial_destroy(ctx, s) == AGES_OK);
    CHECK(api->mesh_destroy(ctx, a) == AGES_OK);
    CHECK(api->mesh_destroy(ctx, a) == AGES_ERR_INVALID_HANDLE);

    {
        ages::geom::MeshObject* object = ages::geom::find_mesh(ctx, b);
        CHECK(object != nullptr);
        const uint64_t stamp = object->Stamp;
        ages_geom_report report{};
        report.size = sizeof(report);
        report.version = AGES_GEOM_REPORT_VERSION;
        float progress = -1;
        ages_geom_exec c_exec{};
        c_exec.size = sizeof(c_exec);
        c_exec.version = AGES_GEOM_EXEC_VERSION;
        c_exec.report = &report;
        c_exec.progress = &progress;
        ages::geom::Exec exec(&c_exec);
        CHECK(exec.status() == AGES_OK && progress == 0);

        ages::geom::MeshEdit edit(ctx, *object);
        FDynamicMesh3& mesh = edit.mesh();
        mesh.EnableAttributes();
        const int v0 = mesh.AppendVertex(FVector3d(0, 0, 0));
        const int v1 = mesh.AppendVertex(FVector3d(1, 0, 0));
        const int v2 = mesh.AppendVertex(FVector3d(0, 1, 0));
        const int v3 = mesh.AppendVertex(FVector3d(1, 1, 0));
        CHECK(mesh.AppendTriangle(v0, v1, v2) == 0 && mesh.AppendTriangle(v1, v3, v2) == 1);
        CHECK(mesh.CheckValidity());
        CHECK(object->Mesh.TriangleCount() == 0);  // not committed yet
        edit.commit();
        CHECK(object->Mesh.TriangleCount() == 2 && object->Mesh.EdgeCount() == 5);
        CHECK(object->Mesh.HasAttributes() && object->Mesh.CheckValidity());
        CHECK(object->Stamp > stamp);
        CHECK(exec.success() == AGES_OK && progress == 1);
    }

    desc->shutdown(ctx);
    CHECK(host.live.load() == 0);
    CHECK(host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom plugin\n");
    return 0;
}
