// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// settings_default and the default settings of every kind.
#include "settings.hpp"

#include "mathx.hpp"

namespace ages {
namespace motion {

void default_settings(const anim::Space& space, ages_inertializer_settings* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_INERTIALIZER_SETTINGS_VERSION;
    out->method = AGES_INERTIAL_METHOD_INERTIALIZE;
    out->default_duration = 0.25f;
    out->extrapolation_half_life = 1.0f;
    out->extrapolation_half_life_min = 0.05f;
    out->extrapolation_half_life_max = 1.0f;
    out->max_translation_velocity = space.cm(500.0f);
    out->max_rotation_velocity = anim::Space::deg(360.0f);
    out->max_scale_velocity = 4.0f;
    out->max_curve_velocity = 100.0f;
    out->linear_scales = 0;
    out->blend_time_multiplier = 1.0f;
    out->default_ease = AGES_EASE_LINEAR;
}

void default_settings(const anim::Space&, ages_mm_character_settings* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_MM_CHARACTER_SETTINGS_VERSION;
    out->blend_time = 0.2f;
    out->max_active_blends = 4;
    out->ease = AGES_EASE_LINEAR;
    out->pose_reselect_history = 0.3f;
    out->play_rate_min = 1.0f;
    out->play_rate_max = 1.0f;
}

void default_settings(const anim::Space& space, ages_orientation_warp_settings* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_ORIENTATION_WARP_SETTINGS_VERSION;
    out->distributed_bone_orientation_alpha = 0.5f;
    out->rotation_interp_speed = 10.0f;
    out->counter_compensate_interp_speed = 45.0f;
    out->max_correction = dmath::kPi;
    out->max_root_motion_delta_to_compensate = anim::Space::deg(45.0f);
    out->min_root_motion_speed = space.cm(10.0f);
    out->locomotion_angle_delta_threshold = 0.5f * dmath::kPi;
    out->flags = AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION;
}

void default_settings(const anim::Space&, ages_stride_warp_settings* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_STRIDE_WARP_SETTINGS_VERSION;
    out->stride_scale_min = 0.0f;
    out->stride_scale_max = 10.0f;
    out->flags = AGES_STRIDE_ORIENT_TO_FLOOR | AGES_STRIDE_COMPENSATE_IK_BY_THIGH | AGES_STRIDE_CLAMP_IK_BY_FK |
                 AGES_STRIDE_DISABLE_NO_ROOT_MOTION;
}

namespace {

template <class T>
ages_result fill(const anim::Space& space, void* out)
{
    uint32_t size;
    memcpy(&size, out, sizeof size);
    if (size < 8) return AGES_ERR_INVALID_ARG;
    T full;
    default_settings(space, &full);
    memcpy(out, &full, size < sizeof full ? size : sizeof full);
    memcpy(out, &size, sizeof size);  // the caller's size stays
    return AGES_OK;
}

void default_schema(ages_mm_schema_desc* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_MM_SCHEMA_DESC_VERSION;
    out->sample_rate = 30.0f;
    out->preprocessor = AGES_MM_PREPROCESS_NORMALIZE;
    out->mirror_axis = AGES_AXIS_RIGHT;
}

void default_database(ages_mm_database_desc* out)
{
    *out = {};
    out->size = uint32_t(sizeof *out);
    out->version = AGES_MM_DATABASE_DESC_VERSION;
    out->search_mode = AGES_MM_SEARCH_PCA_KDTREE;
    out->pca_components = 4;
    out->kdtree_leaf_size = 16;
    out->kdtree_query_neighbors = 200;
    out->continuing_pose_cost_bias = -0.01f;
    out->base_cost_bias = 0.0f;
    out->looping_cost_bias = -0.005f;
}

}  // namespace

void default_settings(const anim::Space&, ages_mm_schema_desc* out) { default_schema(out); }
void default_settings(const anim::Space&, ages_mm_database_desc* out) { default_database(out); }

ages_result AGES_CALL settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const anim::Space& space = ctx->space;
    switch (kind) {
    case AGES_MOTION_SETTINGS_INERTIALIZER: return fill<ages_inertializer_settings>(space, out);
    case AGES_MOTION_SETTINGS_MM_CHARACTER: return fill<ages_mm_character_settings>(space, out);
    case AGES_MOTION_SETTINGS_ORIENTATION_WARP: return fill<ages_orientation_warp_settings>(space, out);
    case AGES_MOTION_SETTINGS_STRIDE_WARP: return fill<ages_stride_warp_settings>(space, out);
    case AGES_MOTION_SETTINGS_MM_SCHEMA: return fill<ages_mm_schema_desc>(space, out);
    case AGES_MOTION_SETTINGS_MM_DATABASE: return fill<ages_mm_database_desc>(space, out);
    default: return AGES_ERR_INVALID_ARG;
    }
}

}  // namespace motion
}  // namespace ages
