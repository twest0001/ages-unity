// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Warper instances: the ABI side of epic/warp.
#ifndef AGES_MOTION_WARPER_HPP
#define AGES_MOTION_WARPER_HPP

#include "../epic/warp/root_motion_modifier.hpp"
#include "context.hpp"

namespace ages {
namespace motion {

// Windows of one clip that can be open at once.
constexpr uint32_t kMaxModifiers = 8;

struct Warper {
    uint64_t user_data = 0;
    warp::Modifier modifiers[kMaxModifiers] = {};
    uint32_t count = 0;

    void release(ages_plugin_ctx&) {}
};

ages_result AGES_CALL warper_create(ages_plugin_ctx* ctx, const ages_warper_desc* desc, ages_warper* out);
ages_result AGES_CALL warper_destroy(ages_plugin_ctx* ctx, ages_warper inst);
void AGES_CALL warp_range(ages_plugin_ctx* ctx, const ages_warp_frame* frame, uint32_t begin, uint32_t end,
                          uint32_t worker_index);

bool warpers_save(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result warpers_load(ages_plugin_ctx& ctx, BlobReader& r);

}  // namespace motion
}  // namespace ages

#endif
