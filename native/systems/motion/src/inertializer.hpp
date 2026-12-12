// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Inertializer instances: the ABI side of epic/inertial.
#ifndef AGES_MOTION_INERTIALIZER_HPP
#define AGES_MOTION_INERTIALIZER_HPP

#include "epic/inertial/inertialization.hpp"
#include "src/context.hpp"

namespace ages {
namespace motion {

struct Inertializer {
    ages_asset_id skeleton = 0;
    uint64_t user_data = 0;
    inertial::Config config = {};
    inertial::State state = {};
    inertial::Buffers buffers = {};
    // One allocation: bone_scale, curve_name_ids, filtered, is_root, then the block.
    uint8_t* memory = nullptr;
    float* bone_scale = nullptr;
    uint32_t* curve_name_ids = nullptr;
    uint8_t* filtered = nullptr;
    uint8_t* is_root = nullptr;
    uint8_t* block = nullptr;
    uint64_t block_size = 0;
    bool holds_skeleton = false;

    void release(ages_plugin_ctx& ctx);
};

ages_result AGES_CALL inertializer_create(ages_plugin_ctx* ctx, const ages_inertializer_desc* desc,
                                          ages_inertializer* out);
ages_result AGES_CALL inertializer_destroy(ages_plugin_ctx* ctx, ages_inertializer inst);
ages_result AGES_CALL inertialize_request(ages_plugin_ctx* ctx, const ages_inertialize_request* reqs,
                                          uint32_t count);
void AGES_CALL inertialize_range(ages_plugin_ctx* ctx, const ages_inertialize_frame* frame, uint32_t begin,
                                 uint32_t end, uint32_t worker_index);

// One instance outside the table, for another part of the library to own
// (release() and host.destroy() when done).
ages_result inertializer_make(ages_plugin_ctx& ctx, const ages_inertializer_desc* desc, Inertializer** out);
void inertializer_write(const Inertializer& in, BlobWriter& w);
// *out may be set even on failure.
ages_result inertializer_read(ages_plugin_ctx& ctx, BlobReader& r, Inertializer** out);

bool inertializers_save(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result inertializers_load(ages_plugin_ctx& ctx, BlobReader& r);

}  // namespace motion
}  // namespace ages

#endif
