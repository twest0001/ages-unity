// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// evaluate_range: the stage order of DESIGN section 2. RANGE: each item writes
// only its own instance's memory and its own slices of the caller's arrays.
#include "internal.hpp"

namespace ages {
namespace facerig {
namespace {

void write_joints(const Rig& rig, const Instance& inst, bool composed, ages_transform* out)
{
    const uint32_t count = rig.view.joint_count;
    // Everything first, so joints outside the LOD are not stale.
    for (uint32_t j = 0; j < count; ++j) {
        if (composed) {
            out[j] = rig.neutral[j];
        } else {
            ages_transform zero = {};
            zero.rot = dmath::quat_identity();
            out[j] = zero;
        }
    }
    const uint16_t* active = rig.lod_joint_indices + rig.lod_joint_first[inst.lod];
    for (uint32_t i = 0; i < rig.lod_joint_counts[inst.lod]; ++i) {
        const uint32_t j = active[i];
        ages_transform delta;
        ages_facerig_epic_joint_delta(&rig.basis, inst.attrs + uint64_t(j) * AGES_FACERIG_JOINT_ATTRS, &delta);
        if (composed) ages_facerig_epic_compose(&rig.neutral[j], &delta, &out[j]);
        else out[j] = delta;
    }
}

ages_result evaluate_one(ages_plugin_ctx* ctx, const ages_facerig_frame& frame, uint32_t item)
{
    Instance* inst = ctx->instance(frame.instances[item]);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Rig* rig = ctx->find_rig(inst->rig);
    if (!rig || !inst->inputs) return AGES_ERR_NOT_FOUND;
    const ages_facerig_epic_rig& v = rig->view;
    ages_result result = AGES_OK;

    const uint32_t input_flags = frame.flags & (AGES_FACERIG_FRAME_INPUT_GUI | AGES_FACERIG_FRAME_INPUT_RAW);
    if (input_flags && frame.control_values && frame.control_offsets) {
        const bool gui = input_flags == AGES_FACERIG_FRAME_INPUT_GUI;
        const float* src = frame.control_values + frame.control_offsets[item];
        float* dst = gui ? inst->gui : inst->raw;
        const uint32_t n = gui ? v.gui_count : v.raw_count;
        for (uint32_t i = 0; i < n; ++i) {
            float value = src[i];
            if (!finite(value)) {
                value = 0.0f;
                result = AGES_ERR_INVALID_ARG;
            }
            dst[i] = value;
        }
        inst->source = gui ? kSourceGui : kSourceRaw;
    }
    if (inst->source == kSourceGui) {
        ages_facerig_epic_map_forward(v.gui_rows, v.gui_row_count, inst->gui, inst->raw, v.raw_count);
        apply_raw_defaults(*rig, inst->raw);
    }

    float* inputs = inst->inputs;
    memcpy(inputs, inst->raw, size_t(v.raw_count) * sizeof(float));
    for (uint32_t i = v.raw_count; i < v.input_count; ++i) inputs[i] = 0.0f;
    if (v.networks) ages_facerig_epic_networks(&v, inst->lod, inst->mask, inputs, inst->scratch);
    if (v.pose_drivers) ages_facerig_epic_pose_drivers(&v, inst->lod, inputs, inst->scratch);
    ages_facerig_epic_correctives(&v, inputs);

    if (frame.joints && frame.joint_offsets && v.joint_count) {
        const uint64_t attr_count = uint64_t(v.joint_count) * AGES_FACERIG_JOINT_ATTRS;
        memset(inst->attrs, 0, size_t(attr_count) * sizeof(float));
        ages_facerig_epic_joints(&v, inst->lod, inputs, inst->attrs);
        if (v.twist_swing) ages_facerig_epic_twist_swing(&v, inst->lod, inputs, inst->attrs);
        write_joints(*rig, *inst, (frame.flags & AGES_FACERIG_FRAME_OUTPUT_COMPOSED) != 0,
                     frame.joints + frame.joint_offsets[item]);
    }
    if (frame.blend_weights && frame.blend_offsets && v.blend_shape_count)
        ages_facerig_epic_blend_shapes(&v, inst->lod, inputs, frame.blend_weights + frame.blend_offsets[item]);
    if (frame.map_weights && frame.map_offsets && v.anim_map_count)
        ages_facerig_epic_anim_maps(&v, inst->lod, inputs, frame.map_weights + frame.map_offsets[item]);
    return result;
}

}  // namespace

void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_facerig_frame* frame, uint32_t begin, uint32_t end,
                              uint32_t)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_FACERIG_FRAME_VERSION ||
        !frame->instances)
        return;
    if (end > frame->instance_count) end = frame->instance_count;
    const uint32_t both = AGES_FACERIG_FRAME_INPUT_GUI | AGES_FACERIG_FRAME_INPUT_RAW;
    const bool bad_flags = (frame->flags & both) == both;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_result res = bad_flags ? AGES_ERR_INVALID_ARG : evaluate_one(ctx, *frame, i);
        if (frame->results) frame->results[i] = res;
    }
}

}  // namespace facerig
}  // namespace ages
