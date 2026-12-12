// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A loaded plugin context over the counting test host.
#ifndef AGES_POST_PLUGIN_TEST_HPP
#define AGES_POST_PLUGIN_TEST_HPP

#include <string.h>

#include <vector>

#include "ages/ages_plugin.h"
#include "post/post_core.h"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

struct Plugin {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_post_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Plugin()
    {
        host.space.meters_per_unit = 1.0f;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_post_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Plugin()
    {
        if (ctx) desc->shutdown(ctx);
        CHECK(host.live == 0);
    }

    ages_post_view view()
    {
        ages_post_view_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_POST_VIEW_DESC_VERSION;
        ages_post_view v = {};
        CHECK(api->view_create(ctx, &d, &v) == AGES_OK);
        return v;
    }
    ages_post_settings settings()
    {
        ages_post_settings s = {};
        s.size = sizeof(s);
        s.version = AGES_POST_SETTINGS_VERSION;
        CHECK(api->default_settings(ctx, &s) == AGES_OK);
        s.features = AGES_POST_FEATURE_EXPOSURE;
        return s;
    }
    static ages_post_frame_input input()
    {
        ages_post_frame_input in = {};
        in.size = sizeof(in);
        in.version = AGES_POST_FRAME_INPUT_VERSION;
        in.view_width = in.buffer_width = 1280u;
        in.view_height = in.buffer_height = 720u;
        in.horizontal_fov = 1.5f;
        in.delta_time = 0.016f;
        return in;
    }
    ages_result build(ages_post_view v, const ages_post_settings& s, ages_post_frame_output* out)
    {
        const ages_post_frame_input in = input();
        ages_post_gpu_constants c;
        memset(out, 0, sizeof(*out));
        out->size = sizeof(*out);
        out->version = AGES_POST_FRAME_OUTPUT_VERSION;
        return api->build_frame(ctx, v, &in, &s, out, &c);
    }
    std::vector<uint8_t> save()
    {
        std::vector<uint8_t> blob;
        ages_writer w = {&blob, [](void* user, const void* data, uint64_t size) -> ages_result {
                             auto* b = static_cast<std::vector<uint8_t>*>(user);
                             const uint8_t* p = static_cast<const uint8_t*>(data);
                             b->insert(b->end(), p, p + size);
                             return AGES_OK;
                         }};
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return blob;
    }
};

#endif
