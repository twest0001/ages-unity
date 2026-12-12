// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Private/RetargetEditor/IKRetargeterPoseGenerator.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: no containers or editor controller; the local-axes method gives the bone
// the matching bone's local rotation (inverse rest * matching local); heights use the
// host's up.

#include "epic/tools/pose_generator.hpp"

#include "src/util.hpp"

namespace ages {
namespace retarget {

using rt::ChainSet;
using rt::ResolvedChain;

namespace {

constexpr float kParamStep = 0.1f;

// One side on its retarget pose, kept current while offsets change.
struct PosedSide {
    const rig::RigDef* rig = nullptr;
    int32_t pelvis = AGES_ANIM_NO_BONE;
    ages_vec3 root_offset = {};
    Array<ages_quat> offsets;
    Array<Transform> ref_local, local, global;
    ChainSet chains;

    uint32_t bone_count() const { return rig->skeleton.bone_count; }
    int32_t parent(uint32_t bone) const { return rig->skeleton.parents[bone]; }
    Transform parent_global(uint32_t bone) const { return parent(bone) < 0 ? Transform() : global[parent(bone)]; }

    // Parents precede children in a skeleton.
    void compose()
    {
        for (uint32_t b = 0; b < bone_count(); ++b) {
            Transform t = ref_local[b];
            if (int32_t(b) == pelvis) {
                const Transform above = parent_global(b);
                Transform moved = t * above;
                moved.t = moved.t + root_offset;
                t = parent(b) < 0 ? moved : moved.relative_to(above);
            }
            t.q = anim::quat_normalize(t.q * offsets[b]);
            local[b] = t;
            global[b] = t * parent_global(b);
        }
    }

    bool build(Host host, const rt::SideDef& def, int32_t pelvis_bone)
    {
        rig = def.rig;
        pelvis = pelvis_bone;
        const uint32_t n = bone_count();
        offsets.init(host, AGES_MEM_TEMP);
        ref_local.init(host, AGES_MEM_TEMP);
        local.init(host, AGES_MEM_TEMP);
        global.init(host, AGES_MEM_TEMP);
        if (!offsets.resize(n) || !ref_local.resize(n) || !local.resize(n) || !global.resize(n)) return false;
        const rt::PoseDef* pose = def.current_pose < def.pose_count ? &def.poses[def.current_pose] : nullptr;
        if (pose) root_offset = pose->root_offset;
        for (uint32_t b = 0; b < n; ++b) {
            ref_local[b] = Transform::from(rig->skeleton.ref_local[b]);
            offsets[b] = pose ? pose->offsets[b] : anim::quat_identity();
        }
        compose();
        return chains.build(host, *rig, global.data(), local.data());
    }

    // The chain's pose at a normalized length, on the current retarget pose.
    ages_vec3 at(uint32_t chain, float param) const
    {
        const ResolvedChain& c = chains.chains[chain];
        const float* params = chains.params.data() + c.first;
        const int32_t* bones = chains.bones.data() + c.first;
        if (c.count == 1 || param <= params[0]) return global[bones[0]].t;
        for (uint32_t i = 1; i < c.count; ++i) {
            if (param > params[i]) continue;
            const float span = params[i] - params[i - 1];
            const float t = span > 0.0f ? (param - params[i - 1]) / span : 1.0f;
            return dmath::lerp(global[bones[i - 1]].t, global[bones[i]].t, t);
        }
        return global[bones[c.count - 1]].t;
    }
    int32_t closest_bone(uint32_t chain, float param) const
    {
        const ResolvedChain& c = chains.chains[chain];
        return chains.bones[c.first + rt::chain_closest_to_param(chains.params.data() + c.first, c.count, param)];
    }
    // Where `bone` sits in the chain, or a negative number.
    float param_of(uint32_t chain, int32_t bone) const
    {
        const ResolvedChain& c = chains.chains[chain];
        for (uint32_t i = 0; i < c.count; ++i)
            if (chains.bones[c.first + i] == bone) return chains.params[c.first + i];
        return -1.0f;
    }

    // The chain whose name is closest to "spine", or -1.
    int32_t spine_chain() const
    {
        int32_t found = -1;
        float best = 0.5f;
        for (uint32_t i = 0; i < rig->chain_count; ++i) {
            if (chains.chains[i].count == 0) continue;
            const float score = name_similarity("spine", rig_names[i]);
            if (score > best) {
                best = score;
                found = int32_t(i);
            }
        }
        return found;
    }
    const char* const* rig_names = nullptr;

    // Turns `bone` (and what hangs from it) by a model-space rotation.
    void turn(uint32_t bone, ages_quat world)
    {
        const ages_quat rest = anim::quat_normalize(parent_global(bone).q * ref_local[bone].q);
        offsets[bone] = anim::quat_normalize(anim::quat_inverse(rest) * world * rest * offsets[bone]);
        compose();
    }
};

int32_t pelvis_of(const rt::RetargetDef& def, int32_t side)
{
    for (uint32_t i = 0; i < def.op_count; ++i) {
        const rt::OpDef& op = def.ops[i];
        if (op.kind != AGES_RETARGET_OP_PELVIS_MOTION) continue;
        const auto* m = static_cast<const ages_rt_pelvis_motion_settings*>(op.settings);
        const int32_t named = side == AGES_RT_SOURCE ? m->source_pelvis : m->target_pelvis;
        if (named >= 0) return named;
        break;
    }
    return def.side[side].rig->retarget_root;
}

// The first mapped chain pair that contains `bone` on the aligned side.
bool pair_of(const rt::RetargetDef& def, const PosedSide& side, bool target, int32_t bone, int32_t* mine,
             int32_t* other, float* param)
{
    for (uint32_t t = 0; t < def.side[AGES_RT_TARGET].rig->chain_count; ++t) {
        const int32_t s = def.chain_map[t];
        if (s < 0) continue;
        const int32_t own = target ? int32_t(t) : s;
        const float p = side.param_of(uint32_t(own), bone);
        if (p < 0.0f) continue;
        *mine = own;
        *other = target ? s : int32_t(t);
        *param = p;
        return true;
    }
    return false;
}

bool tangent(const PosedSide& side, int32_t chain, float param, ages_vec3* out)
{
    if (side.chains.chains[chain].count == 0 || param + kParamStep >= 1.0f) return false;
    *out = dmath::normalize(side.at(uint32_t(chain), param + kParamStep) - side.at(uint32_t(chain), param));
    return true;
}

}  // namespace

ages_result generate_retarget_pose(Host host, const anim::Space& space, const rt::RetargetDef& def, int32_t side,
                                   int32_t method, uint32_t flags, ages_quat* offsets, ages_vec3* root_offset)
{
    const int32_t other_side = side == AGES_RT_SOURCE ? AGES_RT_TARGET : AGES_RT_SOURCE;
    PosedSide align, match;
    if (!align.build(host, def.side[side], pelvis_of(def, side)) ||
        !match.build(host, def.side[other_side], pelvis_of(def, other_side)))
        return AGES_ERR_OUT_OF_MEMORY;
    align.rig_names = def.side[side].chain_names;
    match.rig_names = def.side[other_side].chain_names;
    const bool target = side == AGES_RT_TARGET;

    for (uint32_t b = 0; b < align.bone_count(); ++b) {
        if (int32_t(b) == align.pelvis) {
            // The pelvis turns the body so that the spines point the same way.
            const int32_t mine = align.spine_chain(), theirs = match.spine_chain();
            if (mine < 0 || theirs < 0) continue;
            const ages_vec3 from =
                dmath::normalize(align.at(uint32_t(mine), 1.0f) - align.at(uint32_t(mine), 0.0f));
            const ages_vec3 to =
                dmath::normalize(match.at(uint32_t(theirs), 1.0f) - match.at(uint32_t(theirs), 0.0f));
            align.turn(b, anim::quat_from_to(from, to));
            continue;
        }
        int32_t mine, theirs;
        float param;
        if (!pair_of(def, align, target, int32_t(b), &mine, &theirs, &param)) continue;
        if (method == AGES_ALIGN_CHAIN_TO_CHAIN) {
            ages_vec3 from, to;
            if (tangent(align, mine, param, &from) && tangent(match, theirs, param, &to))
                align.turn(b, anim::quat_from_to(from, to));
            continue;
        }
        if (match.chains.chains[theirs].count == 0) continue;
        const int32_t other = match.closest_bone(uint32_t(theirs), param);
        const ages_quat rest = align.ref_local[b].q;
        const ages_quat wanted =
            method == AGES_ALIGN_LOCAL_AXES
                ? match.local[other].q
                : anim::quat_inverse(align.parent_global(b).q) * match.global[other].q;
        align.offsets[b] = anim::quat_normalize(anim::quat_inverse(rest) * wanted);
        align.compose();
    }

    if (flags & AGES_ALIGN_SNAP_TO_GROUND) {
        // Put the lowest retargeted bone back at its height in the skeleton's rest pose.
        int32_t lowest = -1;
        float height = 0.0f;
        for (uint32_t b = 0; b < align.bone_count(); ++b) {
            int32_t mine, theirs;
            float param;
            if (int32_t(b) != align.pelvis && !pair_of(def, align, target, int32_t(b), &mine, &theirs, &param))
                continue;
            const float h = space.vertical(align.global[b].t);
            if (lowest < 0 || h < height) {
                lowest = int32_t(b);
                height = h;
            }
        }
        if (lowest >= 0) {
            Transform rest = align.ref_local[lowest];
            for (int32_t p = align.parent(uint32_t(lowest)); p >= 0; p = align.parent(uint32_t(p)))
                rest = rest * align.ref_local[p];
            align.root_offset += space.up() * (space.vertical(rest.t) - height);
        }
    }

    for (uint32_t b = 0; b < align.bone_count(); ++b) offsets[b] = align.offsets[b];
    *root_offset = align.root_offset;
    return AGES_OK;
}

}  // namespace retarget
}  // namespace ages
