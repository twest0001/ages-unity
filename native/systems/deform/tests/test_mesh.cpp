// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mesh streams: duplicates, half-edge twins and neighbours on hand-made meshes,
// bad input, and CPU skinning with identity bones.
#include "ages/ages_deform.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

ages_deform_mesh_desc make(const ages_vec3* positions, uint32_t vertices, const uint32_t* indices, uint32_t count)
{
    ages_deform_mesh_desc m = {};
    m.size = sizeof m;
    m.version = AGES_DEFORM_MESH_DESC_VERSION;
    m.vertex_count = vertices;
    m.index_count = count;
    m.positions = positions;
    m.indices = indices;
    return m;
}

template <class T>
const T* stream(const ages_deform_api* api, ages_plugin_ctx* ctx, uint64_t mesh, int32_t which)
{
    ages_deform_stream s = {};
    CHECK(api->mesh_get_stream(ctx, mesh, which, &s) == AGES_OK);
    return static_cast<const T*>(s.data);
}

}  // namespace

int main()
{
    TestHost host;
    const ages_plugin_desc* plugin = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(plugin);
    const ages_deform_api* api = static_cast<const ages_deform_api*>(plugin->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(plugin->init(&host.api, &ctx) == AGES_OK);

    // A quad whose diagonal is a seam: vertices 3 and 4 repeat 0 and 2.
    const ages_vec3 quad[6] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    const uint32_t quad_indices[6] = {0, 1, 2, 3, 4, 5};
    ages_deform_mesh_desc m = make(quad, 6, quad_indices, 6);
    CHECK(api->mesh_register(ctx, 1, &m) == AGES_OK);
    CHECK(api->mesh_register(ctx, 1, &m) == AGES_ERR_STATE);

    const uint32_t* ranges = stream<uint32_t>(api, ctx, 1, AGES_DEFORM_STREAM_DUP_RANGES);
    const uint32_t* dups = stream<uint32_t>(api, ctx, 1, AGES_DEFORM_STREAM_DUPS);
    CHECK(ranges[0] == 1 && dups[ranges[1]] == 3);
    CHECK(ranges[1 * 2] == 0);
    const int32_t* twins = stream<int32_t>(api, ctx, 1, AGES_DEFORM_STREAM_EDGE_TWIN);
    CHECK(twins[2] == 3 && twins[3] == 2);  // the seam, joined by position
    CHECK(twins[0] == -1 && twins[1] == -1 && twins[4] == -1 && twins[5] == -1);
    const uint32_t* near0 = stream<uint32_t>(api, ctx, 1, AGES_DEFORM_STREAM_NEIGHBOURS);
    CHECK(near0[0] == 1 && near0[1] == 2 && near0[2] == 4 && near0[3] == 5 && near0[4] == 0xFFFFFFFFu);
    CHECK(near0[3 * 12] == 1 && near0[3 * 12 + 3] == 5);  // the duplicate has the same row

    // A tetrahedron is closed: every half edge has a twin.
    const ages_vec3 corners[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const uint32_t faces[12] = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    m = make(corners, 4, faces, 12);
    CHECK(api->mesh_register(ctx, 2, &m) == AGES_OK);
    const int32_t* closed = stream<int32_t>(api, ctx, 2, AGES_DEFORM_STREAM_EDGE_TWIN);
    for (int e = 0; e < 12; ++e) CHECK(closed[e] >= 0 && closed[closed[e]] == e);
    const int32_t* heads = stream<int32_t>(api, ctx, 2, AGES_DEFORM_STREAM_VERTEX_EDGE);
    for (int v = 0; v < 4; ++v) CHECK(heads[v] >= 0 && faces[heads[v]] == static_cast<uint32_t>(v));

    // Bad input is refused.
    const uint32_t outside[3] = {0, 1, 4};
    m = make(corners, 4, outside, 3);
    CHECK(api->mesh_register(ctx, 3, &m) == AGES_ERR_INVALID_ARG);
    ages_deform_stream s = {};
    CHECK(api->mesh_get_stream(ctx, 1, AGES_DEFORM_STREAM_INFLUENCES, &s) == AGES_ERR_NOT_FOUND);

    // Identity bones reproduce the input.
    const ages_deform_affine identity = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
    const uint16_t bone[4] = {0, 0, 0, 0};
    const float weight[4] = {1, 1, 1, 1};
    ages_vec3 out[4] = {};
    ages_deform_reference_job job = {};
    job.positions = corners;
    job.bone_indices = bone;
    job.bone_weights = weight;
    job.matrices = &identity;
    job.out_positions = out;
    job.vertex_count = 4;
    job.influences_per_vertex = 1;
    job.bone_count = 1;
    CHECK(api->skin_reference_range(ctx, &job, 0, 4) == AGES_OK);
    for (int v = 0; v < 4; ++v)
        CHECK(out[v].x == corners[v].x && out[v].y == corners[v].y && out[v].z == corners[v].z);

    CHECK(api->mesh_unregister(ctx, 1) == AGES_OK);
    CHECK(api->mesh_unregister(ctx, 1) == AGES_ERR_NOT_FOUND);
    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    puts("deform mesh: ok");
    return 0;
}
