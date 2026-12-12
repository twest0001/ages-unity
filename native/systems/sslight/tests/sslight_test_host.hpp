// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A minimal host around the plugin for the tests: a space in given units, malloc,
// one view.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ages/ages_sslight.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace sslight_test {

inline int g_failures = 0;

#define SSL_CHECK(c)                                                          \
    do {                                                                      \
        if (!(c)) {                                                           \
            if (sslight_test::g_failures < 30) printf("  %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++sslight_test::g_failures;                                       \
        }                                                                     \
    } while (0)

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 30)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (p) free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t, const char*, const char*) {}

struct Host {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_sslight_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_sslight_view view = {};

    explicit Host(float meters_per_unit)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = meters_per_unit;
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        SSL_CHECK(desc != nullptr);
        SSL_CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_sslight_api*>(desc->api);
        ages_sslight_view_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_SSLIGHT_VIEW_DESC_VERSION;
        SSL_CHECK(api->view_create(ctx, &d, &view) == AGES_OK);
    }
    ~Host()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
};

inline ages_sslight_frame_input input(uint32_t clip_flags)
{
    ages_sslight_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_SSLIGHT_FRAME_INPUT_VERSION;
    for (int i = 0; i < 4; ++i) in.camera_relative_to_view[i * 5] = 1.0f;
    in.clip_flags = clip_flags;
    in.viewport_width = in.buffer_width = 1280;
    in.viewport_height = in.buffer_height = 720;
    in.pre_exposure = 1.0f;
    return in;
}

}  // namespace sslight_test
