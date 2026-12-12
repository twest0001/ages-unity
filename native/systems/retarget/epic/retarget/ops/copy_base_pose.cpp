// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/CopyBasePoseOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: copies the frame's target base pose (local) instead of copying source
// bones by name; excluded and uncopied bones of the branch keep the retarget pose.

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

constexpr uint8_t kOutside = 0, kCopy = 1, kKeep = 2;

struct CopyData {
    Array<uint8_t> mode;  // per target bone
    bool enabled;
};

bool create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    CopyData* d = host.create<CopyData>();
    if (!d) return false;
    *data = d;
    d->mode.init(host, AGES_MEM_STATE);
    const auto* m = static_cast<const ages_rt_copy_base_pose_settings*>(def.settings);
    d->enabled = m->copy_base_pose != 0;
    const uint32_t bones = c.target.bone_count();
    if (!d->mode.resize(bones)) return false;
    const int32_t* parents = c.target.parents();
    for (uint32_t b = 0; b < bones; ++b) {
        bool excluded = false;
        for (uint32_t i = 0; i < def.extra_count; ++i) excluded = excluded || def.extra[i] == int32_t(b);
        const int32_t p = parents[b];
        const bool in_branch = m->copy_from_start < 0 || int32_t(b) == m->copy_from_start ||
                               (p >= 0 && d->mode[p] != kOutside);
        if (!in_branch)
            d->mode[b] = kOutside;
        else
            d->mode[b] = excluded || (p >= 0 && d->mode[p] == kKeep) ? kKeep : kCopy;
    }
    return true;
}

void destroy(Host host, void* data) { host.destroy(static_cast<CopyData*>(data)); }

void run(Context& c, void* data, float)
{
    const CopyData& d = *static_cast<const CopyData*>(data);
    if (!d.enabled || !c.base_pose) return;
    const anim::SkeletonView& skeleton = c.target.skeleton();
    for (uint32_t b = 0; b < c.target.bone_count(); ++b) {
        if (d.mode[b] == kOutside) continue;
        Transform local = c.target.ref_local[b];
        const ages_transform& base = c.base_pose[b];
        if (d.mode[b] == kCopy && finite_vec(base.pos) && finite_quat(base.rot) && finite_vec(base.scale))
            local = Transform::from(base);
        c.out[b] = local * parent_global(skeleton, c.out, int32_t(b));
    }
}

}  // namespace

const OpType kCopyBasePoseOp = {create,  destroy, nullptr, nullptr, nullptr, run,
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
