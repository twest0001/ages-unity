// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Motion-matching characters: instances, their per-frame update, debug readback
// and state.
#ifndef AGES_MOTION_MM_CHARACTER_HPP
#define AGES_MOTION_MM_CHARACTER_HPP

#include "../epic/blendstack/blend_stack.hpp"
#include "../epic/mm/update.hpp"
#include "context.hpp"
#include "inertializer.hpp"

namespace ages {
namespace motion {

constexpr uint32_t kMaxDatabases = 16;
constexpr uint32_t kPoseHistory = 16;
constexpr uint32_t kCandidates = 8;

struct MmSettings {
    float blend_time;
    uint32_t max_active_blends;
    int32_t ease;
    float jump_min, jump_max;
    float reselect_history;
    float throttle;
    float play_rate_min, play_rate_max;
    uint32_t flags;
    uint32_t curve_count;
};

// Everything that changes from frame to frame, apart from the pose history.
// Only 4-byte fields: it goes into the state blob as it is.
struct MmState {
    blend::Stack stack;
    mm::PickedHistory picked;
    float search_age;  // s since the last search
    float wanted_rate;
    float cost;
    uint32_t history_count;
    uint32_t history_newest;
};

struct MmCharacter {
    ages_asset_id skeleton = 0;
    uint64_t user_data = 0;
    anim::SkeletonView view;
    MmSettings settings = {};
    ages_asset_id databases[kMaxDatabases] = {};
    uint32_t database_count = 0;
    MmState state = {};
    // One allocation.
    uint8_t* memory = nullptr;
    uint32_t* curve_name_ids = nullptr;   // [curve_count]
    float* curves = nullptr;              // [curve_count] last output
    ages_transform* history_world = nullptr;  // [kPoseHistory]
    float* history_age = nullptr;             // [kPoseHistory]
    ages_transform* history_model = nullptr;  // [kPoseHistory * bone_count]
    Inertializer* inertial = nullptr;
    bool holds_skeleton = false;
    bool holds_databases = false;
    ages_mm_candidate candidates[kCandidates] = {};
    uint32_t candidate_count = 0;

    void release(ages_plugin_ctx& ctx);
};

ages_result AGES_CALL mm_create(ages_plugin_ctx* ctx, const ages_mm_character_desc* desc, ages_mm_character* out);
ages_result AGES_CALL mm_destroy(ages_plugin_ctx* ctx, ages_mm_character inst);
ages_result AGES_CALL mm_set_databases(ages_plugin_ctx* ctx, ages_mm_character inst, const ages_asset_id* databases,
                                       uint32_t count);
ages_result AGES_CALL mm_debug_candidates(ages_plugin_ctx* ctx, ages_mm_character inst, ages_mm_candidate* out,
                                          uint32_t capacity, uint32_t* out_count);
void AGES_CALL mm_update_range(ages_plugin_ctx* ctx, const ages_mm_frame* frame, uint32_t begin, uint32_t end,
                               uint32_t worker_index);

bool mm_characters_save(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result mm_characters_load(ages_plugin_ctx& ctx, BlobReader& r);

}  // namespace motion
}  // namespace ages

#endif
