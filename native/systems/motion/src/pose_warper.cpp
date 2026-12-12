// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Orientation and stride warpers. The warps are ports in ../epic; this file
// checks the settings, owns the instances and runs the batch.
#include "pose_warper.hpp"

#include "mathx.hpp"
#include "settings.hpp"

namespace ages {
namespace motion {
namespace {

constexpr float kPi = dmath::kPi;

bool finite(float f) { return f - f == 0.0f; }
ages_vec3 finite_or_zero(ages_vec3 v)
{
    return finite(dmath::length_sq(v)) ? v : ages_vec3{0.0f, 0.0f, 0.0f};
}

// 0 takes the default; a negative value means zero.
float setting(float value, float fallback)
{
    if (!finite(value) || value == 0.0f) return fallback;
    return value < 0.0f ? 0.0f : value;
}

bool bone_ok(const posewarp::Settings& s, int32_t bone) { return bone >= 0 && uint32_t(bone) < s.bone_count; }

// Everything the evaluation indexes with.
bool settings_valid(const posewarp::Settings& s)
{
    if (!s.features || (s.features & ~(AGES_POSE_WARP_ORIENTATION | AGES_POSE_WARP_STRIDE))) return false;
    if (!bone_ok(s, s.root_bone)) return false;
    if (s.spine_count > posewarp::kMaxSpine || s.ik_foot_count > posewarp::kMaxIkFeet ||
        s.leg_count > posewarp::kMaxLegs)
        return false;
    for (uint32_t i = 0; i < s.spine_count; ++i)
        if (!bone_ok(s, s.spine[i]) || !finite(s.spine_weight[i])) return false;
    for (uint32_t i = 0; i < s.ik_foot_count; ++i)
        if (!bone_ok(s, s.ik_feet[i])) return false;
    if (s.ik_foot_root != -1 && !bone_ok(s, s.ik_foot_root)) return false;
    for (uint32_t i = 0; i < s.leg_count; ++i)
        if (!bone_ok(s, s.legs[i].ik_foot) || !bone_ok(s, s.legs[i].foot) || !bone_ok(s, s.legs[i].thigh))
            return false;
    if ((s.features & AGES_POSE_WARP_STRIDE) && s.leg_count && !bone_ok(s, s.pelvis)) return false;
    return s.scale_max >= s.scale_min;
}

ages_result read_desc(const ages_plugin_ctx& ctx, const ages_pose_warper_desc& d, const anim::SkeletonView& view,
                      posewarp::Settings* out)
{
    if (d.features & ~(AGES_POSE_WARP_ORIENTATION | AGES_POSE_WARP_STRIDE)) return AGES_ERR_UNSUPPORTED;
    if ((d.spine_count && !d.spine_bones) || (d.ik_foot_count && !d.ik_foot_bones) || (d.leg_count && !d.legs) ||
        d.spine_count > posewarp::kMaxSpine || d.ik_foot_count > posewarp::kMaxIkFeet ||
        d.leg_count > posewarp::kMaxLegs)
        return AGES_ERR_INVALID_ARG;
    ages_orientation_warp_settings o;
    ages_stride_warp_settings st;
    ages_result r = read_settings(ctx.space, d.orientation_settings, AGES_ORIENTATION_WARP_SETTINGS_VERSION, &o);
    if (r == AGES_OK) r = read_settings(ctx.space, d.stride_settings, AGES_STRIDE_WARP_SETTINGS_VERSION, &st);
    if (r != AGES_OK) return r;
    posewarp::Settings s = {};
    s.bone_count = view.bone_count;
    s.features = d.features;
    s.root_bone = d.root_bone;
    s.spine_count = d.spine_count;
    for (uint32_t i = 0; i < d.spine_count; ++i) s.spine[i] = d.spine_bones[i];
    s.ik_foot_count = d.ik_foot_count;
    for (uint32_t i = 0; i < d.ik_foot_count; ++i) s.ik_feet[i] = d.ik_foot_bones[i];
    s.leg_count = d.leg_count;
    for (uint32_t i = 0; i < d.leg_count; ++i) s.legs[i] = d.legs[i];
    s.pelvis = d.pelvis_bone;
    s.distributed_alpha = mathx::minf(setting(o.distributed_bone_orientation_alpha, 0.5f), 1.0f);
    s.rotation_interp_speed = setting(o.rotation_interp_speed, 10.0f);
    s.counter_interp_speed = setting(o.counter_compensate_interp_speed, 45.0f);
    s.max_correction = mathx::minf(setting(o.max_correction, kPi), kPi);
    s.max_compensate = setting(o.max_root_motion_delta_to_compensate, anim::Space::deg(45.0f));
    s.min_root_speed = setting(o.min_root_motion_speed, ctx.space.cm(10.0f));
    s.locomotion_threshold = setting(o.locomotion_angle_delta_threshold, 0.5f * kPi);
    s.orientation_flags = o.flags ? o.flags : AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION;
    s.scale_min = finite(st.stride_scale_min) && st.stride_scale_min > 0.0f ? st.stride_scale_min : 0.0f;
    s.scale_max = setting(st.stride_scale_max, 10.0f);
    s.stride_flags = st.flags ? st.flags
                                    : AGES_STRIDE_ORIENT_TO_FLOOR | AGES_STRIDE_COMPENSATE_IK_BY_THIGH |
                                          AGES_STRIDE_CLAMP_IK_BY_FK | AGES_STRIDE_DISABLE_NO_ROOT_MOTION;
    s.ik_foot_root = -1;
    if (!settings_valid(s)) return AGES_ERR_INVALID_ARG;
    // An IK foot root is the bone under the root that every IK foot hangs off.
    if (s.ik_foot_count) {
        const int32_t parent = view.parents[s.ik_feet[0]];
        bool shared = parent >= 0 && parent != s.root_bone && view.parents[parent] == s.root_bone;
        for (uint32_t i = 1; i < s.ik_foot_count; ++i) shared = shared && view.parents[s.ik_feet[i]] == parent;
        if (shared) s.ik_foot_root = parent;
    }
    posewarp::spine_weights(view.parents, s);
    *out = s;
    return AGES_OK;
}

ages_result bind(ages_plugin_ctx& ctx, PoseWarper& w, ages_asset_id skeleton)
{
    if (!ctx.registry.skeleton(skeleton, &w.view)) return AGES_ERR_NOT_FOUND;
    w.skeleton = skeleton;
    ctx.registry.add_ref(skeleton);
    w.holds_skeleton = true;
    if (!ctx.scratch.reserve_bytes(uint64_t(w.view.bone_count) * sizeof(ages_transform) + 32))
        return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

}  // namespace

void PoseWarper::release(ages_plugin_ctx& ctx)
{
    if (holds_skeleton) ctx.registry.release(skeleton);
    holds_skeleton = false;
}

ages_result AGES_CALL pose_warper_create(ages_plugin_ctx* ctx, const ages_pose_warper_desc* desc,
                                         ages_pose_warper* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || desc->version != AGES_POSE_WARPER_DESC_VERSION) return AGES_ERR_VERSION;
    PoseWarper* w = ctx->host.create<PoseWarper>();
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->user_data = desc->user_data;
    ages_result r = bind(*ctx, *w, desc->skeleton);
    if (r == AGES_OK) r = read_desc(*ctx, *desc, w->view, &w->settings);
    if (r == AGES_OK) {
        out->id = ctx->pose_warpers.add(w);
        if (!out->id) r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_OK) {
        w->release(*ctx);
        ctx->host.destroy(w);
    }
    return r;
}

ages_result AGES_CALL pose_warper_destroy(ages_plugin_ctx* ctx, ages_pose_warper inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->pose_warpers.remove(*ctx, ctx->host, inst.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

void AGES_CALL pose_warp_range(ages_plugin_ctx* ctx, const ages_pose_warp_frame* frame, uint32_t begin,
                               uint32_t end, uint32_t worker_index)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_POSE_WARP_FRAME_VERSION ||
        !frame->instances || !frame->inputs || !frame->poses || !frame->pose_offsets)
        return;
    if (end > frame->instance_count) end = uint32_t(frame->instance_count);
    const float dt = mathx::clampf(finite(frame->dt) ? frame->dt : 0.0f, 0.0f, 1.0f);
    anim::ScratchArena arena = ctx->scratch.for_worker(worker_index);
    for (uint32_t i = begin; i < end; ++i) {
        PoseWarper* w = ctx->pose_warpers.find(frame->instances[i].id);
        if (!w) continue;
        const uint64_t mark = arena.mark();
        ages_transform* model = arena.alloc<ages_transform>(w->view.bone_count);
        if (model) {
            ages_pose_warp_input in = frame->inputs[i];
            in.locomotion_velocity = finite_or_zero(in.locomotion_velocity);
            in.root_motion_velocity = finite_or_zero(in.root_motion_velocity);
            in.floor_normal = finite_or_zero(in.floor_normal);
            if (!finite(in.orientation_angle)) in.orientation_angle = 0.0f;
            if (!finite(in.stride_scale)) in.stride_scale = 1.0f;
            posewarp::evaluate(w->settings, w->state, ctx->space, w->view.parents, in, dt,
                               frame->poses + frame->pose_offsets[i],
                               frame->root_motion ? frame->root_motion + i : nullptr, model);
        }
        arena.rewind(mark);
    }
}

bool pose_warpers_save(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    const InstanceTable<PoseWarper>& table = ctx.pose_warpers;
    if (!table.pool.save(w)) return false;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        const PoseWarper& item = *table.items[table.pool.index_at(i)];
        w.put(item.skeleton);
        w.put(item.user_data);
        w.put(item.settings);
        w.put(item.state);
    }
    return w.ok();
}

ages_result pose_warpers_load(ages_plugin_ctx& ctx, BlobReader& r)
{
    InstanceTable<PoseWarper>& table = ctx.pose_warpers;
    ages_result result = table.pool.load(r);
    if (result < 0) return result;
    if (!table.items.resize(table.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        PoseWarper* w = ctx.host.create<PoseWarper>();
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        table.items[table.pool.index_at(i)] = w;
        ages_asset_id skeleton = 0;
        if (r.get(&skeleton) < 0 || r.get(&w->user_data) < 0 || r.get(&w->settings) < 0 || r.get(&w->state) < 0)
            return AGES_ERR_CORRUPT_DATA;
        result = bind(ctx, *w, skeleton);
        if (result < 0) return result;
        if (w->settings.bone_count != w->view.bone_count || !settings_valid(w->settings))
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

}  // namespace motion
}  // namespace ages
