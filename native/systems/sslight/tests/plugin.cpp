// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin through its table: validation, histories, depth reconstruction,
// profiles, state round trip and damaged state blobs.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_sslight.h"
#include "ages/core/blob.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

int g_failures = 0;
long g_live = 0;

#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            if (g_failures < 30) printf("  %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 30)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
void AGES_CALL log_line(void*, int32_t, const char*, const char*) {}

ages_result AGES_CALL write_blob(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& out = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* b = static_cast<const uint8_t*>(data);
    out.insert(out.end(), b, b + size);
    return AGES_OK;
}

struct Plugin {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_sslight_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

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
        CHECK(desc != nullptr);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_sslight_api*>(desc->api);
    }
    ~Plugin()
    {
        if (ctx) desc->shutdown(ctx);
    }
    ages_sslight_view view()
    {
        ages_sslight_view_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_SSLIGHT_VIEW_DESC_VERSION;
        ages_sslight_view v = {};
        CHECK(api->view_create(ctx, &d, &v) == AGES_OK);
        return v;
    }
};

// Reversed-Z, [0,1] depth, 90 degree vertical field of view, infinite far plane.
ages_sslight_frame_input frame_input(uint32_t frame)
{
    ages_sslight_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_SSLIGHT_FRAME_INPUT_VERSION;
    for (int i = 0; i < 4; ++i) in.camera_relative_to_view[i * 5] = 1.0f;
    in.view_to_clip[0] = 9.0f / 16.0f;
    in.view_to_clip[5] = 1.0f;
    in.view_to_clip[11] = 1.0f;  // clip.w = view z
    in.view_to_clip[14] = 0.1f;  // clip.z = near
    in.clip_flags = AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE | AGES_SSLIGHT_CLIP_REVERSED_Z | AGES_SSLIGHT_CLIP_UV_Y_DOWN;
    in.viewport_width = in.buffer_width = 1920;
    in.viewport_height = in.buffer_height = 1080;
    in.frame_index = frame;
    in.pre_exposure = 1.0f;
    return in;
}

struct Frame {
    ages_sslight_frame_output out = {};
    ages_sslight_gpu_constants constants = {};
    ages_result build(Plugin& p, ages_sslight_view v, const ages_sslight_frame_input& in)
    {
        out.size = sizeof(out);
        out.version = AGES_SSLIGHT_FRAME_OUTPUT_VERSION;
        return p.api->build_frame(p.ctx, v, &in, &out, &constants);
    }
};

void frames_and_validation()
{
    Plugin p;
    const ages_sslight_view v = p.view();
    Frame f;
    CHECK(f.build(p, v, frame_input(0)) == AGES_OK);
    CHECK(f.out.passes & AGES_SSLIGHT_PASS_AO);
    CHECK(f.out.dirty & AGES_SSLIGHT_DIRTY_AO_HISTORY);
    CHECK(f.out.sizes.hzb_width == 1024 && f.out.sizes.hzb_height == 1024);
    // view_z = 1 / (depth * x + y): depth 1 is the near plane, 0 is infinity.
    CHECK(fabsf(1.0f / (f.constants.view.depth.x + f.constants.view.depth.y) - 0.1f) < 1e-6f);
    CHECK(fabsf(f.constants.view.depth.y) < 1e-6f);
    CHECK(f.build(p, v, frame_input(1)) == AGES_OK);
    CHECK(!(f.out.dirty & AGES_SSLIGHT_DIRTY_AO_HISTORY));

    ages_sslight_frame_input bad = frame_input(2);
    bad.view_to_clip[0] = NAN;
    CHECK(f.build(p, v, bad) == AGES_ERR_INVALID_ARG);
    bad = frame_input(2);
    bad.light_count = 5;
    CHECK(f.build(p, v, bad) == AGES_ERR_INVALID_ARG);
    CHECK(f.build(p, ages_sslight_view{12345}, frame_input(2)) == AGES_ERR_INVALID_HANDLE);

    ages_sslight_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_SSLIGHT_SETTINGS_VERSION;
    CHECK(p.api->get_settings(p.ctx, v, &s) == AGES_OK);
    s.effects = 15;
    s.ssr_quality = 99;
    CHECK(p.api->set_settings(p.ctx, v, &s) == AGES_OK);
    CHECK(p.api->get_settings(p.ctx, v, &s) == AGES_OK);
    CHECK(s.ssr_quality == 4);
    ages_sslight_frame_input in = frame_input(2);
    in.light_count = 1;
    in.lights[0].kind = AGES_SSLIGHT_LIGHT_DIRECTIONAL;
    in.lights[0].vector = {0.3f, 0.8f, 0.5f};
    in.lights[0].intensity = 1.0f;
    CHECK(f.build(p, v, in) == AGES_OK);
    CHECK(!(f.out.passes & AGES_SSLIGHT_PASS_SSR)); // no previous colour yet
    CHECK(f.out.shadows[0].technique == AGES_SSLIGHT_TECHNIQUE_BEND);
    CHECK(f.build(p, v, in) == AGES_OK);
    CHECK(f.out.passes & AGES_SSLIGHT_PASS_SSR);
}

std::vector<uint8_t> save(Plugin& p)
{
    std::vector<uint8_t> blob;
    const ages_writer w = {&blob, write_blob};
    CHECK(p.desc->state_save(p.ctx, &w) == AGES_OK);
    return blob;
}

std::vector<uint8_t> make_state()
{
    Plugin p;
    const ages_sslight_view v = p.view();
    ages_sslight_profile_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_SSLIGHT_PROFILE_VERSION;
    CHECK(p.api->default_profile(p.ctx, &d) == AGES_OK);
    ages_sslight_profile profile = {};
    CHECK(p.api->profile_create(p.ctx, &d, &profile) == AGES_OK);
    uint32_t index = 0, rows = 0;
    CHECK(p.api->profile_index(p.ctx, profile, &index) == AGES_OK && index == 1);
    CHECK(p.api->profile_table(p.ctx, nullptr, 0, &rows) == AGES_ERR_BUFFER_TOO_SMALL && rows == 2);
    std::vector<float> table(size_t(rows) * AGES_SSLIGHT_PROFILE_ROW_TEXELS * 4);
    CHECK(p.api->profile_table(p.ctx, table.data(), table.size(), &rows) == AGES_OK);
    Frame f;
    CHECK(f.build(p, v, frame_input(0)) == AGES_OK);
    return save(p);
}

void state()
{
    const std::vector<uint8_t> blob = make_state();
    {
        Plugin p;
        CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(save(p) == blob);
    }
    // 10 000 damaged copies, resealed so the damage reaches the chunk parser.
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 10000; ++i) {
        std::vector<uint8_t> b = blob;
        for (int edit = 0; edit < 4; ++edit) {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            b[size_t(seed % b.size())] ^= uint8_t(1u << ((seed >> 40) & 7));
        }
        ages_state_header h;
        memcpy(&h, b.data(), sizeof(h));
        h.total_size = b.size();
        h.crc32 = ages::crc32(b.data() + sizeof(h), b.size() - sizeof(h));
        memcpy(b.data(), &h, sizeof(h));
        Plugin p;
        const ages_result r = p.desc->state_load(p.ctx, b.data(), b.size());
        if (r == AGES_OK) save(p);
    }
}

}  // namespace

int main()
{
    frames_and_validation();
    state();
    CHECK(g_live == 0);
    printf("%s ages_sslight plugin\n", g_failures ? "AGES-FAIL" : "AGES-PASS");
    return g_failures ? 1 : 0;
}
