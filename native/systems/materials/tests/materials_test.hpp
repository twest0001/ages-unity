// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the materials tests: a leak-counting host, checks and a fixture with
// a few documents.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_materials.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                    \
    do {                                                                            \
        if (!(c)) {                                                                 \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                     \
        }                                                                           \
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

// Ids used by the fixture.
constexpr uint32_t kBase = 1, kCoat = 2, kRust = 3;       // layers
constexpr uint32_t kMask = 10;                            // blend
constexpr uint32_t kPaint = 100, kRusted = 101;           // materials
constexpr uint32_t kTexAlbedo = 500, kTexMask = 501;

struct Fixture {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_materials_api* api = nullptr;

    explicit Fixture(bool documents = true)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 0, 1};
        space.forward = {1, 0, 0};
        space.right = {0, 1, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 0.01f;
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_materials_api*>(desc->api);
        if (documents) register_documents();
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    void layer(uint32_t id, uint32_t flags, const ages_mat_texture_binding* tex = nullptr, uint32_t ntex = 0)
    {
        ages_mat_layer_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_MAT_LAYER_DESC_VERSION;
        d.flags = flags;
        d.textures = tex;
        d.texture_count = ntex;
        d.uv_scale[0] = d.uv_scale[1] = 1;
        CHECK(api->layer_set(ctx, id, &d) == AGES_OK);
    }
    ages_result material(uint32_t id, const ages_mat_entry* entries, uint32_t count)
    {
        ages_mat_material_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_MAT_MATERIAL_DESC_VERSION;
        d.entry_count = count;
        d.entries = entries;
        return api->material_set(ctx, id, &d);
    }
    void register_documents()
    {
        const ages_mat_texture_binding albedo = {AGES_MAT_ATTR_DIFFUSE_ALBEDO, kTexAlbedo, AGES_MAT_CHANNELS_RGBA, 0,
                                                 AGES_MAT_TEX_SRGB};
        layer(kBase, AGES_MAT_LAYER_METALLIC, &albedo, 1);
        layer(kCoat, AGES_MAT_LAYER_SUBSURFACE);
        layer(kRust, 0);
        ages_mat_blend_desc b = {};
        b.size = sizeof(b);
        b.version = AGES_MAT_BLEND_DESC_VERSION;
        b.mask_source = AGES_MAT_MASK_TEXTURE;
        b.channel = AGES_MAT_CHANNEL_R;
        b.texture_id = kTexMask;
        b.weight = 1;
        CHECK(api->blend_set(ctx, kMask, &b) == AGES_OK);
        const ages_mat_entry paint[2] = {{kBase, 0, 0, 0}, {kCoat, 0, AGES_MAT_OP_VERTICAL, 0}};
        CHECK(material(kPaint, paint, 2) == AGES_OK);
        const ages_mat_entry rusted[2] = {{kBase, 0, 0, 0}, {kRust, kMask, AGES_MAT_OP_BLEND, 0}};
        CHECK(material(kRusted, rusted, 2) == AGES_OK);
    }

    ages_mat_compiled compiled(ages_mat_instance i) const
    {
        ages_mat_compiled c = {};
        c.size = sizeof(c);
        c.version = AGES_MAT_COMPILED_VERSION;
        CHECK(api->instance_info(ctx, i, &c) == AGES_OK);
        return c;
    }
    std::vector<ages_mat_f4> block(ages_mat_instance i) const
    {
        std::vector<ages_mat_f4> out(AGES_MAT_MAX_PARAM_F4);
        uint32_t n = 0;
        CHECK(api->instance_write_params(ctx, i, out.data(), AGES_MAT_MAX_PARAM_F4, &n) == AGES_OK);
        out.resize(n);
        return out;
    }
    static ages_mat_param attr(uint32_t path, uint32_t index, float x)
    {
        ages_mat_param p = {};
        p.entry_path = path;
        p.target = AGES_MAT_TARGET_ATTR;
        p.index = index;
        p.value = {x, x, x, x};
        return p;
    }
};

}  // namespace test
