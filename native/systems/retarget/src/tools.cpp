// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Editor and offline entry points: rig auto-creation, chain auto-mapping, retarget pose alignment and
// clip baking.
#include <string.h>

#include "ages/animcore/clip.hpp"
#include "epic/retarget/chain_mapping.hpp"
#include "epic/tools/characterizer.hpp"
#include "epic/tools/pose_generator.hpp"
#include "src/context.hpp"
#include "src/rig_asset.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {

namespace {

constexpr uint32_t kMaxBakeFrames = 1u << 18;
constexpr uint32_t kMaxBakeJobs = 8;

// Ops whose output depends on earlier frames; a bake with one runs in order.
bool keeps_history(const rt::RetargetDef& def)
{
    for (uint32_t i = 0; i < def.op_count; ++i) {
        const rt::OpDef& op = def.ops[i];
        if (op.kind == AGES_RETARGET_OP_SPEED_PLANTING || op.kind == AGES_RETARGET_OP_FLOOR_CONSTRAINT ||
            op.kind == AGES_RETARGET_OP_FILTER_BONE)
            return true;
        if (op.kind == AGES_RETARGET_OP_RUN_IK && op.ik_rig)
            for (uint32_t s = 0; s < op.ik_rig->solver_count; ++s)
                if (op.ik_rig->solvers[s].kind == AGES_IK_SOLVER_LIMB) return true;
    }
    return false;
}

// A curve remap op decides which curves the retargeted clip has. Without one, the
// source clip's curves are kept as they are.
bool remaps_curves(const rt::RetargetDef& def, uint32_t* pair_count)
{
    bool found = false;
    *pair_count = 0;
    for (uint32_t i = 0; i < def.op_count; ++i) {
        const rt::OpDef& op = def.ops[i];
        if (op.kind != AGES_RETARGET_OP_CURVE_REMAP || !op.enabled) continue;
        found = true;
        *pair_count += op.item_count;
    }
    return found;
}

// What one job owns: its processor and one frame's source pose and curves.
struct BakeWorker {
    rt::Processor processor;
    Array<ages_transform> local, model;
    Array<float> values;
    Array<ages_curve_value> source_curves, target_curves;
};

struct BakeJob {
    const anim::ClipView* clip;
    const anim::SkeletonView* source;
    BakeWorker* workers;
    ages_transform* out;  // [frames * target bones], LOCAL
    uint32_t frames, target_bones, jobs;
    float rate;
    bool remap;                 // curves come from the retargeter, not the source clip
    uint32_t curve_stride;      // room for one frame's curves in `curves`
    float* curves;              // [frames * curve_stride]
    uint32_t* curve_names;      // [curve_stride], written with frame 0
    uint32_t* curve_count;      // written with frame 0; every frame has the same curves
};

void bake_frames(const BakeJob& job, uint32_t index)
{
    BakeWorker& w = job.workers[index];
    const anim::ClipView& clip = *job.clip;
    const uint32_t first = uint32_t(uint64_t(job.frames) * index / job.jobs);
    const uint32_t end = uint32_t(uint64_t(job.frames) * (index + 1) / job.jobs);
    for (uint32_t f = first; f < end; ++f) {
        const float t = anim::minf(float(f) / job.rate, clip.duration);
        clip.sample(t, false, w.local.data(), w.values.data());
        for (uint32_t c = 0; c < clip.curve_count; ++c)
            w.source_curves[c] = ages_curve_value{clip.curve_name_ids[c], w.values[c]};
        if (clip.root_motion_mode == AGES_ROOT_MOTION_EXTRACT && clip.root_motion_bone >= 0) {
            // The retargeter sees the motion that was taken out of the pose.
            ages_transform& root = w.local[clip.root_motion_bone];
            root = (clip.root_at(t) * Transform::from(root)).to_ages();
        }
        for (uint32_t b = 0; b < job.source->bone_count; ++b) {
            const int32_t p = job.source->parents[b];
            w.model[b] = p < 0 ? w.local[b] : (Transform::from(w.local[b]) * Transform::from(w.model[p])).to_ages();
        }
        rt::FrameIn in = {};
        in.dt = 1.0f / job.rate;
        in.reset = f == first;
        in.out_local = true;
        in.source_pose = w.model.data();
        in.target_pose = job.out + size_t(f) * job.target_bones;
        // Ops such as speed planting read the source curves, remapped or not.
        in.source_curves = w.source_curves.data();
        in.source_curve_count = clip.curve_count;
        if (job.remap) {
            in.target_curves = w.target_curves.data();
            in.target_curve_capacity = w.target_curves.size();
        }
        const uint32_t written = w.processor.run(in);

        const uint32_t count = job.remap ? written : clip.curve_count;
        const ages_curve_value* result = job.remap ? w.target_curves.data() : w.source_curves.data();
        if (f == 0) *job.curve_count = count;
        for (uint32_t c = 0; c < count && c < job.curve_stride; ++c) {
            if (f == 0) job.curve_names[c] = result[c].name_id;
            job.curves[size_t(f) * job.curve_stride + c] = result[c].value;
        }
    }
}

void AGES_CALL bake_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    const BakeJob& job = *static_cast<const BakeJob*>(user);
    for (uint32_t i = begin; i < end && i < job.jobs; ++i) bake_frames(job, i);
}

}  // namespace

extern "C" {

ages_result AGES_CALL api_rig_auto_create(ages_plugin_ctx* ctx, ages_asset_id skeleton, ages_rig_auto_result* result,
                                           const ages_writer* rig_out)
{
    if (!ctx || !result || result->size < sizeof *result || !rig_out || !rig_out->write) return AGES_ERR_INVALID_ARG;
    if (result->version != AGES_RIG_AUTO_RESULT_VERSION) return AGES_ERR_VERSION;
    anim::SkeletonView view;
    if (!ctx->registry.skeleton(skeleton, &view)) return AGES_ERR_NOT_FOUND;
    AutoRig rig;
    const ages_result made = auto_rig(ctx->host, view, ctx->space, &rig);
    if (made < 0) return made;

    result->template_index = rig.template_index;
    result->score = rig.score;
    result->missing_bone_count = rig.missing_bone_count;
    result->chain_count = rig.template_index < 0 ? 0 : rig.desc.chain_count;
    result->goal_count = rig.template_index < 0 ? 0 : rig.desc.goal_count;
    result->_pad0 = 0;
    memset(result->template_name, 0, sizeof result->template_name);
    if (rig.template_index < 0) return AGES_ERR_UNSUPPORTED;
    const char* id = kSkeletonTemplates[rig.template_index].id;
    for (uint32_t i = 0; i + 1 < sizeof result->template_name && id[i]; ++i) result->template_name[i] = id[i];
    return rig_cook_blob(ctx->host, view, rig.desc, rig_out);
}

ages_result AGES_CALL api_chain_auto_map(ages_plugin_ctx* ctx, ages_asset_id source_rig, ages_asset_id target_rig,
                                         int32_t mode, ages_chain_pair* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out) || mode < AGES_CHAIN_MAP_EXACT || mode > AGES_CHAIN_MAP_FUZZY)
        return AGES_ERR_INVALID_ARG;
    const RigRuntime* source = find_rig(*ctx, source_rig);
    const RigRuntime* target = find_rig(*ctx, target_rig);
    if (!source || !target) return AGES_ERR_NOT_FOUND;
    const uint32_t count = target->asset.def.chain_count;
    *out_count = count;
    if (count > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    auto_map_chains(source->asset.chain_names, source->asset.def.chain_count, target->asset.chain_names, count, mode,
                    out);
    return AGES_OK;
}

ages_result AGES_CALL api_pose_auto_align(ages_plugin_ctx* ctx, ages_asset_id retargeter, int32_t side,
                                          int32_t method, uint32_t flags, ages_quat* out_rotation_offsets,
                                          uint32_t bone_count, ages_vec3* out_root_offset)
{
    if (!ctx || !out_rotation_offsets || !out_root_offset || (side != AGES_RT_SOURCE && side != AGES_RT_TARGET) ||
        method < AGES_ALIGN_CHAIN_TO_CHAIN || method > AGES_ALIGN_GLOBAL_AXES ||
        (flags & ~AGES_ALIGN_SNAP_TO_GROUND))
        return AGES_ERR_INVALID_ARG;
    if (method == AGES_ALIGN_MESH_TO_MESH) return AGES_ERR_UNSUPPORTED;
    const RetargeterRuntime* r = find_retargeter(*ctx, retargeter);
    if (!r) return AGES_ERR_NOT_FOUND;
    const uint32_t bones = r->asset.def.side[side].rig->skeleton.bone_count;
    if (bone_count < bones) return AGES_ERR_BUFFER_TOO_SMALL;
    return generate_retarget_pose(ctx->host, ctx->space, r->asset.def, side, method, flags, out_rotation_offsets,
                                  out_root_offset);
}

ages_result AGES_CALL api_bake_clip(ages_plugin_ctx* ctx, const ages_retarget_bake_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(ages_retarget_bake_desc) ||
        !anim::finitef(desc->sample_rate) || desc->sample_rate < 0.0f)
        return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_RETARGET_BAKE_DESC_VERSION) return AGES_ERR_VERSION;
    const RetargeterRuntime* r = find_retargeter(*ctx, desc->retargeter);
    anim::ClipView clip;
    anim::SkeletonView target;
    if (!r || !ctx->registry.clip(desc->source_clip, &clip) ||
        !ctx->registry.skeleton(desc->target_skeleton, &target))
        return AGES_ERR_NOT_FOUND;
    const rt::RetargetDef& def = r->asset.def;
    const anim::SkeletonView& source = def.side[AGES_RT_SOURCE].rig->skeleton;
    if (clip.skeleton_hash != source.content_hash || clip.track_count != source.bone_count ||
        target.content_hash != def.side[AGES_RT_TARGET].rig->skeleton.content_hash)
        return AGES_ERR_INVALID_ARG;
    if (clip.additive()) return AGES_ERR_UNSUPPORTED;  // deltas are not poses

    const float rate = desc->sample_rate > 0.0f ? desc->sample_rate : clip.sample_rate;
    const float wanted = clip.duration * rate + 0.5f;
    if (!anim::finitef(rate) || rate <= 0.0f || !anim::finitef(wanted) || wanted >= float(kMaxBakeFrames))
        return AGES_ERR_INVALID_ARG;

    const Host host = ctx->host;
    const ages_host_api* api = host.api();
    BakeJob job = {&clip,   &source, nullptr, nullptr, uint32_t(wanted) + 1, target.bone_count, 1,       rate,
                   false,   0,       nullptr, nullptr, nullptr};
    if (api->parallel_for && !keeps_history(def)) job.jobs = job.frames < kMaxBakeJobs ? job.frames : kMaxBakeJobs;

    Array<ages_transform> poses(host, AGES_MEM_TEMP);
    const uint64_t total = uint64_t(job.frames) * job.target_bones;
    if (total > (1u << 26) || !poses.resize(uint32_t(total))) return AGES_ERR_OUT_OF_MEMORY;
    job.out = poses.data();

    uint32_t pair_count = 0, curve_count = 0;
    job.remap = remaps_curves(def, &pair_count);
    job.curve_stride = clip.curve_count;
    if (job.remap) {
        const uint64_t most = uint64_t(clip.curve_count) + pair_count;
        job.curve_stride = most < AGES_ANIM_MAX_CURVES ? uint32_t(most) : AGES_ANIM_MAX_CURVES;
    }
    Array<float> curves(host, AGES_MEM_TEMP);
    Array<uint32_t> curve_names(host, AGES_MEM_TEMP);
    const uint64_t curve_total = uint64_t(job.frames) * job.curve_stride;
    if (curve_total > (1u << 26) || !curves.resize(uint32_t(curve_total)) || !curve_names.resize(job.curve_stride))
        return AGES_ERR_OUT_OF_MEMORY;
    job.curves = curves.data();
    job.curve_names = curve_names.data();
    job.curve_count = &curve_count;

    // Everything that allocates happens here, before any job starts.
    BakeWorker workers[kMaxBakeJobs];
    for (uint32_t i = 0; i < job.jobs; ++i) {
        workers[i].local.init(host, AGES_MEM_TEMP);
        workers[i].model.init(host, AGES_MEM_TEMP);
        workers[i].values.init(host, AGES_MEM_TEMP);
        workers[i].source_curves.init(host, AGES_MEM_TEMP);
        workers[i].target_curves.init(host, AGES_MEM_TEMP);
        if (!workers[i].local.resize(source.bone_count) || !workers[i].model.resize(source.bone_count) ||
            !workers[i].values.resize(clip.curve_count) || !workers[i].source_curves.resize(clip.curve_count) ||
            !workers[i].target_curves.resize(job.remap ? job.curve_stride : 0) ||
            !workers[i].processor.init(host, ctx->space, def))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    job.workers = workers;
    if (job.jobs > 1)
        api->parallel_for(api->user, job.jobs, 1, bake_range, &job);
    else
        bake_frames(job, 0);

    // More curves than a clip holds.
    if (curve_count > job.curve_stride) return AGES_ERR_UNSUPPORTED;
    // Close the gaps left by curves the remap wrote onto the same name.
    if (curve_count < job.curve_stride)
        for (uint32_t f = 1; f < job.frames; ++f)
            memmove(curves.data() + size_t(f) * curve_count, curves.data() + size_t(f) * job.curve_stride,
                    curve_count * sizeof(float));

    ages_clip_desc cooked = {};
    cooked.size = sizeof cooked;
    cooked.version = AGES_CLIP_DESC_VERSION;
    cooked.frame_count = job.frames;
    cooked.track_count = job.target_bones;
    cooked.sample_rate = rate;
    cooked.flags = clip.flags;
    cooked.frames = poses.data();
    if (curve_count) {
        cooked.curve_count = curve_count;
        cooked.curve_name_ids = curve_names.data();
        cooked.curve_values = curves.data();
    }
    cooked.event_count = clip.event_count;
    cooked.events = clip.events;
    cooked.root_motion_bone = desc->root_motion_bone;
    cooked.root_motion_mode = desc->root_motion_mode;
    cooked.compression = desc->compression;
    cooked.max_error = desc->max_error;
    cooked.shell_distance = desc->shell_distance;
    return anim::clip_encode(host, target, cooked, out);
}

}  // extern "C"

}  // namespace retarget
}  // namespace ages
