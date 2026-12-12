// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From BlendPosesTogether, CreateMaskWeights, UpdateDesiredBoneWeight,
// BlendPosesPerBoneFilter, ConvertPoseToMeshRotation and the additive
// accumulators. Changed: plain arrays and caller scratch instead of compact
// poses and thread singletons; scalar paths only; no root-space or mesh-space
// scale variants; additive scale uses the animcore ratio convention.
#include "ages/epic/pose_blend.hpp"

#include "ages/animcore/math.hpp"
#include "ages/animcore/pose.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace animgraph {
namespace {

using anim::quat_inverse;
using anim::quat_nlerp;
using anim::quat_normalize;
using namespace ages::anim::ops;

constexpr float kWeightThreshold = 0.00001f;  // ZERO_ANIMWEIGHT_THRESH

bool relevant(float w) { return w > kWeightThreshold; }
bool full(float w) { return w >= 1.0f - kWeightThreshold; }

// Steps from `bone` up to `ancestor`; 0 for itself, -1 if not below it.
int32_t depth_below(const int32_t* parents, int32_t bone, int32_t ancestor)
{
    int32_t depth = 0;
    for (int32_t b = bone; b >= 0; b = parents[b], ++depth)
        if (b == ancestor) return depth;
    return -1;
}

void to_mesh_rotations(const int32_t* parents, uint32_t count, ages_transform* pose)
{
    for (uint32_t i = 0; i < count; ++i)
        if (parents[i] >= 0) pose[i].rot = pose[parents[i]].rot * pose[i].rot;
}

void to_local_rotations(const int32_t* parents, uint32_t count, ages_transform* pose)
{
    for (uint32_t i = count; i-- > 0;)
        if (parents[i] >= 0) pose[i].rot = quat_inverse(pose[parents[i]].rot) * pose[i].rot;
}

}  // namespace

void blend_poses_together(const ages_transform* const* poses, const float* weights, uint32_t pose_count,
                          uint32_t bone_count, ages_transform* out)
{
    for (uint32_t b = 0; b < bone_count; ++b) {
        const ages_transform& first = poses[0][b];
        const float w0 = weights[0];
        ages_transform sum = {};
        sum.rot.x = first.rot.x * w0;  // AGES-AXIS-OK: quaternion components
        sum.rot.y = first.rot.y * w0;  // AGES-AXIS-OK: quaternion components
        sum.rot.z = first.rot.z * w0;  // AGES-AXIS-OK: quaternion components
        sum.rot.w = first.rot.w * w0;
        sum.pos = first.pos * w0;
        sum.scale = first.scale * w0;
        for (uint32_t p = 1; p < pose_count; ++p) {
            const ages_transform& t = poses[p][b];
            const float w = anim::quat_dot(sum.rot, t.rot) < 0.0f ? -weights[p] : weights[p];
            sum.rot.x += t.rot.x * w;  // AGES-AXIS-OK: quaternion components
            sum.rot.y += t.rot.y * w;  // AGES-AXIS-OK: quaternion components
            sum.rot.z += t.rot.z * w;  // AGES-AXIS-OK: quaternion components
            sum.rot.w += t.rot.w * w;
            sum.pos += t.pos * weights[p];
            sum.scale = sum.scale + t.scale * weights[p];
        }
        sum.rot = quat_normalize(sum.rot);
        out[b] = sum;
    }
}

void create_mask_weights(const int32_t* parents, uint32_t bone_count, const ages_ag_bone_filter* filters,
                         uint32_t filter_count, uint32_t node, BoneWeight* out)
{
    for (uint32_t b = 0; b < bone_count; ++b) out[b] = BoneWeight{0, 0.0f};
    for (uint32_t f = 0; f < filter_count; ++f) {
        const ages_ag_bone_filter& filter = filters[f];
        if (filter.node != node) continue;
        const float per_depth = filter.blend_depth != 0 ? 1.0f / float(filter.blend_depth) : 1.0f;
        for (uint32_t b = uint32_t(filter.bone); b < bone_count; ++b) {
            const int32_t depth = depth_below(parents, int32_t(b), filter.bone);
            if (depth < 0) continue;
            out[b].layer = int32_t(filter.layer);
            out[b].weight = anim::clampf(out[b].weight + per_depth * float(depth + 1), 0.0f, 1.0f);
        }
    }
}

void scale_mask_weights(const BoneWeight* mask, const float* layer_weights, uint32_t layer_count,
                        uint32_t bone_count, BoneWeight* out)
{
    for (uint32_t b = 0; b < bone_count; ++b) {
        const int32_t layer = mask[b].layer;
        const float w = uint32_t(layer) < layer_count ? layer_weights[layer] * mask[b].weight : 0.0f;
        out[b] = relevant(w) ? BoneWeight{layer, w} : BoneWeight{0, 0.0f};
    }
}

void blend_per_bone(const int32_t* parents, uint32_t bone_count, const ages_transform* base,
                    const ages_transform* const* layers, const BoneWeight* weights, bool mesh_space,
                    ages_quat* scratch, ages_transform* out)
{
    // Model-space rotations of the base, of the layer each bone follows, and of
    // the result.
    ages_quat* source = scratch;
    ages_quat* target = mesh_space ? scratch + bone_count : nullptr;
    ages_quat* blended = mesh_space ? scratch + 2 * size_t(bone_count) : nullptr;

    for (uint32_t b = 0; b < bone_count; ++b) {
        const ages_transform from = base[b];  // copy: out may alias base
        const ages_transform& to = layers[weights[b].layer][b];
        const float w = anim::clampf(weights[b].weight, 0.0f, 1.0f);
        const int32_t parent = parents[b];
        if (mesh_space) {
            source[b] = parent >= 0 ? source[parent] * from.rot : from.rot;
            target[b] = parent >= 0 ? target[parent] * to.rot : to.rot;
        }
        ages_transform result;
        if (!relevant(w)) {
            result = from;
            if (mesh_space) blended[b] = source[b];
        } else if (full(w)) {
            result = to;
            if (mesh_space) blended[b] = target[b];
        } else {
            anim::blend_poses(&from, &to, w, nullptr, 1, &result);
            if (mesh_space) blended[b] = quat_nlerp(source[b], target[b], w);
        }
        if (mesh_space && parent >= 0) result.rot = quat_normalize(quat_inverse(blended[parent]) * blended[b]);
        out[b] = result;
    }
}

void accumulate_additive(const int32_t* parents, uint32_t bone_count, ages_transform* pose,
                         const ages_transform* additive, float weight, bool mesh_space)
{
    if (!relevant(weight)) return;
    if (mesh_space) to_mesh_rotations(parents, bone_count, pose);
    anim::apply_additive(pose, additive, weight, nullptr, bone_count, pose);
    if (mesh_space) {
        to_local_rotations(parents, bone_count, pose);
        anim::normalize_rotations(pose, bone_count);
    }
}

}  // namespace animgraph
}  // namespace ages
