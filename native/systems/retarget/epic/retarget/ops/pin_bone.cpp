// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/PinBoneOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: bones are indices; bone lengths are taken from the retarget poses.

#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct Pin {
    int32_t from, to;
    Transform offset;  // from's rest relative to to's rest
    float from_length, to_length;
};

struct PinData {
    const ages_rt_pin_bone_settings* settings = nullptr;
    Array<Pin> pins;
};

float rest_length(const Side& side, int32_t bone)
{
    const int32_t parent = side.parents()[bone];
    return parent < 0 ? 0.0f : dmath::distance(side.ref_global[bone].t, side.ref_global[parent].t);
}

bool pin_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    PinData* d = host.create<PinData>();
    if (!d) return false;
    *data = d;
    d->settings = static_cast<const ages_rt_pin_bone_settings*>(def.settings);
    d->pins.init(host, AGES_MEM_STATE);
    const Side& from = d->settings->copy_from_skeleton == AGES_RT_SOURCE ? c.source : c.target;
    const auto* items = static_cast<const ages_rt_bone_pair*>(def.items);
    for (uint32_t i = 0; i < def.item_count; ++i) {
        const int32_t a = items[i].copy_from, b = items[i].copy_to;
        if (a < 0 || uint32_t(a) >= from.bone_count() || b < 0 || uint32_t(b) >= c.target.bone_count()) continue;
        Pin pin = {a, b, from.ref_global[a].relative_to(c.target.ref_global[b]), rest_length(from, a),
                   rest_length(c.target, b)};
        if (!d->pins.push(pin)) return false;
    }
    return d->pins.size() != 0;
}

void pin_destroy(Host host, void* data) { host.destroy(static_cast<PinData*>(data)); }

void pin_collect(const Context&, const void* data, uint8_t* retargeted)
{
    const PinData& d = *static_cast<const PinData*>(data);
    for (uint32_t i = 0; i < d.pins.size(); ++i) retargeted[d.pins[i].to] = 1;
}

void pin_run(Context& c, void* data, float)
{
    PinData& d = *static_cast<PinData*>(data);
    const ages_rt_pin_bone_settings& s = *d.settings;
    const bool from_source = s.copy_from_skeleton == AGES_RT_SOURCE;
    const Side& from_side = from_source ? c.source : c.target;
    const Transform* from_pose = from_source ? c.source_pose : c.out;
    const Transform global_offset = Transform::from(s.global_offset);
    const Transform local_offset = Transform::from(s.local_offset);
    const anim::SkeletonView& skeleton = c.target.skeleton();

    for (uint32_t i = 0; i < d.pins.size(); ++i) {
        const Pin& pin = d.pins[i];
        const Transform from = from_pose[pin.from];
        const Transform current = c.out[pin.to];
        const ages_vec3 from_parent = parent_global(from_side.skeleton(), from_pose, pin.from).t;
        const ages_vec3 to_parent = parent_global(skeleton, c.out, pin.to).t;
        const ages_vec3 segment = from.t - from_parent;
        const float length = dmath::length(segment);

        Transform next;
        switch (s.translation_mode) {
        case AGES_RT_PIN_POS_COPY_LOCAL: next.t = to_parent + segment; break;
        case AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_OFFSET:
            next.t = to_parent + dmath::normalize(segment) * (length + pin.to_length - pin.from_length);
            break;
        case AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_SCALED: {
            const float ratio = pin.from_length > 0.0f ? length / pin.from_length : 1.0f;
            next.t = to_parent + dmath::normalize(segment) * (pin.to_length * ratio);
            break;
        }
        case AGES_RT_PIN_POS_COPY_GLOBAL_KEEP_OFFSET: next.t = (pin.offset * from).t; break;
        default: next.t = from.t; break;
        }
        if (s.rotation_mode == AGES_RT_PIN_ROT_KEEP_OFFSET) {
            const ages_quat delta = from.q * anim::quat_inverse(from_side.ref_global[pin.from].q);
            next.q = anim::quat_normalize(delta * c.target.ref_global[pin.to].q);
        } else {
            next.q = from.q;
        }

        Transform result = local_offset * (next * global_offset);
        if (!s.copy_translation) result.t = current.t;
        if (!s.copy_rotation) result.q = current.q;
        if (!s.copy_scale) result.s = current.s;
        if (s.propagate_to_children)
            set_global_and_children(skeleton, c.out, c.mark.data(), pin.to, result);
        else
            c.out[pin.to] = result;
    }
}

}  // namespace

const OpType kPinBoneOp = {pin_create, pin_destroy, pin_collect, nullptr, nullptr, pin_run,
                           nullptr,    nullptr,     nullptr,     nullptr, nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
