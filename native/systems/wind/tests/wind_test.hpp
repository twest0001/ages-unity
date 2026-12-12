// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the wind tests: a leak-counting host in any space, checks, a
// synthetic tree asset (so no test depends on the bake) and a world fixture.
// Everything is expressed in (forward, right, up) scene metres.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "../src/wind_asset.hpp"
#include "ages/ages_wind.h"
#include "ages/core/blob.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                          \
        }                                                                                \
    } while (0)

#define CHECK_NEAR(actual_, expected_, tolerance_)                                       \
    do {                                                                                 \
        const double va = (actual_), vb = (expected_);                                   \
        if (!(fabs(va - vb) <= (tolerance_))) {                                          \
            if (test::g_failures < 30)                                                   \
                printf("  %s:%d: failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #actual_, va, #expected_, vb); \
            ++test::g_failures;                                                          \
        }                                                                                \
    } while (0)

#define REQUIRE_OK(call)                                                                 \
    do {                                                                                 \
        const ages_result r_ = (call);                                                   \
        if (r_ != AGES_OK) {                                                             \
            printf("AGES-FAIL %s:%d: %s returned %d\n", __FILE__, __LINE__, #call, int(r_)); \
            exit(1);                                                                     \
        }                                                                                \
    } while (0)

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done()
{
    if (g_live != 0) printf("AGES-FAIL leaked %ld allocations\n", g_live);
    return g_failures || g_live ? 1 : 0;
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 31)) return nullptr;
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

enum SpaceKind { kZUpCm = 0, kYUpLeft = 1, kYUpRight = 2 };

struct Vec {
    double x, y, z;  // forward, right, up
};

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    explicit Host(SpaceKind kind = kYUpLeft)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        if (kind == kZUpCm) {
            space.up = {0, 0, 1};
            space.forward = {1, 0, 0};
            space.right = {0, 1, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 0.01f;
        } else if (kind == kYUpLeft) {
            space.up = {0, 1, 0};
            space.forward = {0, 0, 1};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 1.0f;
        } else {
            space.up = {0, 1, 0};
            space.forward = {0, 0, -1};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_RIGHT;
            space.meters_per_unit = 1.0f;
        }
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;

    ages_vec3 dir(Vec s) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {float(s.x * f.x + s.y * r.x + s.z * u.x), float(s.x * f.y + s.y * r.y + s.z * u.y),
                float(s.x * f.z + s.y * r.z + s.z * u.z)};
    }
    ages_vec3 point(Vec metres) const
    {
        const double k = 1.0 / double(space.meters_per_unit);
        return dir({metres.x * k, metres.y * k, metres.z * k});
    }
    Vec scene(ages_vec3 v) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {double(v.x) * f.x + double(v.y) * f.y + double(v.z) * f.z,
                double(v.x) * r.x + double(v.y) * r.y + double(v.z) * r.z,
                double(v.x) * u.x + double(v.y) * u.y + double(v.z) * u.z};
    }
};

// ---- a synthetic tree: a 4 m trunk of five bones and three branches -----------

struct Tree {
    std::vector<int> parent;
    std::vector<Vec> bind;  // scene metres
    std::vector<uint8_t> blob;
    uint32_t count() const { return uint32_t(parent.size()); }
};

inline Tree make_tree(const Host& host)
{
    Tree tree;
    std::vector<double> mass, area;
    std::vector<uint32_t> group;
    std::vector<double> ratio, chain, longest;
    auto bone = [&](int parent, Vec p, double m, double a, uint32_t g, double r, double length) {
        tree.parent.push_back(parent);
        tree.bind.push_back(p);
        mass.push_back(m);
        area.push_back(a);
        group.push_back(g);
        ratio.push_back(r);
        chain.push_back(length);
        longest.push_back(length);
    };
    const double trunk_mass[5] = {20, 15, 10, 6, 3};
    for (int i = 0; i < 5; ++i) bone(i - 1, {0, 0, double(i)}, trunk_mass[i], 0.1, 0, i / 4.0, 4.0);
    const Vec directions[3] = {{0, 1, 0}, {0, -1, 0}, {1, 0, 0}};
    for (int b = 0; b < 3; ++b) {
        const int root = 2 + b;
        for (int k = 0; k < 3; ++k) {
            const double reach = 0.5 * (k + 1);
            const Vec p = {directions[b].x * reach, directions[b].y * reach, double(root)};
            bone(k == 0 ? root : int(tree.parent.size()) - 1, p, 2.0 - 0.5 * k, 0.15 + 0.07 * k, 1, k / 2.0, 1.5);
        }
    }

    const uint32_t n = tree.count();
    std::vector<ages::wind::AssetBone> bones(n);
    double total_mass = 0, total_area = 0;
    for (uint32_t i = 0; i < n; ++i) {
        double m = 0, a = 0, com[3] = {0, 0, 0}, cop[3] = {0, 0, 0};
        std::vector<uint32_t> subtree;
        for (uint32_t j = i; j < n; ++j) {
            int walk = int(j);
            while (walk > int(i)) walk = tree.parent[size_t(walk)];
            if (walk == int(i)) subtree.push_back(j);
        }
        for (uint32_t j : subtree) {
            const double p[3] = {tree.bind[j].x, tree.bind[j].y, tree.bind[j].z};
            m += mass[j];
            a += area[j];
            for (int c = 0; c < 3; ++c) {
                com[c] += mass[j] * p[c];
                cop[c] += area[j] * p[c];
            }
        }
        for (int c = 0; c < 3; ++c) {
            com[c] /= m;
            cop[c] /= a;
        }
        double inertia = 0;
        for (uint32_t j : subtree) {
            const double d[3] = {tree.bind[j].x - com[0], tree.bind[j].y - com[1], tree.bind[j].z - com[2]};
            inertia += mass[j] * (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        const Vec p = tree.bind[i];
        ages::wind::AssetBone& out = bones[i];
        memset(&out, 0, sizeof(out));
        out.parent = tree.parent[i];
        out.group = group[i];
        out.chain_ratio = float(ratio[i]);
        out.chain_length_m = float(chain[i]);
        out.bind_pos_m = host.dir(p);
        if (out.parent >= 0) {
            const Vec q = tree.bind[size_t(out.parent)];
            out.segment_length_m =
                float(::sqrt((p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y) + (p.z - q.z) * (p.z - q.z)));
        }
        out.bind_rot = {0, 0, 0, 1};
        out.longest_path_m = float(longest[i]);
        out.subtree_mass_kg = float(m);
        out.subtree_inertia_com = float(inertia);
        out.subtree_drag_area_m2 = float(a);
        out.subtree_com_offset_m = host.dir({com[0] - p.x, com[1] - p.y, com[2] - p.z});
        out.subtree_cop_offset_m = host.dir({cop[0] - p.x, cop[1] - p.y, cop[2] - p.z});
        out.height_ratio = float(p.z / 4.0);
        total_mass += mass[i];
        total_area += area[i];
    }

    ages::wind::AssetHeader header = {};
    header.magic = ages::wind::kAssetMagic;
    header.version = ages::wind::kAssetVersion;
    header.total_size = uint32_t(sizeof(header) + n * sizeof(ages::wind::AssetBone));
    header.bone_count = n;
    header.group_count = 2;
    header.height_m = 4.0f;
    header.bounds_radius_m = 4.5f;
    header.mass_kg = float(total_mass);
    header.drag_area_m2 = float(total_area);
    header.crc32 = ages::crc32(bones.data(), n * sizeof(ages::wind::AssetBone));
    tree.blob.resize(header.total_size);
    memcpy(tree.blob.data(), &header, sizeof(header));
    memcpy(tree.blob.data() + sizeof(header), bones.data(), n * sizeof(ages::wind::AssetBone));
    return tree;
}

inline ages_result AGES_CALL vector_write(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& out = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
    return AGES_OK;
}

// ---- plugin + world -------------------------------------------------------

constexpr uint64_t kTreeAsset = 1;

struct Fixture {
    Host host;
    Tree tree;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_wind_api* api = nullptr;
    ages_wind_world world = {};
    ages_wind_species species = {};
    std::vector<ages_wind_bone_xform> bones;

    // `populate` false: only the plugin and the asset (the target of state_load).
    explicit Fixture(SpaceKind kind = kYUpLeft, uint32_t max_active = 8, bool populate = true) : host(kind)
    {
        tree = make_tree(host);
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        REQUIRE_OK(desc->init(&host.api, &ctx));
        api = static_cast<const ages_wind_api*>(desc->api);
        REQUIRE_OK(api->asset_register(ctx, kTreeAsset, tree.blob.data(), tree.blob.size()));
        if (!populate) return;
        ages_wind_world_desc wd = {};
        wd.size = sizeof(wd);
        wd.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(api->world_create(ctx, &wd, &world));
        const ages_wind_species_desc sd = species_desc(max_active);
        REQUIRE_OK(api->species_create(ctx, world, &sd, &species));
    }
    ~Fixture() { desc->shutdown(ctx); }
    Fixture(const Fixture&) = delete;

    static ages_wind_species_desc species_desc(uint32_t max_active)
    {
        ages_wind_species_desc sd = {};
        sd.size = sizeof(sd);
        sd.version = AGES_WIND_STRUCT_VERSION;
        sd.asset_id = kTreeAsset;
        sd.max_active_tracks = max_active;
        return sd;
    }

    ages_transform at(Vec metres) const
    {
        ages_transform t = {};
        t.rot = {0, 0, 0, 1};
        t.pos = host.point(metres);
        t.scale = {1, 1, 1};
        return t;
    }
    ages_wind_instance add(Vec metres)
    {
        const ages_transform t = at(metres);
        ages_wind_instance out = {};
        REQUIRE_OK(api->instances_create(ctx, world, species, &t, 1, &out));
        return out;
    }
    ages_wind_params wind() const
    {
        ages_wind_params p = {};
        p.size = sizeof(p);
        p.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(api->get_wind(ctx, world, &p));
        return p;
    }
    void set_wind(float speed, Vec direction = {1, 0, 0})
    {
        ages_wind_params p = wind();
        p.speed_mps = speed;
        p.direction = host.dir(direction);
        REQUIRE_OK(api->set_wind(ctx, world, &p));
    }
    ages_wind_force_desc force(uint32_t basis) const
    {
        ages_wind_force_desc f = {};
        f.size = sizeof(f);
        f.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(api->default_force(ctx, basis, &f));
        return f;
    }
    // One frame; `slice` tracks per simulate call.
    ages_wind_update_info step(float dt = 1.0f / 60.0f, uint32_t slice = 1000000u)
    {
        ages_wind_update_info info = {};
        info.size = sizeof(info);
        info.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(api->update_begin(ctx, world, dt, &info));
        bones.assign(info.bone_count, ages_wind_bone_xform{});
        const ages_view view = {bones.data(), bones.size(), uint32_t(sizeof(ages_wind_bone_xform)), 0};
        const uint32_t ends[2] = {info.cardinal_count, info.track_count};
        uint32_t first = 0;
        for (uint32_t end : ends) {
            while (first < end) {
                const uint32_t count = end - first < slice ? end - first : slice;
                REQUIRE_OK(api->simulate(ctx, world, first, count, &view));
                first += count;
            }
        }
        REQUIRE_OK(api->update_end(ctx, world));
        return info;
    }
    ages_wind_update_info run(int frames, float dt = 1.0f / 60.0f)
    {
        ages_wind_update_info info = {};
        for (int i = 0; i < frames; ++i) info = step(dt);
        return info;
    }
    uint32_t offset(ages_wind_instance instance) const
    {
        uint32_t out = 0;
        REQUIRE_OK(api->instance_bone_offsets(ctx, world, &instance, &out, 1));
        return out;
    }
    // Posed position of a bone of the track at `first`, scene metres.
    Vec posed(uint32_t first, uint32_t bone) const
    {
        const ages_wind_bone_xform& x = bones[first + bone];
        const ages_vec3 p = host.point(tree.bind[bone]);
        const ages_quat q = x.rot;
        const ages_vec3 t = {2 * (q.y * p.z - q.z * p.y), 2 * (q.z * p.x - q.x * p.z), 2 * (q.x * p.y - q.y * p.x)};
        const ages_vec3 r = {p.x + q.w * t.x + (q.y * t.z - q.z * t.y) + x.trans.x,
                             p.y + q.w * t.y + (q.z * t.x - q.x * t.z) + x.trans.y,
                             p.z + q.w * t.z + (q.x * t.y - q.y * t.x) + x.trans.z};
        const double k = double(host.space.meters_per_unit);
        const Vec s = host.scene(r);
        return {s.x * k, s.y * k, s.z * k};
    }
    // Mean distance the bones of a track are displaced from rest, metres.
    double displacement(uint32_t first) const
    {
        double total = 0;
        for (uint32_t i = 0; i < tree.count(); ++i) {
            const Vec p = posed(first, i), b = tree.bind[i];
            total += ::sqrt((p.x - b.x) * (p.x - b.x) + (p.y - b.y) * (p.y - b.y) + (p.z - b.z) * (p.z - b.z));
        }
        return total / tree.count();
    }
};

}  // namespace test
