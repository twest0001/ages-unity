// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/IKRetargetProcessor.cpp, IKRetargetOps.cpp,
//           RetargetOps/ScaleSourceOp.cpp, RetargetOps/RetargetPoseOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: no virtual dispatch or containers; ops live in a flat array; the pose
// and scale ops are pre-passes here; the pivot of a scaled retarget pose is
// taken from the retarget pose itself; invalid input poses yield the retarget pose.

#include "epic/retarget/processor.hpp"

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

constexpr float kSmall = 1.0e-4f;  // unitless
constexpr uint32_t kNoOverride = 2;

template <class T>
const T* settings_of(const OpDef& op)
{
    return static_cast<const T*>(op.settings);
}

void compose(const anim::SkeletonView& skeleton, const Transform* local, Transform* global)
{
    for (uint32_t b = 0; b < skeleton.bone_count; ++b) {
        const int32_t p = skeleton.parents[b];
        global[b] = p < 0 ? local[b] : local[b] * global[p];
    }
}

bool finite_transform(const ages_transform& t)
{
    return finite_vec(t.pos) && finite_quat(t.rot) && finite_vec(t.scale);
}

// The point the source skeleton is scaled about.
ages_vec3 scale_pivot(const Space& space, const ages_rt_scale_source_settings& m, const Transform* pose)
{
    if (m.pivot != AGES_RT_PIVOT_BONE) return ages_vec3{};
    const ages_vec3 pivot = pose[m.pivot_bone].t;
    return m.project_pivot_to_floor ? space.horizontal(pivot) : pivot;
}

void scale_about(Transform* pose, uint32_t count, ages_vec3 pivot, float factor)
{
    for (uint32_t b = 0; b < count; ++b) pose[b].t = pivot + (pose[b].t - pivot) * factor;
}

}  // namespace

const OpType* op_type(int32_t kind)
{
    switch (kind) {
    case AGES_RETARGET_OP_PELVIS_MOTION: return &kPelvisMotionOp;
    case AGES_RETARGET_OP_FK_CHAINS: return &kFkChainsOp;
    case AGES_RETARGET_OP_IK_CHAINS: return &kIkChainsOp;
    case AGES_RETARGET_OP_RUN_IK: return &kRunIkOp;
    case AGES_RETARGET_OP_ROOT_MOTION: return &kRootMotionOp;
    case AGES_RETARGET_OP_COPY_BASE_POSE: return &kCopyBasePoseOp;
    case AGES_RETARGET_OP_CURVE_REMAP: return &kCurveRemapOp;
    case AGES_RETARGET_OP_PIN_BONE: return &kPinBoneOp;
    case AGES_RETARGET_OP_SPEED_PLANTING: return &kSpeedPlantingOp;
    case AGES_RETARGET_OP_STRIDE_WARPING: return &kStrideWarpingOp;
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT: return &kFloorConstraintOp;
    case AGES_RETARGET_OP_BLEND_TO_SOURCE: return &kBlendToSourceOp;
    case AGES_RETARGET_OP_OFFSET_GOALS: return &kOffsetGoalsOp;
    case AGES_RETARGET_OP_SCALE_GOALS: return &kScaleGoalsOp;
    case AGES_RETARGET_OP_STRETCH_CHAIN: return &kStretchChainOp;
    case AGES_RETARGET_OP_ALIGN_POLE: return &kAlignPoleOp;
    case AGES_RETARGET_OP_ADDITIVE_POSE: return &kAdditivePoseOp;
    case AGES_RETARGET_OP_FILTER_BONE: return &kFilterBoneOp;
    default: return nullptr;
    }
}

void set_global_and_children(const anim::SkeletonView& skeleton, Transform* global, uint8_t* mark, int32_t bone,
                             const Transform& value)
{
    const Transform previous = global[bone];
    global[bone] = value;
    for (uint32_t b = 0; b < skeleton.bone_count; ++b) mark[b] = 0;
    mark[bone] = 1;
    for (uint32_t b = uint32_t(bone) + 1; b < skeleton.bone_count; ++b) {
        const int32_t p = skeleton.parents[b];
        if (p < 0 || !mark[p]) continue;
        mark[b] = 1;
        global[b] = global[b].relative_to(previous) * value;
        global[b].q = anim::quat_normalize(global[b].q);
    }
}

Transform chain_at_param(const float* params, const Transform* transforms, uint32_t count, float param)
{
    if (count == 1 || param < kSmall) return transforms[0];
    if (param > 1.0f - kSmall) return transforms[count - 1];
    for (uint32_t i = 1; i < count; ++i) {
        if (params[i] <= param) continue;
        const float t = (param - params[i - 1]) / (params[i] - params[i - 1]);
        const Transform& a = transforms[i - 1];
        const Transform& b = transforms[i];
        return Transform(anim::quat_nlerp(a.q, b.q, t), dmath::lerp(a.t, b.t, t), dmath::lerp(a.s, b.s, t));
    }
    return transforms[count - 1];
}

uint32_t chain_closest_to_param(const float* params, uint32_t count, float param)
{
    uint32_t closest = 0;
    float distance = anim::absf(params[0] - param);
    for (uint32_t i = 1; i < count; ++i) {
        const float d = anim::absf(params[i] - param);
        if (d < distance) {
            distance = d;
            closest = i;
        }
    }
    return closest;
}

float chain_length(const Transform* transforms, uint32_t count)
{
    float length = 0.0f;
    for (uint32_t i = 1; i < count; ++i) length += dmath::distance(transforms[i - 1].t, transforms[i].t);
    return length;
}

bool ChainSet::build(Host host, const rig::RigDef& rig, const Transform* ref_global_pose,
                     const Transform* ref_local_pose)
{
    chains.init(host, AGES_MEM_STATE);
    bones.init(host, AGES_MEM_STATE);
    ref_global.init(host, AGES_MEM_STATE);
    ref_local.init(host, AGES_MEM_STATE);
    global.init(host, AGES_MEM_STATE);
    local.init(host, AGES_MEM_STATE);
    params.init(host, AGES_MEM_STATE);
    if (!chains.resize(rig.chain_count)) return false;

    const int32_t* parents = rig.skeleton.parents;
    uint32_t total = 0;
    for (uint32_t c = 0; c < rig.chain_count; ++c) {
        uint32_t count = 1;
        for (int32_t b = rig.chains[c].end; b != rig.chains[c].start && b >= 0; b = parents[b]) ++count;
        ResolvedChain& chain = chains[c];
        chain.first = total;
        chain.count = count;
        total += count;
    }
    if (!bones.resize(total) || !ref_global.resize(total) || !ref_local.resize(total) || !global.resize(total) ||
        !local.resize(total) || !params.resize(total))
        return false;

    for (uint32_t c = 0; c < rig.chain_count; ++c) {
        ResolvedChain& chain = chains[c];
        int32_t bone = rig.chains[c].end;
        for (uint32_t i = chain.count; i-- > 0; bone = parents[bone]) bones[chain.first + i] = bone;
        chain.parent = parents[bones[chain.first]];
        chain.parent_initial = chain.parent < 0 ? Transform() : ref_global_pose[chain.parent];
        float length = 0.0f;
        for (uint32_t i = 0; i < chain.count; ++i) {
            const uint32_t k = chain.first + i;
            ref_global[k] = global[k] = ref_global_pose[bones[k]];
            ref_local[k] = local[k] = ref_local_pose[bones[k]];
            if (i > 0) length += dmath::distance(ref_global[k].t, ref_global[k - 1].t);
            params[k] = length;
        }
        chain.length = length;
        const float divisor = anim::maxf(length, kSmall);
        for (uint32_t i = 0; i < chain.count; ++i)
            params[chain.first + i] = chain.count == 1 ? 1.0f : params[chain.first + i] / divisor;
    }
    return true;
}

bool Processor::op_enabled(uint32_t index) const
{
    const uint8_t o = enabled_override_[index];
    return o == kNoOverride ? def_.ops[index].enabled != 0 : o != 0;
}

float Processor::source_scale() const
{
    if (scale_op_ < 0 || !op_enabled(uint32_t(scale_op_))) return 1.0f;
    return source_scale_override_ > 0.0f
               ? source_scale_override_
               : settings_of<ages_rt_scale_source_settings>(def_.ops[scale_op_])->scale;
}

void Processor::apply_source_scale(Transform* pose) const
{
    const float factor = source_scale();
    if (anim::absf(factor - 1.0f) <= kSmall) return;
    const ages_vec3 pivot =
        scale_pivot(context_.space, *settings_of<ages_rt_scale_source_settings>(def_.ops[scale_op_]), pose);
    scale_about(pose, context_.source.bone_count(), pivot, factor);
}

bool Processor::init(Host host, const Space& space, const RetargetDef& def)
{
    reset();
    host_ = host;
    def_ = def;
    context_.space = space;
    context_.def = &def_;
    alpha_override_.init(host, AGES_MEM_STATE);
    enabled_override_.init(host, AGES_MEM_STATE);
    ops_.init(host, AGES_MEM_STATE);
    source_work_.init(host, AGES_MEM_STATE);
    target_work_.init(host, AGES_MEM_STATE);
    context_.retargeted.init(host, AGES_MEM_STATE);
    context_.mark.init(host, AGES_MEM_STATE);
    if (!alpha_override_.resize(def.op_count) || !enabled_override_.resize(def.op_count)) return false;
    scale_op_ = -1;
    for (uint32_t i = 0; i < def.op_count; ++i) {
        alpha_override_[i] = -1.0f;
        enabled_override_[i] = kNoOverride;
        if (scale_op_ < 0 && def.ops[i].kind == AGES_RETARGET_OP_SCALE_SOURCE) scale_op_ = int32_t(i);
    }
    source_scale_override_ = 0.0f;
    return build();
}

void Processor::release_ops()
{
    for (uint32_t i = 0; i < ops_.size(); ++i) {
        Op& op = ops_[i];
        if (op.type && op.type->destroy && op.data) op.type->destroy(host_, op.data);
        op = Op();
    }
    ops_.clear();
    ready_ = false;
}

void Processor::reset()
{
    release_ops();
    ops_.reset();
    source_work_.reset();
    target_work_.reset();
    alpha_override_.reset();
    enabled_override_.reset();
}

bool Processor::build_side(int32_t which)
{
    const SideDef& def = def_.side[which];
    Side& side = which == AGES_RT_SOURCE ? context_.source : context_.target;
    side.rig = def.rig;
    const anim::SkeletonView& skeleton = def.rig->skeleton;
    const uint32_t bones = skeleton.bone_count;
    side.ref_local.init(host_, AGES_MEM_STATE);
    side.ref_global.init(host_, AGES_MEM_STATE);
    if (!side.ref_local.resize(bones) || !side.ref_global.resize(bones)) return false;
    for (uint32_t b = 0; b < bones; ++b) side.ref_local[b] = Transform::from(skeleton.ref_local[b]);
    compose(skeleton, side.ref_local.data(), side.ref_global.data());

    // The pelvis motion op names the pelvis; the rig's retarget root is the fallback.
    side.pelvis = def.rig->retarget_root;
    int32_t pose_index = int32_t(def.current_pose);
    bool pose_op_seen = false, pelvis_seen = false;
    for (uint32_t i = 0; i < def_.op_count; ++i) {
        const OpDef& op = def_.ops[i];
        if (op.kind == AGES_RETARGET_OP_PELVIS_MOTION && !pelvis_seen) {
            pelvis_seen = true;
            const auto* m = settings_of<ages_rt_pelvis_motion_settings>(op);
            const int32_t named = which == AGES_RT_SOURCE ? m->source_pelvis : m->target_pelvis;
            if (named >= 0) side.pelvis = named;
        } else if (op.kind == AGES_RETARGET_OP_RETARGET_POSE && !pose_op_seen && op_enabled(i)) {
            pose_op_seen = true;
            if (op.extra[which] >= 0) pose_index = op.extra[which];
        }
    }

    if (uint32_t(pose_index) < def.pose_count) {
        const PoseDef& pose = def.poses[pose_index];
        if (side.pelvis >= 0) {
            Transform moved = side.ref_global[side.pelvis];
            moved.t = moved.t + pose.root_offset;
            const int32_t parent = skeleton.parents[side.pelvis];
            side.ref_local[side.pelvis] = parent < 0 ? moved : moved.relative_to(side.ref_global[parent]);
        }
        for (uint32_t b = 0; b < bones; ++b)
            side.ref_local[b].q = anim::quat_normalize(side.ref_local[b].q * pose.offsets[b]);
        compose(skeleton, side.ref_local.data(), side.ref_global.data());
    }

    if (which == AGES_RT_SOURCE && anim::absf(source_scale() - 1.0f) > kSmall) {
        apply_source_scale(side.ref_global.data());
        for (uint32_t b = 0; b < bones; ++b) {
            const int32_t p = skeleton.parents[b];
            side.ref_local[b] = p < 0 ? side.ref_global[b] : side.ref_global[b].relative_to(side.ref_global[p]);
        }
    }
    return side.chains.build(host_, *def.rig, side.ref_global.data(), side.ref_local.data());
}

bool Processor::build()
{
    release_ops();
    context_.source.rig = def_.side[AGES_RT_SOURCE].rig;  // apply_source_scale needs the bone count
    if (!build_side(AGES_RT_SOURCE) || !build_side(AGES_RT_TARGET)) return false;
    const uint32_t source_bones = context_.source.bone_count();
    const uint32_t target_bones = context_.target.bone_count();
    if (!source_work_.resize(source_bones) || !target_work_.resize(target_bones) ||
        !context_.retargeted.resize(target_bones) || !context_.mark.resize(target_bones) ||
        !ops_.resize(def_.op_count))
        return false;
    context_.pelvis = PelvisInfo();
    context_.has_pelvis = false;
    for (uint32_t b = 0; b < target_bones; ++b) context_.retargeted[b] = 0;

    for (uint32_t i = 0; i < def_.op_count; ++i) {
        const OpDef& def = def_.ops[i];
        Op& op = ops_[i];
        op = Op();
        op.type = op_type(def.kind);
        if (!op.type) continue;
        const IkTarget* parent = nullptr;
        if (def.parent >= 0) {
            const Op& p = ops_[def.parent];
            if (!p.ready || !p.type->ik_target) continue;
            parent = p.type->ik_target(p.data);
        }
        op.ready = !op.type->create || op.type->create(host_, context_, def, parent, &op.data);
        if (op.ready && op.type->collect) op.type->collect(context_, op.data, context_.retargeted.data());
    }
    for (uint32_t i = 0; i < def_.op_count; ++i) {
        Op& op = ops_[i];
        if (op.ready && op.type->post_init) op.ready = op.type->post_init(context_, op.data);
    }
    ready_ = true;
    return true;
}

ages_result Processor::set_op_enabled(uint32_t op, bool enabled)
{
    if (op >= def_.op_count) return AGES_ERR_NOT_FOUND;
    const uint8_t value = enabled ? 1 : 0;
    if (enabled_override_[op] == value) return AGES_OK;
    enabled_override_[op] = value;
    const int32_t kind = def_.ops[op].kind;
    if ((kind == AGES_RETARGET_OP_RETARGET_POSE || kind == AGES_RETARGET_OP_SCALE_SOURCE) && !build())
        return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result Processor::set_op_alpha(uint32_t op, float alpha)
{
    if (op >= def_.op_count) return AGES_ERR_NOT_FOUND;
    if (!anim::finitef(alpha)) return AGES_ERR_INVALID_ARG;
    const OpType* type = op_type(def_.ops[op].kind);
    if (!type || !type->alpha || !type->alpha(def_.ops[op])) return AGES_ERR_UNSUPPORTED;
    alpha_override_[op] = anim::saturate(alpha);
    return AGES_OK;
}

ages_result Processor::set_source_scale(float scale)
{
    if (scale_op_ < 0) return AGES_ERR_UNSUPPORTED;
    if (!(scale > 0.0f) || !anim::finitef(scale)) return AGES_ERR_INVALID_ARG;
    if (scale == source_scale_override_) return AGES_OK;
    source_scale_override_ = scale;
    return build() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void Processor::run_op(uint32_t index)
{
    Op& op = ops_[index];
    if (!op.type->run) return;
    float alpha = alpha_override_[index];
    if (alpha < 0.0f) {
        const float* own = op.type->alpha ? op.type->alpha(def_.ops[index]) : nullptr;
        alpha = own ? *own : 1.0f;
    }
    op.type->run(context_, op.data, alpha);
}

uint32_t Processor::run(const FrameIn& frame)
{
    if (!ready_) return 0;
    const uint32_t source_bones = context_.source.bone_count();
    const uint32_t target_bones = context_.target.bone_count();
    bool valid = true;
    for (uint32_t b = 0; b < source_bones; ++b) {
        valid = valid && finite_transform(frame.source_pose[b]);
        source_work_[b] = Transform::from(frame.source_pose[b]);
    }
    for (uint32_t b = 0; b < target_bones; ++b) target_work_[b] = context_.target.ref_global[b];

    context_.source_pose = source_work_.data();
    context_.out = target_work_.data();
    context_.dt = anim::finitef(frame.dt) && frame.dt > 0.0f ? frame.dt : 0.0f;
    context_.source_curves = frame.source_curves;
    context_.source_curve_count = frame.source_curves ? frame.source_curve_count : 0;
    context_.target_curves = frame.target_curves;
    context_.target_curve_capacity = frame.target_curves ? frame.target_curve_capacity : 0;
    context_.target_curve_count = 0;
    context_.base_pose = frame.base_pose;
    context_.pelvis.translation_delta = ages_vec3{};

    if (valid) {
        apply_source_scale(source_work_.data());
        for (uint32_t i = 0; i < def_.op_count; ++i) {
            const OpDef& def = def_.ops[i];
            Op& op = ops_[i];
            op.active = op.ready && op_enabled(i) && (def.lod_threshold == 0 || frame.lod < def.lod_threshold) &&
                        (def.parent < 0 || ops_[def.parent].active);
            if (op.type && op.type->reset && op.data && (frame.reset || (op.active && !op.was_running)))
                op.type->reset(op.data);
            op.was_running = op.active;
        }
        for (uint32_t i = 0; i < def_.op_count; ++i) {
            Op& op = ops_[i];
            if (!op.active || def_.ops[i].parent >= 0) continue;
            if (!op.type->ik_target) {
                run_op(i);
                continue;
            }
            if (op.type->before_children) op.type->before_children(context_, op.data);
            for (uint32_t c = i + 1; c < def_.op_count; ++c)
                if (def_.ops[c].parent == int32_t(i) && ops_[c].active) run_op(c);
            run_op(i);
            for (uint32_t c = i + 1; c < def_.op_count; ++c) {
                Op& child = ops_[c];
                if (def_.ops[c].parent != int32_t(i) || !child.active || !child.type->after_parent) continue;
                const float* own = child.type->alpha ? child.type->alpha(def_.ops[c]) : nullptr;
                const float alpha = alpha_override_[c] >= 0.0f ? alpha_override_[c] : own ? *own : 1.0f;
                child.type->after_parent(context_, child.data, alpha);
            }
        }
    }

    const int32_t* parents = context_.target.parents();
    for (uint32_t b = 0; b < target_bones; ++b) {
        const Transform& t = target_work_[b];
        const int32_t p = parents[b];
        frame.target_pose[b] = (frame.out_local && p >= 0 ? t.relative_to(target_work_[p]) : t).to_ages();
    }
    return context_.target_curve_count;
}

bool Processor::save_state(BlobWriter& w) const
{
    if (!ready_) return false;
    w.put(def_.op_count);
    w.put(source_scale_override_);
    for (uint32_t i = 0; i < def_.op_count; ++i) {
        w.put(uint32_t(enabled_override_[i]));
        w.put(alpha_override_[i]);
        w.put(uint32_t(ops_[i].was_running ? 1 : 0));
    }
    for (uint32_t i = 0; i < def_.op_count; ++i) {
        const Op& op = ops_[i];
        if (op.type && op.type->save && op.data && !op.type->save(op.data, w)) return false;
    }
    return true;
}

ages_result Processor::load_state(BlobReader& r)
{
    uint32_t op_count = 0;
    float scale = 0.0f;
    if (r.get(&op_count) < 0 || r.get(&scale) < 0 || op_count != def_.op_count || !anim::finitef(scale) || scale < 0.0f)
        return AGES_ERR_CORRUPT_DATA;
    uint8_t running[AGES_RETARGET_MAX_OPS] = {};
    for (uint32_t i = 0; i < op_count; ++i) {
        uint32_t enabled = 0, was_running = 0;
        float alpha = 0.0f;
        if (r.get(&enabled) < 0 || r.get(&alpha) < 0 || r.get(&was_running) < 0 || enabled > kNoOverride ||
            was_running > 1 || !anim::finitef(alpha))
            return AGES_ERR_CORRUPT_DATA;
        enabled_override_[i] = uint8_t(enabled);
        alpha_override_[i] = alpha < 0.0f ? -1.0f : anim::saturate(alpha);
        running[i] = uint8_t(was_running);
    }
    source_scale_override_ = scale_op_ >= 0 ? scale : 0.0f;
    if (!build()) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < op_count; ++i) {
        Op& op = ops_[i];
        op.was_running = running[i] != 0;
        if (op.type && op.type->load && op.data) {
            const ages_result result = op.type->load(op.data, r);
            if (result < 0) return result;
        }
    }
    return AGES_OK;
}

}  // namespace rt
}  // namespace retarget
}  // namespace ages
