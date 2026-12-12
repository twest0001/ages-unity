// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/AdditivePoseOp.cpp, Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/FilterBoneOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: bones are indices; the additive alpha also scales the pose's root offset;
// filter state is saved.

#include "epic/retarget/ops/one_euro.hpp"
#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

/* ---- additive retarget pose --------------------------------------------------- */
struct AdditiveData {
    const PoseDef* pose = nullptr;
    int32_t pelvis = AGES_ANIM_NO_BONE;
};

bool additive_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    AdditiveData* d = host.create<AdditiveData>();
    if (!d) return false;
    *data = d;
    const SideDef& target = c.def->side[AGES_RT_TARGET];
    if (def.extra_count == 0 || def.extra[0] < 0 || uint32_t(def.extra[0]) >= target.pose_count) return false;
    d->pose = &target.poses[def.extra[0]];
    const int32_t pelvis = static_cast<const ages_rt_additive_pose_settings*>(def.settings)->pelvis_bone;
    d->pelvis = pelvis >= 0 && uint32_t(pelvis) < c.target.bone_count() ? pelvis : c.target.pelvis;
    return d->pose->offsets != nullptr;
}

void additive_destroy(Host host, void* data) { host.destroy(static_cast<AdditiveData*>(data)); }

void additive_run(Context& c, void* data, float alpha)
{
    const AdditiveData& d = *static_cast<AdditiveData*>(data);
    const anim::SkeletonView& skeleton = c.target.skeleton();
    if (d.pelvis >= 0) {
        Transform pelvis = c.out[d.pelvis];
        pelvis.t += d.pose->root_offset * alpha;
        set_global_and_children(skeleton, c.out, c.mark.data(), d.pelvis, pelvis);
    }
    for (uint32_t b = 0; b < skeleton.bone_count; ++b) {
        ages_quat delta = d.pose->offsets[b];
        if (nearly_same_rotation(delta, anim::quat_identity(), 1.0e-7f)) continue;
        if (anim::absf(alpha - 1.0f) > 1.0e-4f) delta = anim::quat_nlerp(anim::quat_identity(), delta, alpha);
        const Transform parent = parent_global(skeleton, c.out, int32_t(b));
        Transform local = c.out[b].relative_to(parent);
        local.q = anim::quat_normalize(local.q * delta);
        set_global_and_children(skeleton, c.out, c.mark.data(), int32_t(b), local * parent);
    }
}

const float* additive_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_additive_pose_settings*>(def.settings)->alpha;
}

/* ---- filter bone ------------------------------------------------------------- */
struct Filtered {
    int32_t bone;
    OneEuroRotation state;
};

struct FilterData {
    const ages_rt_filter_bone_settings* settings = nullptr;
    Array<Filtered> bones;
};

bool filter_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    FilterData* d = host.create<FilterData>();
    if (!d) return false;
    *data = d;
    d->settings = static_cast<const ages_rt_filter_bone_settings*>(def.settings);
    d->bones.init(host, AGES_MEM_STATE);
    for (uint32_t i = 0; i < def.extra_count; ++i) {
        const int32_t bone = def.extra[i];
        if (bone < 0 || uint32_t(bone) >= c.target.bone_count()) continue;
        if (!d->bones.push({bone, {}})) return false;
    }
    return d->bones.size() != 0;
}

void filter_destroy(Host host, void* data) { host.destroy(static_cast<FilterData*>(data)); }

void filter_run(Context& c, void* data, float alpha)
{
    FilterData& d = *static_cast<FilterData*>(data);
    const OneEuroParams params = {d.settings->responsiveness, d.settings->cutoff_frequency,
                                  d.settings->velocity_cutoff_frequency};
    for (uint32_t i = 0; i < d.bones.size(); ++i) {
        Filtered& f = d.bones[i];
        Transform global = c.out[f.bone];
        const ages_quat filtered = one_euro_update(f.state, global.q, c.dt, params);
        global.q = anim::quat_nlerp(global.q, filtered, alpha);
        set_global_and_children(c.target.skeleton(), c.out, c.mark.data(), f.bone, global);
    }
}

void filter_reset(void* data)
{
    FilterData& d = *static_cast<FilterData*>(data);
    if (!d.settings->reset_on_playback) return;
    for (uint32_t i = 0; i < d.bones.size(); ++i) d.bones[i].state = {};
}

bool filter_save(const void* data, BlobWriter& w)
{
    const FilterData& d = *static_cast<const FilterData*>(data);
    w.put(d.bones.size());
    for (uint32_t i = 0; i < d.bones.size(); ++i) w.put(d.bones[i].state);
    return w.ok();
}

ages_result filter_load(void* data, BlobReader& r)
{
    FilterData& d = *static_cast<FilterData*>(data);
    uint32_t count = 0;
    if (r.get(&count) < 0 || count != d.bones.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i) {
        OneEuroRotation s;
        if (r.get(&s) < 0 || !finite_quat(s.filtered) || !finite_quat(s.raw) || !finite_vec(s.half_velocity) ||
            s.started > 1)
            return AGES_ERR_CORRUPT_DATA;
        d.bones[i].state = s;
    }
    return AGES_OK;
}

const float* filter_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_filter_bone_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kAdditivePoseOp = {additive_create, additive_destroy, nullptr, nullptr, nullptr, additive_run,
                                nullptr,         nullptr,          nullptr, nullptr, nullptr, additive_alpha};
const OpType kFilterBoneOp = {filter_create, filter_destroy, nullptr,     nullptr,     nullptr, filter_run,
                              nullptr,       filter_reset,   filter_save, filter_load, nullptr, filter_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
