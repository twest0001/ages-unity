// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Harness of track C's tests: a counting host, a plugin context driven through
// the public API only, and one frame's output arrays.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_vt.h"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                           \
    do {                                                                                   \
        if (!(c)) {                                                                        \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                            \
        }                                                                                  \
    } while (0)
#define OK(call) CHECK((call) == AGES_OK)

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t, uint32_t)
{
    ++g_live;
    return malloc(size_t(size));
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(p);
}

inline int done(const char* name)
{
    CHECK(g_live == 0);
    printf("%s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", name);
    return g_failures ? 1 : 0;
}

using Bytes = std::vector<uint8_t>;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

struct Output {
    ages_vt_frame_output o = {};
    std::vector<ages_vt_page> pages = std::vector<ages_vt_page>(512);
    std::vector<ages_vt_table_write> writes = std::vector<ages_vt_table_write>(65536);
    std::vector<ages_vt_table_range> ranges =
        std::vector<ages_vt_table_range>(AGES_VT_MAX_TEXTURES * AGES_VT_MAX_LEVELS);
    ages_vt_gpu_texture constants[AGES_VT_MAX_TEXTURES] = {};

    void prepare()
    {
        o = {};
        o.size = sizeof(o);
        o.version = AGES_VT_FRAME_OUTPUT_VERSION;
        o.pages = pages.data();
        o.writes = writes.data();
        o.ranges = ranges.data();
        o.constants = constants;
        o.page_capacity = uint32_t(pages.size());
        o.write_capacity = uint32_t(writes.size());
        o.range_capacity = uint32_t(ranges.size());
        o.constant_capacity = AGES_VT_MAX_TEXTURES;
    }
};

inline ages_vt_volume volume(double size_u, double size_v)
{
    ages_vt_volume v = {};
    v.axis_u = { 1, 0, 0 };
    v.axis_v = { 0, 1, 0 };
    v.axis_up = { 0, 0, 1 };
    v.size_u = float(size_u);
    v.size_v = float(size_v);
    v.size_up = 10.0f;
    return v;
}

inline ages_vt_pool_desc pool_desc(uint32_t width_in_pages)
{
    ages_vt_pool_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_VT_POOL_DESC_VERSION;
    d.tile_size = 128;
    d.tile_border = 4;
    d.layer_count = 1;
    d.width_in_pages = width_in_pages;
    d.layer_format[0] = AGES_VT_FORMAT_BGRA8;
    d.layer_flags[0] = AGES_VT_LAYER_SRGB;
    return d;
}

inline ages_vt_texture_desc texture_desc(ages_vt_pool pool, uint32_t width, uint32_t height,
                                         const ages_vt_volume& v)
{
    ages_vt_texture_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_VT_TEXTURE_DESC_VERSION;
    d.pool = pool;
    d.material_type = AGES_VT_MATERIAL_BASE_COLOR;
    d.width_in_pages = width;
    d.height_in_pages = height;
    d.priority = AGES_VT_PRIORITY_NORMAL;
    d.volume = v;
    return d;
}

inline uint32_t word(uint32_t table_id, uint32_t x, uint32_t y, uint32_t level)
{
    return x | (y << 12) | ((level + AGES_VT_FEEDBACK_LEVEL_BIAS) << 24) | (table_id << 28);
}

struct Fixture {
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    const ages_vt_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_vt vt = {};

    // `world` false: a context without any world (a state load target).
    explicit Fixture(bool world = true)
    {
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        api = static_cast<const ages_vt_api*>(desc->api);
        OK(desc->init(&host, &ctx));
        if (world) OK(api->create(ctx, &vt));
    }
    ~Fixture() { desc->shutdown(ctx); }
    Fixture(const Fixture&) = delete;

    // Budgets out of the way; no prefetch, so that one request is one page.
    void generous(uint32_t extra_flags = AGES_VT_QUALITY_RESIDENCY_MIP_BIAS)
    {
        ages_vt_quality q = {};
        q.size = sizeof(q);
        q.version = AGES_VT_QUALITY_VERSION;
        OK(api->default_quality(ctx, &q));
        q.max_uploads_per_frame = 1000;
        q.max_pages_produced_per_frame = 1000;
        q.flags = AGES_VT_QUALITY_SORT_BY_PRIORITY | extra_flags;
        OK(api->set_quality(ctx, vt, &q));
    }
    ages_vt_pool pool(uint32_t width_in_pages)
    {
        const ages_vt_pool_desc d = pool_desc(width_in_pages);
        ages_vt_pool p = {};
        OK(api->pool_create(ctx, vt, &d, &p));
        return p;
    }
    ages_vt_texture texture(ages_vt_pool p, uint32_t width, uint32_t height, const ages_vt_volume& v)
    {
        const ages_vt_texture_desc d = texture_desc(p, width, height, v);
        ages_vt_texture t = {};
        OK(api->texture_create(ctx, vt, &d, &t));
        return t;
    }
    ages_vt_texture_info info(ages_vt_texture t)
    {
        ages_vt_texture_info i = {};
        i.size = sizeof(i);
        i.version = AGES_VT_TEXTURE_INFO_VERSION;
        OK(api->texture_info(ctx, vt, t, &i));
        return i;
    }
    ages_vt_pool_info info(ages_vt_pool p)
    {
        ages_vt_pool_info i = {};
        i.size = sizeof(i);
        i.version = AGES_VT_POOL_INFO_VERSION;
        OK(api->pool_info(ctx, vt, p, &i));
        return i;
    }
    void submit(const std::vector<uint32_t>& words, uint64_t frame)
    {
        OK(api->submit_feedback(ctx, vt, words.data(), uint32_t(words.size()), frame));
    }
    ages_result update(Output& out, uint64_t frame, uint32_t flags = 0)
    {
        ages_vt_frame_input in = {};
        in.size = sizeof(in);
        in.version = AGES_VT_FRAME_INPUT_VERSION;
        in.frame = frame;
        in.flags = flags;
        out.prepare();
        return api->update(ctx, vt, &in, &out.o);
    }
    Bytes save()
    {
        Bytes b;
        const ages_writer w = { &b, write_bytes };
        OK(desc->state_save(ctx, &w));
        return b;
    }
};

// The produced page of (table, level, x, y) for a texture of `width` x `height`
// pages, or null.
inline const ages_vt_page* find_page(const Output& out, uint32_t level, uint32_t x, uint32_t y,
                                     uint32_t width, uint32_t height)
{
    for (uint32_t i = 0; i < out.o.page_count; ++i) {
        const ages_vt_page& p = out.pages[i];
        if (p.level != level) continue;
        const double cu = (p.uv_min[0] + 0.5 * p.uv_size[0]) * (width >> level);
        const double cv = (p.uv_min[1] + 0.5 * p.uv_size[1]) * (height >> level);
        if (uint32_t(floor(cu)) == x && uint32_t(floor(cv)) == y) return &p;
    }
    return nullptr;
}

}  // namespace test
