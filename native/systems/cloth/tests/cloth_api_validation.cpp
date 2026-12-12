// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad handles, wrong sizes and corrupt blobs return errors, and an empty context
// round-trips its state (part of A-solver.md lines 7 and 9; the cases that need a
// cooked asset wait for Track C).
#include <string.h>

#include <vector>

#include "ages/ages_cloth.h"
#include "ages/ages_plugin.h"
#include "ages/epic/ages_cloth_config.h"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

static ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& out = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out.insert(out.end(), p, p + size);
    return AGES_OK;
}

int main()
{
    TestHost host;
    host.space.up = ages_vec3{0, 0, 1};   // AGES-AXIS-OK: test space
    host.space.meters_per_unit = 1.f;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    const ages_cloth_api& api = *static_cast<const ages_cloth_api*>(desc->api);

    ages_cloth_config config = {};
    CHECK(api.config_default(ctx, &config) != AGES_OK);   // size not set
    config.size = sizeof config;
    config.version = AGES_CLOTH_CONFIG_VERSION;
    CHECK(api.config_default(ctx, &config) == AGES_OK);
    CHECK(config.gravity.z < -9.8f && config.gravity.z > -9.81f);   // metres

    const ages_cloth_instance bad = {12345};
    CHECK(api.instance_destroy(ctx, bad) == AGES_ERR_INVALID_HANDLE);
    CHECK(api.instance_set_config(ctx, bad, &config) == AGES_ERR_INVALID_HANDLE);
    CHECK(api.step(ctx, nullptr) == AGES_ERR_INVALID_ARG);
    ages_cloth_step_frame frame = {};
    CHECK(api.step(ctx, &frame) == AGES_ERR_INVALID_ARG);   // size not set
    frame.size = sizeof frame;
    frame.version = AGES_CLOTH_DESC_VERSION;
    CHECK(api.step(ctx, &frame) == AGES_OK);                // no items
    frame.item_count = 1;
    CHECK(api.step(ctx, &frame) == AGES_ERR_INVALID_ARG);   // items missing
    const uint8_t junk[64] = {1, 2, 3};
    CHECK(api.asset_register(ctx, 1, junk, sizeof junk, 0) != AGES_OK);

    std::vector<uint8_t> blob, again;
    ages_writer writer = {&blob, append};
    CHECK(desc->state_save(ctx, &writer) == AGES_OK);
    CHECK(desc->state_load(ctx, blob.data(), blob.size()) == AGES_OK);
    writer.user = &again;
    CHECK(desc->state_save(ctx, &writer) == AGES_OK);
    CHECK(blob == again);
    for (size_t i = sizeof(ages_state_header); i < blob.size(); ++i) {   // any flipped payload byte fails
        std::vector<uint8_t> broken = blob;
        broken[i] ^= 0x5A;
        CHECK(desc->state_load(ctx, broken.data(), broken.size()) != AGES_OK);
    }
    desc->shutdown(ctx);
    CHECK(host.live == 0);
    printf("AGES-PASS ages_cloth_api_validation\n");
    return 0;
}
