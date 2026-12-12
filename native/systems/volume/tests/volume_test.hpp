// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the volume tests: the plugin entry, a byte writer and a 32^3 volume.
#pragma once

#include <string.h>

#include <vector>

#include "ages/ages_volume.h"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace volume_test {

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    Bytes* out = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

inline Bytes cook(const ages_volume_api& api, ages_plugin_ctx* ctx)
{
    ages_volume_builder_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_VOLUME_BUILDER_DESC_VERSION;
    d.voxels[0] = d.voxels[1] = d.voxels[2] = 32;
    d.frame_count = 1;
    d.frames_per_second = 24.0f;
    d.voxel_size_m = 0.1f;
    d.format_a = AGES_VOLUME_FORMAT_FLOAT32;
    d.channels_a = 1;
    d.semantic[AGES_VOLUME_SEMANTIC_DENSITY] = 1;
    ages_volume_builder b = {};
    CHECK(api.builder_create(ctx, &d, &b) == AGES_OK);
    const std::vector<float> ones(32 * 32 * 32, 1.0f);
    const ages_volume_box box = {{0, 0, 0}, {32, 32, 32}};
    const ages_cview voxels = {ones.data(), ones.size(), sizeof(float), 0};
    CHECK(api.builder_add_voxels(ctx, b, 0, 0, &box, &voxels) == AGES_OK);
    Bytes file;
    const ages_writer writer = {&file, append};
    CHECK(api.builder_finish(ctx, b, &writer) == AGES_OK);
    CHECK(api.builder_destroy(ctx, b) == AGES_OK);
    CHECK(file.size() > sizeof(ages_volume_file_header));
    return file;
}

}  // namespace volume_test
