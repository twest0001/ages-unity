// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Pose warper instances: the ABI side of epic/posewarp.
#ifndef AGES_MOTION_POSE_WARPER_HPP
#define AGES_MOTION_POSE_WARPER_HPP

#include "../epic/posewarp/pose_warp.hpp"
#include "ages/animcore/skeleton.hpp"
#include "context.hpp"

namespace ages {
namespace motion {

struct PoseWarper {
    ages_asset_id skeleton = 0;
    uint64_t user_data = 0;
    anim::SkeletonView view;
    posewarp::Settings settings = {};
    posewarp::State state = {};
    bool holds_skeleton = false;

    void release(ages_plugin_ctx& ctx);
};

ages_result AGES_CALL pose_warper_create(ages_plugin_ctx* ctx, const ages_pose_warper_desc* desc,
                                         ages_pose_warper* out);
ages_result AGES_CALL pose_warper_destroy(ages_plugin_ctx* ctx, ages_pose_warper inst);
void AGES_CALL pose_warp_range(ages_plugin_ctx* ctx, const ages_pose_warp_frame* frame, uint32_t begin,
                               uint32_t end, uint32_t worker_index);

bool pose_warpers_save(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result pose_warpers_load(ages_plugin_ctx& ctx, BlobReader& r);

}  // namespace motion
}  // namespace ages

#endif
