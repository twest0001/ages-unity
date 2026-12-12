// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/StretchChainOp.cpp, Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/AlignPoleVectorOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: no containers; the pole angle is signed, so the target turns toward the
// source from either side; the static offset keeps its sense in either handedness;
// the align op's alpha scales every chain.

#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct Edit {
    uint32_t item;
    int32_t source_chain, target_chain;
    uint32_t first_child, child_count;  // into `children`
    int32_t source_axis, target_axis;   // pole axes, AGES_BONE_AXIS_*
    float rest_angle;                   // target pole to source pole at rest
};

struct EditData {
    const void* items = nullptr;
    Array<Edit> edits;
    Array<int32_t> children;
    Array<Transform> locals;  // scratch, [target bones]
    Array<ages_vec3> points;  // scratch, [target bones]
};

bool edit_init(Host host, Context& c, const OpDef& def, EditData** out, void** data)
{
    EditData* d = host.create<EditData>();
    if (!d) return false;
    *data = d;
    *out = d;
    d->items = def.items;
    d->edits.init(host, AGES_MEM_STATE);
    d->children.init(host, AGES_MEM_STATE);
    d->locals.init(host, AGES_MEM_STATE);
    d->points.init(host, AGES_MEM_STATE);
    return d->locals.resize(c.target.bone_count()) && d->points.resize(c.target.bone_count());
}

void edit_destroy(Host host, void* data) { host.destroy(static_cast<EditData*>(data)); }

// Appends the descendants of the chain's first bone that move with it. With
// `skip_chain` the chain's own bones are left out; with `skip_end` the chain's end
// bone and everything below it.
bool add_children(Context& c, EditData& d, Edit& e, bool skip_chain, bool skip_end)
{
    const ResolvedChain& chain = c.target.chains.chains[e.target_chain];
    const int32_t* bones = c.target.chains.bones.data() + chain.first;
    const int32_t* parents = c.target.parents();
    const uint32_t count = c.target.bone_count();
    const int32_t start = bones[0], end = bones[chain.count - 1];

    uint8_t* below = c.mark.data();  // 1 = below the start, 2 = also below the end
    for (uint32_t b = 0; b < count; ++b) below[b] = 0;
    e.first_child = d.children.size();
    for (uint32_t b = 0; b < count; ++b) {
        const int32_t parent = parents[b];
        if (int32_t(b) == start) {
            below[b] = 1;
            continue;
        }
        if (parent < 0 || !below[parent]) continue;
        below[b] = int32_t(b) == end || below[parent] == 2 ? 2 : 1;
        if (skip_end && below[b] == 2) continue;
        bool in_chain = false;
        for (uint32_t k = 0; k < chain.count; ++k) in_chain = in_chain || bones[k] == int32_t(b);
        if (skip_chain && in_chain) continue;
        if (!d.children.push(int32_t(b))) return false;
    }
    e.child_count = d.children.size() - e.first_child;
    return true;
}

void keep_locals(const Context& c, EditData& d, const Edit& e)
{
    for (uint32_t k = 0; k < e.child_count; ++k) {
        const int32_t bone = d.children[e.first_child + k];
        d.locals[k] = c.out[bone].relative_to(parent_global(c.target.skeleton(), c.out, bone));
    }
}

// Children are in index order, so parents are placed before their own children.
void place_children(Context& c, const EditData& d, const Edit& e)
{
    for (uint32_t k = 0; k < e.child_count; ++k) {
        const int32_t bone = d.children[e.first_child + k];
        c.out[bone] = d.locals[k] * parent_global(c.target.skeleton(), c.out, bone);
    }
}

/* ---- stretch chain ----------------------------------------------------------- */
bool stretch_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    EditData* d = nullptr;
    if (!edit_init(host, c, def, &d, data)) return false;
    const auto* items = static_cast<const ages_rt_stretch_chain*>(def.items);
    for (uint32_t i = 0; i < def.item_count; ++i) {
        const int32_t target = def.item_chains[i];
        if (!items[i].enabled || target < 0 || c.def->chain_map[target] < 0) continue;
        Edit e = {i, c.def->chain_map[target], target, 0, 0, 0, 0, 0.0f};
        if (c.target.chains.chains[target].count < 2) continue;
        if (!add_children(c, *d, e, true, false) || !d->edits.push(e)) return false;
    }
    return d->edits.size() != 0;
}

void stretch_run(Context& c, void* data, float)
{
    EditData& d = *static_cast<EditData*>(data);
    const auto* items = static_cast<const ages_rt_stretch_chain*>(d.items);
    for (uint32_t i = 0; i < d.edits.size(); ++i) {
        const Edit& e = d.edits[i];
        const ages_rt_stretch_chain& s = items[e.item];
        const bool matching = anim::absf(s.match_source_length) > 1.0e-8f;
        const bool scaling = anim::absf(s.scale_chain_length - 1.0f) > 1.0e-4f;
        if (!matching && !scaling) continue;
        const ResolvedChain& tc = c.target.chains.chains[e.target_chain];
        const ResolvedChain& sc = c.source.chains.chains[e.source_chain];
        const int32_t* bones = c.target.chains.bones.data() + tc.first;
        keep_locals(c, d, e);

        float length = 0.0f, source_length = 0.0f;
        for (uint32_t k = 0; k < tc.count; ++k) {
            d.points[k] = c.out[bones[k]].t;
            if (k) length += dmath::distance(d.points[k], d.points[k - 1]);
        }
        for (uint32_t k = 1; k < sc.count; ++k)
            source_length += dmath::distance(c.source_pose[c.source.chains.bones[sc.first + k]].t,
                                             c.source_pose[c.source.chains.bones[sc.first + k - 1]].t);
        if (length <= c.space.cm(1.0e-4f)) continue;

        const float factor =
            anim::lerpf(length, source_length, s.match_source_length) / length * s.scale_chain_length;
        for (uint32_t k = 1; k < tc.count; ++k)
            c.out[bones[k]].t = c.out[bones[k - 1]].t + (d.points[k] - d.points[k - 1]) * factor;
        place_children(c, d, e);
    }
}

/* ---- align pole vector ------------------------------------------------------- */
// The chain's direction, and the part of the first bone's `axis` that sticks out
// of it. False for a chain with no direction.
bool pole_of(const Transform* pose, const int32_t* bones, uint32_t count, int32_t axis, ages_vec3* direction,
             ages_vec3* pole)
{
    const ages_vec3 along = pose[bones[count - 1]].t - pose[bones[0]].t;
    *direction = dmath::normalize(along);
    const ages_vec3 v = bone_axis(pose[bones[0]].q, axis);
    *pole = dmath::normalize(v - *direction * dmath::dot(v, *direction));
    return dmath::length_sq(along) > 0.0f;
}

// The local axis of the chain's first bone that is furthest from the chain's
// direction on the retarget pose. Axes tie on bones aligned with the host's axes;
// the one pointing most forward, then up, wins, whatever the host calls them.
int32_t best_pole_axis(const Space& space, const ChainSet& set, const ResolvedChain& chain)
{
    if (chain.count == 1) return AGES_BONE_AXIS_Y;
    const ages_vec3 direction =
        dmath::normalize(set.ref_global[chain.first + chain.count - 1].t - set.ref_global[chain.first].t);
    const int32_t axes[3] = {AGES_BONE_AXIS_X, AGES_BONE_AXIS_Y, AGES_BONE_AXIS_Z};
    int32_t best = AGES_BONE_AXIS_Y;
    float best_score = -1.0e9f;
    for (int32_t axis : axes) {
        const ages_vec3 v = bone_axis(set.ref_global[chain.first].q, axis);
        const float score = -1000.0f * anim::absf(dmath::dot(v, direction)) +
                            anim::absf(dmath::dot(v, space.forward())) +
                            0.5f * anim::absf(dmath::dot(v, space.up()));
        if (score > best_score) {
            best_score = score;
            best = axis;
        }
    }
    return best;
}

// The pole of a chain on its retarget pose.
bool rest_pole(const ChainSet& set, const ResolvedChain& chain, int32_t axis, ages_vec3* direction, ages_vec3* pole)
{
    const int32_t ends[2] = {0, int32_t(chain.count - 1)};
    return pole_of(set.ref_global.data() + chain.first, ends, 2, axis, direction, pole);
}

bool pole_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    EditData* d = nullptr;
    if (!edit_init(host, c, def, &d, data)) return false;
    const auto* items = static_cast<const ages_rt_pole_chain*>(def.items);
    for (uint32_t i = 0; i < def.item_count; ++i) {
        const int32_t target = def.item_chains[i];
        if (!items[i].enabled || target < 0 || c.def->chain_map[target] < 0) continue;
        Edit e = {i, c.def->chain_map[target], target, 0, 0, 0, 0, 0.0f};
        const ResolvedChain& tc = c.target.chains.chains[target];
        const ResolvedChain& sc = c.source.chains.chains[e.source_chain];
        if (tc.count < 2 || sc.count < 2) continue;
        e.source_axis = best_pole_axis(c.space, c.source.chains, sc);
        e.target_axis = best_pole_axis(c.space, c.target.chains, tc);
        ages_vec3 source_direction, source_pole, direction, pole;
        if (!rest_pole(c.source.chains, sc, e.source_axis, &source_direction, &source_pole) ||
            !rest_pole(c.target.chains, tc, e.target_axis, &direction, &pole))
            continue;
        e.rest_angle = signed_angle(pole, source_pole, direction);
        if (!add_children(c, *d, e, false, true) || !d->edits.push(e)) return false;
    }
    return d->edits.size() != 0;
}

void pole_run(Context& c, void* data, float alpha)
{
    EditData& d = *static_cast<EditData*>(data);
    const auto* items = static_cast<const ages_rt_pole_chain*>(d.items);
    for (uint32_t i = 0; i < d.edits.size(); ++i) {
        const Edit& e = d.edits[i];
        const ages_rt_pole_chain& s = items[e.item];
        const float match = s.align_alpha * alpha;
        const float turn = s.static_angular_offset * alpha;
        const bool matching = match > 1.0e-4f;
        const bool offsetting = anim::absf(turn) > 1.0e-8f;
        if (!matching && !offsetting) continue;
        const ResolvedChain& tc = c.target.chains.chains[e.target_chain];
        const ResolvedChain& sc = c.source.chains.chains[e.source_chain];
        const int32_t* bones = c.target.chains.bones.data() + tc.first;
        ages_vec3 direction, pole;
        if (!pole_of(c.out, bones, tc.count, e.target_axis, &direction, &pole)) continue;
        keep_locals(c, d, e);

        ages_quat delta = anim::quat_identity();
        if (matching) {
            ages_vec3 source_direction, source_pole;
            if (pole_of(c.source_pose, c.source.chains.bones.data() + sc.first, sc.count, e.source_axis,
                        &source_direction, &source_pole)) {
                const float angle =
                    signed_angle(pole, source_pole, direction) - (s.maintain_offset ? e.rest_angle : 0.0f);
                delta = anim::quat_nlerp(delta, dmath::quat_axis_angle(direction, anim::wrap_angle(angle)), match);
            }
        }
        if (offsetting) delta = delta * dmath::quat_axis_angle(direction, turn * handedness_sign(c.space));
        c.out[bones[0]].q = anim::quat_normalize(delta * c.out[bones[0]].q);
        place_children(c, d, e);
    }
}

const float* pole_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_align_pole_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kStretchChainOp = {stretch_create, edit_destroy, nullptr, nullptr, nullptr, stretch_run,
                                nullptr,        nullptr,      nullptr, nullptr, nullptr, nullptr};
const OpType kAlignPoleOp = {pole_create, edit_destroy, nullptr, nullptr, nullptr, pole_run,
                             nullptr,     nullptr,      nullptr, nullptr, nullptr, pole_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
