// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the sdf tests: a leak-counting host, checks, test meshes and a plugin
// fixture. Written from the contracts.
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_sdf.h"
#include "ages/core/blob.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                             \
    do {                                                                                     \
        if (!(c)) {                                                                          \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                              \
        }                                                                                    \
    } while (0)

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done() { return g_failures ? 1 : 0; }

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 32)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

// One context of the plugin in a metre, y-up host. Destroying it checks for leaks.
struct Plugin {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    const ages_sdf_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    long live_before = g_live;

    Plugin()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_sdf_api*>(desc->api);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
    }
    ~Plugin()
    {
        desc->shutdown(ctx);
        CHECK(g_live == live_before);
    }
    Plugin(const Plugin&) = delete;
};

struct Mesh {
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> indices;
};

// UV sphere, faces along cross(b - a, c - a) pointing out.
inline Mesh sphere(float radius, int rings = 48, int segments = 96)
{
    const double pi = 3.14159265358979323846;
    Mesh m;
    for (int r = 0; r <= rings; ++r) {
        const double th = pi * r / rings;
        for (int s = 0; s < segments; ++s) {
            const double ph = 2.0 * pi * s / segments;
            m.positions.push_back({float(radius * sin(th) * cos(ph)), float(radius * cos(th)), float(radius * sin(th) * sin(ph))});
        }
    }
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segments; ++s) {
            const uint32_t a = uint32_t(r * segments + s), b = uint32_t(r * segments + (s + 1) % segments);
            const uint32_t c = a + uint32_t(segments), d = b + uint32_t(segments);
            const uint32_t tri[6] = {a, b, c, b, d, c};
            m.indices.insert(m.indices.end(), tri, tri + 6);
        }
    }
    return m;
}

inline Mesh box(float half)
{
    Mesh m;
    for (int c = 0; c < 8; ++c)
        m.positions.push_back({(c & 1) ? half : -half, (c & 2) ? half : -half, (c & 4) ? half : -half});
    // Each face listed counter-clockwise seen from outside, in right-hand terms.
    const uint32_t faces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    for (const auto& f : faces) {
        const uint32_t tri[6] = {f[0], f[1], f[2], f[0], f[2], f[3]};
        m.indices.insert(m.indices.end(), tri, tri + 6);
    }
    return m;
}

inline ages_sdf_bake_settings settings(const Plugin& p)
{
    ages_sdf_bake_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_SDF_BAKE_SETTINGS_VERSION;
    CHECK(p.api->default_bake_settings(p.ctx, &s) == AGES_OK);
    return s;
}

inline ages_sdf_mesh_input input(const Mesh& m)
{
    ages_sdf_mesh_input in = {};
    in.size = sizeof(in);
    in.version = AGES_SDF_MESH_INPUT_VERSION;
    in.positions = {m.positions.data(), m.positions.size(), sizeof(ages_vec3), 0};
    in.indices = {m.indices.data(), m.indices.size(), sizeof(uint32_t), 0};
    return in;
}

// `slice` cells per bake_run (0: all at once).
inline std::vector<uint8_t> bake(const Plugin& p, const Mesh& m, uint32_t slice = 0)
{
    const ages_sdf_bake_settings s = settings(p);
    const ages_sdf_mesh_input in = input(m);
    ages_sdf_bake b = {};
    CHECK(p.api->bake_begin(p.ctx, &in, &s, &b) == AGES_OK);
    ages_sdf_bake_info info = {};
    info.size = sizeof(info);
    info.version = AGES_SDF_BAKE_INFO_VERSION;
    CHECK(p.api->bake_info(p.ctx, b, &info) == AGES_OK);
    const uint32_t step = slice ? slice : info.total_cells;
    for (uint32_t at = 0; at < info.total_cells; at += step)
        CHECK(p.api->bake_run(p.ctx, b, at, info.total_cells - at < step ? info.total_cells - at : step) == AGES_OK);
    uint64_t size = 0;
    CHECK(p.api->bake_finish(p.ctx, b, &size) == AGES_OK);
    CHECK(size <= info.blob_size_max);
    std::vector<uint8_t> blob(static_cast<size_t>(size), 0);
    const ages_view view = {blob.data(), size, 1, 0};
    CHECK(p.api->bake_read(p.ctx, b, &view) == AGES_OK);
    CHECK(p.api->bake_destroy(p.ctx, b) == AGES_OK);
    return blob;
}

inline ages_sdf_scene scene(const Plugin& p)
{
    ages_sdf_scene_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_SDF_SCENE_DESC_VERSION;
    ages_sdf_scene s = {};
    CHECK(p.api->scene_create(p.ctx, &d, &s) == AGES_OK);
    return s;
}

inline ages_sdf_mesh add_mesh(const Plugin& p, ages_sdf_scene, const std::vector<uint8_t>& blob)
{
    const ages_cview view = {blob.data(), blob.size(), 1, 0};
    static uint64_t next_id = 1000;
    const ages_sdf_mesh mesh = {++next_id};
    CHECK(p.api->mesh_register(p.ctx, mesh, &view) == AGES_OK);
    return mesh;
}

inline ages_sdf_instance_desc instance_desc(ages_sdf_mesh mesh, ages_vec3 pos, float scale = 1.0f)
{
    ages_sdf_instance_desc d = {};
    d.transform.rot = {0, 0, 0, 1};
    d.transform.pos = pos;
    d.transform.scale = {scale, scale, scale};
    d.mesh = mesh;
    return d;
}

inline ages_sdf_instance add_instance(const Plugin& p, ages_sdf_scene s, const ages_sdf_instance_desc& d)
{
    ages_sdf_instance i = {};
    CHECK(p.api->instances_create(p.ctx, s, &d, 1, &i) == AGES_OK);
    CHECK(p.api->scene_commit(p.ctx, s) == AGES_OK);
    return i;
}

inline ages_sdf_distance_result distance(const Plugin& p, ages_sdf_scene s, ages_vec3 at, float max_distance = 10.0f)
{
    ages_sdf_distance_result r = {};
    CHECK(p.api->query_distance(p.ctx, s, &at, max_distance, &r, 0, 1) == AGES_OK);
    return r;
}

// World size of a mip 0 voxel of a mesh baked with default settings.
inline float voxel(const Plugin& p, ages_sdf_scene, ages_sdf_mesh mesh)
{
    ages_sdf_mesh_info info = {};
    info.size = sizeof(info);
    info.version = AGES_SDF_MESH_INFO_VERSION;
    CHECK(p.api->mesh_info(p.ctx, mesh, &info) == AGES_OK);
    return (info.bounds_max[0] - info.bounds_min[0]) / float(info.mip_dims[0] * 7 - 2);
}

}  // namespace test
