// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by Track C's tests: hosts (serial and 8 threads), a library context,
// sample meshes and cook helpers. Host space: Z up, metres.
#pragma once

#include <math.h>
#include <string.h>

#include <atomic>
#include <thread>
#include <vector>

#include "ages/ages_cloth.h"
#include "ages/epic/ages_cloth_config.h"
#include "asset_view.hpp"

#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rig {

using test::Bytes;

inline void AGES_CALL threaded_for(void*, uint32_t count, uint32_t grain, ages_range_fn fn, void* user)
{
    std::atomic<uint32_t> next{0};
    if (!grain) grain = 1;
    auto work = [&](uint32_t worker) {
        for (;;) {
            const uint32_t begin = next.fetch_add(grain);
            if (begin >= count) return;
            fn(user, begin, count - begin < grain ? count : begin + grain, worker);
        }
    };
    std::vector<std::thread> threads;
    for (uint32_t w = 0; w < 8; ++w) threads.emplace_back(work, w);
    for (std::thread& t : threads) t.join();
}

inline uint32_t AGES_CALL eight_workers(void*) { return 8; }

inline const ages_host_api* threaded_host()
{
    static ages_host_api api = [] {
        ages_host_api a = *test::host();
        a.parallel_for = threaded_for;
        a.worker_count = eight_workers;
        a.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
        return a;
    }();
    return &api;
}

struct Cloth {
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    ages_plugin_ctx* ctx = nullptr;
    const ages_cloth_api* api = nullptr;
    explicit Cloth(const ages_host_api* host = test::host())
    {
        CHECK(desc != nullptr);
        api = static_cast<const ages_cloth_api*>(desc->api);
        CHECK(desc->init(host, &ctx) == AGES_OK);
    }
    ~Cloth()
    {
        if (ctx) desc->shutdown(ctx);
    }
    ages_cloth_config defaults()
    {
        ages_cloth_config c = {};
        c.size = sizeof c;
        c.version = AGES_CLOTH_CONFIG_VERSION;
        CHECK(api->config_default(ctx, &c) == AGES_OK);
        return c;
    }
};

struct Mesh {
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> indices;
    std::vector<ages_cloth_influence> influences;
    std::vector<float> max_distance;   // empty = no map
    uint32_t vertices() const { return uint32_t(positions.size()); }
};

inline ages_cloth_influence one_bone(uint16_t bone)
{
    ages_cloth_influence f = {};
    f.bones[0] = bone;
    f.weights[0] = 1.0f;
    f.count = 1;
    return f;
}

// An nx x ny vertex sheet in the XZ plane, hanging from its top row (row 0), which
// is kinematic. Front face = cross(b - a, c - a) points to -Y.
inline Mesh grid(uint32_t nx, uint32_t ny, float spacing)
{
    Mesh m;
    for (uint32_t y = 0; y < ny; ++y) {
        for (uint32_t x = 0; x < nx; ++x) {
            m.positions.push_back(ages_vec3{float(x) * spacing, 0.0f, -float(y) * spacing});
            m.influences.push_back(one_bone(0));
            m.max_distance.push_back(y == 0 ? 0.0f : 1.0f);
        }
    }
    for (uint32_t y = 0; y + 1 < ny; ++y) {
        for (uint32_t x = 0; x + 1 < nx; ++x) {
            const uint32_t a = y * nx + x, b = a + 1, c = a + nx, d = c + 1;
            const uint32_t quad[6] = {a, c, b, b, c, d};
            m.indices.insert(m.indices.end(), quad, quad + 6);
        }
    }
    return m;
}

inline ages_transform identity()
{
    ages_transform t = {};
    t.rot.w = 1.0f;
    t.scale = ages_vec3{1, 1, 1};
    return t;
}

template <class T>
ages_cview view(const std::vector<T>& v)
{
    return ages_cview{v.empty() ? nullptr : v.data(), v.size(), uint32_t(sizeof(T)), 0};
}

inline ages_result cook(Cloth& c, const std::vector<Mesh>& meshes, const ages_cloth_config* config, Bytes& out,
                        const std::vector<ages_transform>& binds = {identity()}, uint32_t flags = 0)
{
    std::vector<ages_cloth_weight_map_desc> maps(meshes.size());
    std::vector<ages_cloth_lod_desc> lods(meshes.size());
    std::vector<uint32_t> names;
    for (size_t b = 0; b < binds.size(); ++b) names.push_back(uint32_t(100 + b));
    for (size_t l = 0; l < meshes.size(); ++l) {
        const Mesh& m = meshes[l];
        maps[l] = ages_cloth_weight_map_desc{};
        maps[l].target = AGES_CLOTH_MAP_MAX_DISTANCE;
        maps[l].values = view(m.max_distance);
        lods[l] = ages_cloth_lod_desc{};
        lods[l].size = sizeof(ages_cloth_lod_desc);
        lods[l].version = AGES_CLOTH_DESC_VERSION;
        lods[l].positions = view(m.positions);
        lods[l].indices = view(m.indices);
        lods[l].influences = view(m.influences);
        if (!m.max_distance.empty()) lods[l].weight_maps = ages_cview{&maps[l], 1, uint32_t(sizeof maps[l]), 0};
    }
    ages_cloth_asset_cook_desc d = {};
    d.size = sizeof d;
    d.version = AGES_CLOTH_DESC_VERSION;
    d.lods = lods.data();
    d.lod_count = uint32_t(lods.size());
    d.flags = flags;
    d.bone_name_ids = names.data();
    d.bone_count = uint32_t(names.size());
    d.bind_poses = binds.data();
    d.config = config;
    out.clear();
    const ages_writer w = {&out, test::write_bytes};
    return c.api->asset_cook(c.ctx, &d, &w);
}

// A binding of `render` (with its own normals) to LOD 0 of `asset`.
inline ages_result cook_binding(Cloth& c, const Bytes& asset, const Mesh& render,
                                const std::vector<ages_vec3>& normals,
                                const std::vector<ages_cloth_vec4>& tangents, uint32_t flags, float kernel,
                                bool skinned, Bytes& out)
{
    ages_cloth_binding_cook_desc d = {};
    d.size = sizeof d;
    d.version = AGES_CLOTH_DESC_VERSION;
    d.asset_blob = asset.data();
    d.asset_blob_size = asset.size();
    d.flags = flags;
    d.positions = view(render.positions);
    d.normals = view(normals);
    d.tangents = view(tangents);
    d.indices = view(render.indices);
    if (skinned) d.influences = view(render.influences);
    d.kernel_max_distance = kernel;
    out.clear();
    const ages_writer w = {&out, test::write_bytes};
    return c.api->binding_cook(c.ctx, &d, &w);
}

// Unit vertex normals as the cook computes them (face normals summed per vertex).
inline std::vector<ages_vec3> normals_of(const std::vector<ages_vec3>& p, const std::vector<uint32_t>& indices)
{
    std::vector<ages_vec3> n(p.size(), ages_vec3{0, 0, 0});
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const ages_vec3 a = p[indices[i]], b = p[indices[i + 1]], c = p[indices[i + 2]];
        const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const float vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        float fx = uy * vz - uz * vy, fy = uz * vx - ux * vz, fz = ux * vy - uy * vx;
        const float len = sqrtf(fx * fx + fy * fy + fz * fz);
        if (!(len > 0)) continue;
        fx /= len, fy /= len, fz /= len;
        for (int k = 0; k < 3; ++k) {
            ages_vec3& s = n[indices[i + k]];
            s.x += fx, s.y += fy, s.z += fz;
        }
    }
    for (ages_vec3& v : n) {
        const float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len > 0) v.x /= len, v.y /= len, v.z /= len;
    }
    return n;
}

inline float distance(const ages_vec3& a, const ages_vec3& b)
{
    return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

}  // namespace rig
