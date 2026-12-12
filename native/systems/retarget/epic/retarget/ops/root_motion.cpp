// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/RootMotionGeneratorOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: ground height is measured along the host's up axis.

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct RootData {
    const ages_rt_root_motion_settings* settings;
    int32_t source_root;
    int32_t target_root;
    int32_t target_pelvis;
    Transform source_root_ref;
    Transform target_root_ref;
    Transform root_from_pelvis;  // target root relative to target pelvis, rest pose
    Array<int32_t> loose;        // bones with no retargeted ancestor
};

bool create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    RootData* d = host.create<RootData>();
    if (!d) return false;
    *data = d;
    d->loose.init(host, AGES_MEM_STATE);
    d->settings = static_cast<const ages_rt_root_motion_settings*>(def.settings);
    d->source_root = d->settings->source_root;
    d->target_root = d->settings->target_root;
    d->target_pelvis = d->settings->target_pelvis >= 0 ? d->settings->target_pelvis : c.target.pelvis;
    if (d->target_pelvis < 0) return false;
    d->source_root_ref = c.source.ref_global[d->source_root];
    d->target_root_ref = c.target.ref_global[d->target_root];
    d->root_from_pelvis = d->target_root_ref.relative_to(c.target.ref_global[d->target_pelvis]);
    return true;
}

void destroy(Host host, void* data) { host.destroy(static_cast<RootData*>(data)); }

bool post_init(Context& c, void* data)
{
    RootData& d = *static_cast<RootData*>(data);
    const int32_t* parents = c.target.parents();
    for (uint32_t b = 1; b < c.target.bone_count(); ++b) {
        bool retargeted = false;
        for (int32_t p = int32_t(b); p >= 0 && !retargeted; p = parents[p]) retargeted = c.retargeted[p] != 0;
        if (!retargeted && int32_t(b) != d.target_root && !d.loose.push(int32_t(b))) return false;
    }
    return true;
}

void run(Context& c, void* data, float)
{
    const RootData& d = *static_cast<const RootData*>(data);
    const ages_rt_root_motion_settings& m = *d.settings;
    const Space& space = c.space;
    const bool snap = m.height_source == AGES_RT_ROOT_HEIGHT_SNAP_GROUND;
    Transform root;
    if (m.root_motion_source == AGES_RT_ROOT_FROM_TARGET_PELVIS) {
        root = m.maintain_offset_from_pelvis ? d.root_from_pelvis * c.out[d.target_pelvis] : c.out[d.target_pelvis];
        if (!m.rotate_with_pelvis) root.q = d.target_root_ref.q;
        const float height = snap ? 0.0f : space.vertical(c.source_pose[d.source_root].t);
        root.t = space.horizontal(root.t) + space.up() * height;
    } else {
        const Transform& source = c.source_pose[d.source_root];
        root.q = (source.q * anim::quat_inverse(d.source_root_ref.q)) * d.target_root_ref.q;
        ages_vec3 delta = source.t - d.source_root_ref.t;
        if (c.has_pelvis)
            delta = scale_horizontal_vertical(space, delta, c.pelvis.scale_factor * c.pelvis.scale_horizontal,
                                              c.pelvis.scale_factor * c.pelvis.scale_vertical);
        root.t = d.source_root_ref.t + delta;
        if (snap) root.t = space.horizontal(root.t);
    }
    root.q = anim::quat_normalize(root.q);

    if (m.propagate_to_non_retargeted_children) {
        const Transform old = c.out[d.target_root];
        for (uint32_t i = 0; i < d.loose.size(); ++i)
            c.out[d.loose[i]] = c.out[d.loose[i]].relative_to(old) * root;
    }
    c.out[d.target_root] = root * Transform::from(m.global_offset);
}

}  // namespace

const OpType kRootMotionOp = {create,  destroy, nullptr, post_init, nullptr, run,
                              nullptr, nullptr, nullptr, nullptr,   nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
