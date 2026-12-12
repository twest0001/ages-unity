// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the flesh tests: a leak-counting Y-up metre host, checks, a box surface
// and a cooked box asset.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_flesh.h"
#include "src/internal.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);   \
            ++test::g_failures;                                                                   \
        }                                                                                         \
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
inline void AGES_CALL log_line(void*, int32_t, const char*, const char*) {}

struct Host {
    ages_space space = {};
    ages_host_api api = {};
    Host()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;
    ages::Host core() const { return ages::Host(&api); }
};

inline ages_result AGES_CALL write_vector(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& out = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out.insert(out.end(), p, p + size);
    return AGES_OK;
}
inline ages_writer writer(std::vector<uint8_t>& out) { return {&out, write_vector}; }

template <class T>
ages_cview view(const std::vector<T>& v, uint32_t per_element = 1)
{
    ages_cview c = {};
    c.data = v.empty() ? nullptr : v.data();
    c.count = v.size() / per_element;
    c.stride = uint32_t(sizeof(T) * per_element);
    return c;
}

// Closed box surface [0,sx]x[0,sy]x[0,sz], outward winding.
inline void box_surface(float sx, float sy, float sz, std::vector<ages_vec3>& p, std::vector<uint32_t>& tri)
{
    p = {{0, 0, 0}, {sx, 0, 0}, {sx, sy, 0}, {0, sy, 0}, {0, 0, sz}, {sx, 0, sz}, {sx, sy, sz}, {0, sy, sz}};
    tri = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
           3, 7, 6, 3, 6, 2, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
}

// A lattice-meshed box whose vertices at y == 0 are kinematic (one bone).
struct Box {
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> tets;
    std::vector<float> kinematic;
    std::vector<ages_flesh_influence> influences;
    std::vector<uint32_t> names = {1u};
    std::vector<ages_transform> bind;
    ages_flesh_asset_cook_desc desc = {};

    bool build(ages::Host host, float sx = 0.2f, float sy = 0.4f, float sz = 0.2f, float cell = 0.1f)
    {
        std::vector<ages_vec3> surface;
        std::vector<uint32_t> tri;
        box_surface(sx, sy, sz, surface, tri);
        ages_flesh_tetrahedralize_desc t = {};
        t.size = sizeof(t);
        t.version = AGES_FLESH_DESC_VERSION;
        t.cell_size = cell;
        t.positions = view(surface);
        t.indices = view(tri);
        uint32_t nv = 0, nt = 0;
        ages_view none = {};
        ages::flesh::tetrahedralize(host, t, none, &nv, none, &nt);
        if (!nv || !nt) return false;
        positions.resize(nv);
        tets.resize(size_t(nt) * 4);
        ages_view vp = {positions.data(), nv, sizeof(ages_vec3), 0};
        ages_view vt = {tets.data(), nt, 16, 0};
        if (ages::flesh::tetrahedralize(host, t, vp, &nv, vt, &nt) != AGES_OK) return false;
        kinematic.assign(nv, 0.0f);
        influences.assign(nv, ages_flesh_influence{{0, 0, 0, 0}, {1, 0, 0, 0}});
        for (uint32_t i = 0; i < nv; ++i)
            if (positions[i].y < cell * 0.25f) kinematic[i] = 1.0f;
        ages_transform identity = {};
        identity.rot.w = 1;
        identity.scale = {1, 1, 1};
        bind = {identity};
        desc = {};
        desc.size = sizeof(desc);
        desc.version = AGES_FLESH_DESC_VERSION;
        desc.positions = view(positions);
        desc.tets = view(tets, 4);
        desc.kinematic = view(kinematic);
        desc.influences = view(influences);
        desc.bone_name_ids = view(names);
        desc.bind_pose = view(bind);
        desc.material.youngs_modulus_pa = 1e5f;
        desc.material.poisson_ratio = 0.45f;
        desc.material.density_kg_m3 = 1000.0f;
        return true;
    }
};

// An 8-byte aligned copy of a blob (what parse_* require).
struct Aligned {
    std::vector<uint64_t> words;
    uint64_t size = 0;
    explicit Aligned(const std::vector<uint8_t>& b) : words((b.size() + 7) / 8), size(b.size())
    {
        if (!b.empty()) memcpy(words.data(), b.data(), b.size());
    }
    uint8_t* data() { return reinterpret_cast<uint8_t*>(words.data()); }
};

} // namespace test
