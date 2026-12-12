// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// settings_default: the defaults of every solver and op settings struct of
// ages_retarget_defs.h, in the host's units. A null settings pointer in a rig or
// retargeter desc cooks with these.
#include "src/settings.hpp"

#include <string.h>

#include "ages/epic/ages_retarget_defs.h"
#include "src/context.hpp"

namespace ages {
namespace retarget {
namespace {

const ages_quat kIdentityQuat = {0.0f, 0.0f, 0.0f, 1.0f};
const ages_transform kIdentity = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 0.0f, {1.0f, 1.0f, 1.0f}, 0.0f};

void ones(float* v) { v[0] = v[1] = v[2] = 1.0f; }

template <class T>
T* start(void* out, uint32_t version = 1u)
{
    T* s = static_cast<T*>(out);
    memset(s, 0, sizeof(T));
    uint32_t head[2] = {uint32_t(sizeof(T)), version};
    memcpy(s, head, sizeof head);
    return s;
}

// Writes the full struct of `kind` to `out` (which has room for it); returns
// its size, or 0 for an unknown kind.
uint32_t solver_defaults(const anim::Space& space, int32_t kind, void* out)
{
    switch (kind) {
    case AGES_IK_SOLVER_FULL_BODY: {
        ages_fbik_settings* s = start<ages_fbik_settings>(out, AGES_FBIK_SETTINGS_VERSION);
        s->root_bone = AGES_ANIM_NO_BONE;
        s->iterations = 20;
        s->mass_multiplier = 1.0f;
        s->root_behavior = AGES_FBIK_ROOT_PREPULL;
        ones(s->prepull_rotation_axis_alpha);
        s->prepull_position_alpha = 1.0f;
        ones(s->prepull_position_axis_alpha);
        s->pull_chain_alpha = 1.0f;
        s->max_angle = anim::Space::deg(30.0f);
        s->over_relaxation = 1.3f;
        return sizeof *s;
    }
    case AGES_IK_SOLVER_LIMB: {
        ages_limb_solver_settings* s = start<ages_limb_solver_settings>(out, AGES_LIMB_SOLVER_SETTINGS_VERSION);
        s->start_bone = s->end_bone = AGES_ANIM_NO_BONE;
        s->reach_precision = space.cm(0.01f);
        s->hinge_axis = AGES_BONE_AXIS_NONE;
        s->max_iterations = 12;
        s->min_rotation_angle = anim::Space::deg(15.0f);
        s->average_pull = 1;
        s->pull_distribution = 0.5f;
        s->reach_step_alpha = 0.7f;
        s->twist_forward_axis = AGES_BONE_AXIS_Y;
        return sizeof *s;
    }
    case AGES_IK_SOLVER_POLE: {
        ages_pole_solver_settings* s = start<ages_pole_solver_settings>(out, AGES_POLE_SOLVER_SETTINGS_VERSION);
        s->start_bone = s->end_bone = AGES_ANIM_NO_BONE;
        s->alpha = 1.0f;
        return sizeof *s;
    }
    case AGES_IK_SOLVER_BODY_MOVER: {
        ages_body_mover_settings* s = start<ages_body_mover_settings>(out, AGES_BODY_MOVER_SETTINGS_VERSION);
        s->start_bone = AGES_ANIM_NO_BONE;
        s->position_alpha = 1.0f;
        ones(s->position_alpha_positive);
        ones(s->position_alpha_negative);
        s->rotation_alpha = 1.0f;
        ones(s->rotation_axis_alpha);
        return sizeof *s;
    }
    case AGES_IK_SOLVER_SET_TRANSFORM: {
        ages_set_transform_settings* s = start<ages_set_transform_settings>(out, AGES_SET_TRANSFORM_SETTINGS_VERSION);
        s->bone = AGES_ANIM_NO_BONE;
        s->position_alpha = s->rotation_alpha = s->alpha = 1.0f;
        s->propagate_to_children = 1;
        return sizeof *s;
    }
    case AGES_IK_SOLVER_STRETCH_LIMB: {
        ages_stretch_limb_settings* s = start<ages_stretch_limb_settings>(out, AGES_STRETCH_LIMB_SETTINGS_VERSION);
        s->start_bone = s->end_bone = AGES_ANIM_NO_BONE;
        s->enable_stretching = 1;
        s->max_stretch_distance = -1.0f;
        s->stretch_start_percent = 0.95f;
        s->rotation_mode = AGES_STRETCH_ROTATE_ORIENT_TO_GOAL;
        s->rotate_end_bone_with_goal = 1.0f;
        s->iterations = 8;
        s->squash_mode = AGES_STRETCH_SQUASH_UNIFORM;
        s->squash_strength = 50.0f;
        return sizeof *s;
    }
    default: return 0;
    }
}

uint32_t op_defaults(const anim::Space& space, int32_t kind, void* out)
{
    switch (kind) {
    case AGES_RETARGET_OP_SCALE_SOURCE: {
        ages_rt_scale_source_settings* s = start<ages_rt_scale_source_settings>(out);
        s->scale = 1.0f;
        s->pivot = AGES_RT_PIVOT_ORIGIN;
        s->pivot_bone = AGES_ANIM_NO_BONE;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_PELVIS_MOTION: {
        ages_rt_pelvis_motion_settings* s = start<ages_rt_pelvis_motion_settings>(out);
        s->source_pelvis = s->target_pelvis = AGES_ANIM_NO_BONE;
        s->ground_falloff_height_percent = 0.9f;
        s->rotation_alpha = 1.0f;
        s->rotation_offset_local = s->rotation_offset_global = kIdentityQuat;
        s->translation_alpha = 1.0f;
        ones(s->blend_to_source_weights);
        s->scale_horizontal = s->scale_vertical = 1.0f;
        s->affect_ik_horizontal = 1.0f;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_FK_CHAINS: start<ages_rt_fk_chains_settings>(out);
        return sizeof(ages_rt_fk_chains_settings);
    case AGES_RETARGET_OP_IK_CHAINS: start<ages_rt_ik_chains_settings>(out);
        return sizeof(ages_rt_ik_chains_settings);
    case AGES_RETARGET_OP_RUN_IK: start<ages_rt_run_ik_settings>(out);
        return sizeof(ages_rt_run_ik_settings);
    case AGES_RETARGET_OP_ROOT_MOTION: {
        ages_rt_root_motion_settings* s = start<ages_rt_root_motion_settings>(out);
        s->source_root = s->target_root = s->target_pelvis = AGES_ANIM_NO_BONE;
        s->root_motion_source = AGES_RT_ROOT_FROM_SOURCE_ROOT;
        s->height_source = AGES_RT_ROOT_HEIGHT_FROM_SOURCE;
        s->global_offset = kIdentity;
        s->maintain_offset_from_pelvis = 1;
        s->propagate_to_non_retargeted_children = 1;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_PIN_BONE: {
        ages_rt_pin_bone_settings* s = start<ages_rt_pin_bone_settings>(out);
        s->copy_from_skeleton = AGES_RT_TARGET;
        s->copy_translation = s->copy_rotation = s->copy_scale = 1;
        s->translation_mode = AGES_RT_PIN_POS_COPY_GLOBAL;
        s->rotation_mode = AGES_RT_PIN_ROT_COPY_GLOBAL;
        s->global_offset = s->local_offset = kIdentity;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_SPEED_PLANTING: {
        ages_rt_speed_planting_settings* s = start<ages_rt_speed_planting_settings>(out);
        s->alpha = 1.0f;
        s->speed_threshold = space.cm(15.0f);
        s->blend_method = AGES_RT_PLANT_SPRING;
        s->max_blend_speed = space.cm(900.0f);
        s->time_to_max_speed = 0.2f;
        s->arrival_speed_gain = 10.0f;
        s->spring_strength = 3.0f;
        s->stiffness = 250.0f;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_STRIDE_WARPING: {
        ages_rt_stride_warping_settings* s = start<ages_rt_stride_warping_settings>(out);
        s->alpha = 1.0f;
        s->direction_source = AGES_RT_WARP_DIR_GOALS;
        s->warp_forwards = 1.0f;
        s->warp_splay = 1.0f;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT: {
        ages_rt_floor_constraint_settings* s = start<ages_rt_floor_constraint_settings>(out);
        s->alpha = 1.0f;
        s->height_falloff_offset = space.cm(8.0f);
        s->height_falloff_distance = space.cm(20.0f);
        return sizeof *s;
    }
    case AGES_RETARGET_OP_BLEND_TO_SOURCE: start<ages_rt_blend_to_source_settings>(out)->alpha = 1.0f;
        return sizeof(ages_rt_blend_to_source_settings);
    case AGES_RETARGET_OP_OFFSET_GOALS: {
        ages_rt_offset_goals_settings* s = start<ages_rt_offset_goals_settings>(out);
        s->alpha = s->translation_alpha = s->rotation_alpha = 1.0f;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_SCALE_GOALS: start<ages_rt_scale_goals_settings>(out)->alpha = 1.0f;
        return sizeof(ages_rt_scale_goals_settings);
    case AGES_RETARGET_OP_STRETCH_CHAIN: start<ages_rt_stretch_chain_settings>(out);
        return sizeof(ages_rt_stretch_chain_settings);
    case AGES_RETARGET_OP_ALIGN_POLE: start<ages_rt_align_pole_settings>(out)->alpha = 1.0f;
        return sizeof(ages_rt_align_pole_settings);
    case AGES_RETARGET_OP_ADDITIVE_POSE: {
        ages_rt_additive_pose_settings* s = start<ages_rt_additive_pose_settings>(out);
        s->alpha = 1.0f;
        s->pelvis_bone = AGES_ANIM_NO_BONE;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_COPY_BASE_POSE: {
        ages_rt_copy_base_pose_settings* s = start<ages_rt_copy_base_pose_settings>(out);
        s->copy_base_pose = 1;
        s->copy_from_start = AGES_ANIM_NO_BONE;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_CURVE_REMAP: {
        ages_rt_curve_remap_settings* s = start<ages_rt_curve_remap_settings>(out);
        s->copy_all_source_curves = s->remap_curves = 1;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_FILTER_BONE: {
        ages_rt_filter_bone_settings* s = start<ages_rt_filter_bone_settings>(out);
        s->alpha = 1.0f;
        s->responsiveness = 0.5f;
        s->cutoff_frequency = 1.5f;
        s->velocity_cutoff_frequency = 20.0f;
        s->reset_on_playback = 1;
        return sizeof *s;
    }
    case AGES_RETARGET_OP_RETARGET_POSE: start<ages_rt_retarget_pose_settings>(out);
        return sizeof(ages_rt_retarget_pose_settings);
    default: return 0;
    }
}

}  // namespace

const void* settings_or_default(const anim::Space& space, bool op, int32_t kind, const void* settings,
                                DefaultSettings* scratch)
{
    if (settings) return settings;
    const uint32_t size = op ? op_defaults(space, kind, scratch->bytes) : solver_defaults(space, kind, scratch->bytes);
    return size ? scratch->bytes : nullptr;
}

ages_result AGES_CALL settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    uint32_t size;
    memcpy(&size, out, sizeof size);
    if (size < 8) return AGES_ERR_INVALID_ARG;
    DefaultSettings full;
    uint32_t written = 0;
    const int32_t sub = kind & 0xff;
    if ((kind & ~0xff) == AGES_RETARGET_SETTINGS_SOLVER) written = solver_defaults(ctx->space, sub, full.bytes);
    else if ((kind & ~0xff) == AGES_RETARGET_SETTINGS_OP) written = op_defaults(ctx->space, sub, full.bytes);
    if (!written) return AGES_ERR_INVALID_ARG;
    memcpy(out, full.bytes, size < written ? size : written);
    memcpy(out, &size, sizeof size);  // the caller's size stays
    return AGES_OK;
}

}  // namespace retarget
}  // namespace ages
