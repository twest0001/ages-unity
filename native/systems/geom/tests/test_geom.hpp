// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Helpers shared by the geom tests: a plugin instance and short wrappers over
// the function table.
#ifndef AGES_GEOM_TEST_GEOM_HPP
#define AGES_GEOM_TEST_GEOM_HPP

#include <cmath>
#include <cstring>
#include <vector>

#include "ages/ages_geom.h"
#include "test_host.hpp"

extern "C" const ages_plugin_desc* ages_plugin_get(uint32_t host_abi_major);

inline ages_vec3 sub(ages_vec3 a, ages_vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline ages_vec3 cross(ages_vec3 a, ages_vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

struct Geom {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_geom_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Geom(int threads = 0) : host(threads)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_geom_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    // Shuts down and checks that nothing leaked.
    void close()
    {
        if (!ctx) return;
        desc->shutdown(ctx);
        ctx = nullptr;
        CHECK(host.live.load() == 0);
    }
    ~Geom() { close(); }
    Geom(const Geom&) = delete;
    Geom& operator=(const Geom&) = delete;

    ages_geom_mesh mesh(uint64_t user = 0)
    {
        ages_geom_mesh m{};
        CHECK(api->mesh_create(ctx, user, &m) == AGES_OK);
        return m;
    }
    ages_result primitive(ages_geom_mesh m, int32_t kind, ages_vec3 extents, uint32_t s0 = 0, uint32_t s1 = 0,
                          uint32_t s2 = 0, uint32_t flags = 0, int32_t material = 0)
    {
        ages_geom_primitive_desc d{};
        d.size = sizeof(d);
        d.version = AGES_GEOM_PRIMITIVE_DESC_VERSION;
        d.kind = kind;
        d.flags = flags;
        d.extents = extents;
        d.steps[0] = s0;
        d.steps[1] = s1;
        d.steps[2] = s2;
        d.material_id = material;
        return api->mesh_set_primitive(ctx, m, &d);
    }
    ages_geom_mesh_info info(ages_geom_mesh m)
    {
        ages_geom_mesh_info i{};
        i.size = sizeof(i);
        i.version = AGES_GEOM_MESH_INFO_VERSION;
        CHECK(api->mesh_info(ctx, m, &i) == AGES_OK);
        return i;
    }
    ages_geom_mesh_check inspect(ages_geom_mesh m, uint32_t flags = 0)
    {
        ages_geom_mesh_check c{};
        c.size = sizeof(c);
        c.version = AGES_GEOM_MESH_CHECK_VERSION;
        CHECK(api->mesh_check(ctx, m, flags, &c) == AGES_OK);
        return c;
    }
};

template <class T>
inline ages_cview cview_of(const std::vector<T>& v, uint64_t elements_per_item = 1)
{
    ages_cview view{};
    view.data = v.empty() ? nullptr : v.data();
    view.count = v.size() / elements_per_item;
    view.stride = static_cast<uint32_t>(sizeof(T) * elements_per_item);
    return view;
}
template <class T>
inline ages_view view_of(std::vector<T>& v, uint64_t elements_per_item = 1)
{
    ages_view view{};
    view.data = v.empty() ? nullptr : v.data();
    view.count = v.size() / elements_per_item;
    view.stride = static_cast<uint32_t>(sizeof(T) * elements_per_item);
    return view;
}

// A whole mesh_export.
struct Exported {
    std::vector<ages_vec3> positions, normals;
    std::vector<float> tangents, colors;
    std::vector<float> uvs[AGES_GEOM_MAX_UV_LAYERS];
    std::vector<uint32_t> indices;
    std::vector<ages_geom_submesh> submeshes;
    std::vector<int32_t> source_vertex, source_triangle;

    bool operator==(const Exported& o) const
    {
        const auto same = [](const auto& a, const auto& b) {
            return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
        };
        for (uint32_t l = 0; l < AGES_GEOM_MAX_UV_LAYERS; ++l)
            if (!same(uvs[l], o.uvs[l])) return false;
        return same(positions, o.positions) && same(normals, o.normals) && same(tangents, o.tangents) &&
               same(colors, o.colors) && same(indices, o.indices) && same(submeshes, o.submeshes) &&
               same(source_vertex, o.source_vertex) && same(source_triangle, o.source_triangle);
    }
};

// Exports every layer the mesh has, plus `extra` flags.
inline Exported export_mesh(Geom& g, ages_geom_mesh m, uint32_t extra = 0)
{
    const ages_geom_mesh_info info = g.info(m);
    ages_geom_export_desc d{};
    d.size = sizeof(d);
    d.version = AGES_GEOM_EXPORT_DESC_VERSION;
    d.flags = extra;
    if (info.attributes & AGES_GEOM_ATTR_NORMALS) d.flags |= AGES_GEOM_EXPORT_NORMALS;
    if (info.attributes & AGES_GEOM_ATTR_TANGENTS) d.flags |= AGES_GEOM_EXPORT_TANGENTS;
    if (info.attributes & AGES_GEOM_ATTR_COLORS) d.flags |= AGES_GEOM_EXPORT_COLORS;
    d.uv_layer_count = info.uv_layer_count;
    ages_geom_export_counts counts{};
    counts.size = sizeof(counts);
    counts.version = AGES_GEOM_EXPORT_COUNTS_VERSION;
    CHECK(g.api->mesh_export_counts(g.ctx, m, &d, &counts) == AGES_OK);

    Exported e;
    const size_t v = static_cast<size_t>(counts.vertex_count);
    e.positions.resize(v);
    if (d.flags & AGES_GEOM_EXPORT_NORMALS) e.normals.resize(v);
    if (d.flags & AGES_GEOM_EXPORT_TANGENTS) e.tangents.resize(4 * v);
    if (d.flags & AGES_GEOM_EXPORT_COLORS) e.colors.resize(4 * v);
    for (uint32_t l = 0; l < d.uv_layer_count; ++l) e.uvs[l].resize(2 * v);
    e.indices.resize(static_cast<size_t>(counts.index_count));
    e.submeshes.resize(counts.submesh_count);
    if (d.flags & AGES_GEOM_EXPORT_SOURCE_IDS) {
        e.source_vertex.resize(v);
        e.source_triangle.resize(static_cast<size_t>(counts.index_count) / 3);
    }

    ages_geom_mesh_out out{};
    out.size = sizeof(out);
    out.version = AGES_GEOM_MESH_OUT_VERSION;
    out.positions = view_of(e.positions);
    out.normals = view_of(e.normals);
    out.tangents = view_of(e.tangents, 4);
    out.colors = view_of(e.colors, 4);
    for (uint32_t l = 0; l < AGES_GEOM_MAX_UV_LAYERS; ++l) out.uvs[l] = view_of(e.uvs[l], 2);
    out.indices = view_of(e.indices);
    out.submeshes = view_of(e.submeshes);
    out.source_vertex = view_of(e.source_vertex);
    out.source_triangle = view_of(e.source_triangle);
    CHECK(g.api->mesh_export(g.ctx, m, &d, &out) == AGES_OK);
    return e;
}

inline std::vector<uint8_t> save_state(Geom& g)
{
    std::vector<uint8_t> blob;
    ages_writer w{};
    w.user = &blob;
    w.write = [](void* user, const void* data, uint64_t size) -> ages_result {
        auto* b = static_cast<std::vector<uint8_t>*>(user);
        b->insert(b->end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        return AGES_OK;
    };
    CHECK(g.desc->state_save(g.ctx, &w) == AGES_OK);
    return blob;
}

// A deterministic generator for the tests.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<uint32_t>(s >> 16);
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
    float range(float a, float b) { return a + (b - a) * static_cast<float>(next()) / 4294967295.0f; }
};

// Input arrays for mesh_set_arrays.
struct Arrays {
    std::vector<ages_vec3> positions, normals;
    std::vector<float> tangents, colors;
    std::vector<float> uvs[AGES_GEOM_MAX_UV_LAYERS];
    std::vector<uint32_t> indices;
    std::vector<int32_t> material_ids, groups;
    uint32_t uv_layers = 0;

    ages_geom_mesh_desc desc(uint32_t flags = 0) const
    {
        ages_geom_mesh_desc d{};
        d.size = sizeof(d);
        d.version = AGES_GEOM_MESH_DESC_VERSION;
        d.flags = flags;
        d.index_format = AGES_GEOM_INDEX_U32;
        d.positions = cview_of(positions);
        d.indices = cview_of(indices);
        d.normals = cview_of(normals);
        d.tangents = cview_of(tangents, 4);
        d.colors = cview_of(colors, 4);
        for (uint32_t l = 0; l < uv_layers; ++l) d.uvs[l] = cview_of(uvs[l], 2);
        d.material_ids = cview_of(material_ids);
        d.groups = cview_of(groups);
        d.uv_layer_count = uv_layers;
        return d;
    }
};

// A sphere with seams, 3 UV layers, tangents, colours, 4 material ids and
// polygroups.
inline Arrays rich_arrays(Geom& g, uint32_t latitude = 12, uint32_t longitude = 16)
{
    const ages_geom_mesh m = g.mesh();
    CHECK(g.primitive(m, AGES_GEOM_PRIM_SPHERE, {1, 0, 0}, latitude, longitude) == AGES_OK);
    const Exported e = export_mesh(g, m);
    CHECK(g.api->mesh_destroy(g.ctx, m) == AGES_OK);

    Arrays a;
    a.positions = e.positions;
    a.normals = e.normals;
    a.indices = e.indices;
    a.uv_layers = 3;
    a.uvs[0] = e.uvs[0];
    for (size_t v = 0; v < a.positions.size(); ++v) {
        const ages_vec3 p = a.positions[v], n = a.normals[v];
        a.uvs[1].insert(a.uvs[1].end(), {p.x, p.y});
        a.uvs[2].insert(a.uvs[2].end(), {p.z, e.uvs[0][2 * v]});
        // A unit tangent orthogonal to the normal.
        ages_vec3 t = cross(n, std::fabs(n.y) < 0.9f ? ages_vec3{0, 1, 0} : ages_vec3{1, 0, 0});
        const float s = 1.0f / std::sqrt(dot(t, t));
        a.tangents.insert(a.tangents.end(), {t.x * s, t.y * s, t.z * s, v % 7 == 0 ? -1.0f : 1.0f});
        a.colors.insert(a.colors.end(), {p.x * 0.5f + 0.5f, p.y * 0.5f + 0.5f, p.z * 0.5f + 0.5f, 1.0f});
    }
    for (size_t t = 0; t < a.indices.size() / 3; ++t) {
        a.material_ids.push_back(static_cast<int32_t>(t % 4));
        a.groups.push_back(static_cast<int32_t>(t / 10));
    }
    return a;
}

inline ages_geom_mesh rich_mesh(Geom& g, uint32_t latitude = 12, uint32_t longitude = 16)
{
    const Arrays a = rich_arrays(g, latitude, longitude);
    const ages_geom_mesh m = g.mesh(42);
    const ages_geom_mesh_desc d = a.desc();
    CHECK(g.api->mesh_set_arrays(g.ctx, m, &d, nullptr) == AGES_OK);
    return m;
}

inline ages_result load_state(Geom& g, const std::vector<uint8_t>& blob)
{
    return g.desc->state_load(g.ctx, blob.data(), blob.size());
}

#endif
