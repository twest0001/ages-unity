// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/FKChainsOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: no containers; global scale and short-length thresholds use the
// host's axes and units; an unreachable fallback in the spline search returns
// the projected point.

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct FkPair {
    int32_t source_chain;
    int32_t target_chain;
    ages_rt_fk_chain settings;
    uint32_t cache_first;
    uint32_t inter_first;
    uint32_t inter_count;
};

struct FkData {
    Array<FkPair> pairs;
    // Per bone of every pair's target chain: the equivalent source bone.
    Array<int32_t> cache_source;
    Array<ages_quat> cache_from_to;
    Array<float> cache_source_length;
    Array<float> cache_target_length;
    // Unretargeted bones between a chain and the pelvis, root-most first.
    Array<int32_t> intermediates;
    Array<Transform> intermediate_local;
    // Unretargeted descendants of chain bones, parents before children.
    Array<int32_t> children;
    Array<Transform> child_local;
    Array<ages_vec3> spline;
};

ages_vec3 normalized(ages_vec3 v) { return dmath::normalize(v); }

ages_quat from_to(ages_vec3 a, ages_vec3 b)
{
    if (dmath::length_sq(a) <= 0.0f || dmath::length_sq(b) <= 0.0f) return ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    return anim::quat_from_to(a, b);
}

bool create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    FkData* d = host.create<FkData>();
    if (!d) return false;
    *data = d;
    d->pairs.init(host, AGES_MEM_STATE);
    d->cache_source.init(host, AGES_MEM_STATE);
    d->cache_from_to.init(host, AGES_MEM_STATE);
    d->cache_source_length.init(host, AGES_MEM_STATE);
    d->cache_target_length.init(host, AGES_MEM_STATE);
    d->intermediates.init(host, AGES_MEM_STATE);
    d->intermediate_local.init(host, AGES_MEM_STATE);
    d->children.init(host, AGES_MEM_STATE);
    d->child_local.init(host, AGES_MEM_STATE);
    d->spline.init(host, AGES_MEM_STATE);

    const ChainSet& source = c.source.chains;
    const ChainSet& target = c.target.chains;
    const auto* items = static_cast<const ages_rt_fk_chain*>(def.items);
    for (uint32_t t = 0; t < target.chains.size(); ++t) {
        const int32_t s = c.def->chain_map[t];
        if (s < 0) continue;
        FkPair pair = {};
        pair.source_chain = s;
        pair.target_chain = int32_t(t);
        pair.settings.enabled = 1;
        pair.settings.rotation_mode = AGES_RT_FK_ROT_INTERPOLATED;
        pair.settings.rotation_alpha = 1.0f;
        pair.settings.translation_mode = AGES_RT_FK_POS_NONE;
        pair.settings.translation_alpha = 1.0f;
        for (uint32_t i = 0; i < def.item_count; ++i)
            if (def.item_chains[i] == int32_t(t)) pair.settings = items[i];
        // Chains nearer the root are decoded first.
        uint32_t at = 0;
        const int32_t start = target.bones[target.chains[t].first];
        while (at < d->pairs.size() && target.bones[target.chains[d->pairs[at].target_chain].first] <= start) ++at;
        if (!d->pairs.insert(at, pair)) return false;
    }
    if (d->pairs.size() == 0) return false;

    const float shortest = c.space.cm(1.0e-4f);
    uint32_t spline = 0;
    for (uint32_t p = 0; p < d->pairs.size(); ++p) {
        FkPair& pair = d->pairs[p];
        const ResolvedChain& sc = source.chains[pair.source_chain];
        const ResolvedChain& tc = target.chains[pair.target_chain];
        if (sc.count > spline) spline = sc.count;
        pair.cache_first = d->cache_source.size();
        for (uint32_t k = 0; k < tc.count; ++k) {
            const uint32_t e = sc.count == tc.count ? k
                                                    : chain_closest_to_param(&source.params[sc.first], sc.count,
                                                                             target.params[tc.first + k]);
            const int32_t sb = source.bones[sc.first + e];
            const int32_t tb = target.bones[tc.first + k];
            const ages_vec3 source_offset =
                c.source.ref_global[sb].t - parent_global(c.source.skeleton(), c.source.ref_global.data(), sb).t;
            const ages_vec3 target_offset =
                c.target.ref_global[tb].t - parent_global(c.target.skeleton(), c.target.ref_global.data(), tb).t;
            if (!d->cache_source.push(sb) ||
                !d->cache_from_to.push(from_to(normalized(source_offset), normalized(target_offset))) ||
                !d->cache_source_length.push(anim::maxf(shortest, dmath::length(source_offset))) ||
                !d->cache_target_length.push(anim::maxf(shortest, dmath::length(target_offset))))
                return false;
        }
    }
    return d->spline.resize(spline);
}

void destroy(Host host, void* data) { host.destroy(static_cast<FkData*>(data)); }

void collect(const Context& c, const void* data, uint8_t* retargeted)
{
    const FkData& d = *static_cast<const FkData*>(data);
    const ChainSet& target = c.target.chains;
    for (uint32_t p = 0; p < d.pairs.size(); ++p) {
        const ResolvedChain& tc = target.chains[d.pairs[p].target_chain];
        for (uint32_t k = 0; k < tc.count; ++k) retargeted[target.bones[tc.first + k]] = 1;
    }
}

bool post_init(Context& c, void* data)
{
    FkData& d = *static_cast<FkData*>(data);
    const ChainSet& target = c.target.chains;
    const int32_t* parents = c.target.parents();
    const uint32_t bones = c.target.bone_count();
    const int32_t pelvis = c.target.pelvis;

    // mark: 1 = a chain bone of this op or the pelvis, 2 = below a chain bone.
    uint8_t* mark = c.mark.data();
    for (uint32_t b = 0; b < bones; ++b) mark[b] = 0;
    collect(c, data, mark);
    for (uint32_t b = 0; b < bones; ++b) {
        const int32_t p = parents[b];
        const bool below = p >= 0 && (mark[p] & 3) != 0;
        if (below) mark[b] |= 2;
        if (below && !(mark[b] & 1) && int32_t(b) != pelvis && !d.children.push(int32_t(b))) return false;
    }

    for (uint32_t p = 0; p < d.pairs.size(); ++p) {
        FkPair& pair = d.pairs[p];
        pair.inter_first = d.intermediates.size();
        int32_t bone = parents[target.bones[target.chains[pair.target_chain].first]];
        while (bone >= 0 && bone != pelvis && !c.retargeted[bone]) {
            if (!d.intermediates.insert(pair.inter_first, bone)) return false;
            bone = parents[bone];
        }
        pair.inter_count = d.intermediates.size() - pair.inter_first;
    }
    return d.intermediate_local.resize(d.intermediates.size()) && d.child_local.resize(d.children.size());
}

void encode_source(Context& c, uint32_t chain_index)
{
    ChainSet& source = c.source.chains;
    const ResolvedChain& sc = source.chains[chain_index];
    for (uint32_t k = sc.first; k < sc.first + sc.count; ++k) {
        const int32_t bone = source.bones[k];
        source.global[k] = c.source_pose[bone];
        const int32_t parent = c.source.parents()[bone];
        source.local[k] = parent < 0 ? c.source_pose[bone] : c.source_pose[bone].relative_to(c.source_pose[parent]);
    }
}

ages_vec3 spline_point(const ages_vec3* points, uint32_t count, uint32_t index, float alpha)
{
    if (index + 1 >= count) {
        // Past the end: `alpha` is a distance along the last segment.
        return points[count - 1] + normalized(points[count - 1] - points[count - 2]) * alpha;
    }
    return dmath::lerp(points[index], points[index + 1], alpha);
}

// The point on the ray that is `distance` away from `point`.
ages_vec3 point_on_ray(ages_vec3 start, ages_vec3 direction, ages_vec3 point, float distance)
{
    const ages_vec3 projected = start + direction * dmath::dot(point - start, direction);
    const float off = dmath::distance(projected, point);
    if (off >= distance) return projected;
    return projected + direction * dmath::sqrt(distance * distance - off * off);
}

void spline_advance(const ages_vec3* points, uint32_t count, float distance, uint32_t& index, float& alpha)
{
    const ages_vec3 origin = spline_point(points, count, index, alpha);
    for (uint32_t i = index; i + 1 < count; ++i) {
        const ages_vec3 end = points[i + 1];
        if (dmath::distance(end, origin) < distance) continue;
        const ages_vec3 start = points[i];
        const float length = dmath::distance(end, start);
        const ages_vec3 p = point_on_ray(start, normalized(end - start), origin, distance);
        index = i;
        alpha = length > 0.0f ? dmath::distance(p, start) / length : 0.0f;
        return;
    }
    const ages_vec3 last = points[count - 1];
    const ages_vec3 p = point_on_ray(last, normalized(last - points[count - 2]), origin, distance);
    alpha = dmath::distance(p, last);
    index = count - 1;
}

// Aim each target bone at the source chain's shape, keeping target bone lengths.
void match_chain(Context& c, FkData& d, const FkPair& pair, bool scale_source)
{
    const ChainSet& source = c.source.chains;
    const ChainSet& target = c.target.chains;
    const ResolvedChain& sc = source.chains[pair.source_chain];
    const ResolvedChain& tc = target.chains[pair.target_chain];
    if (tc.count < 3 || sc.count < 3) return;
    Transform* out = c.out;
    const int32_t* bones = &target.bones[tc.first];
    const ages_vec3 origin = out[bones[0]].t;
    ages_vec3* spline = d.spline.data();
    const ages_vec3 offset = origin - source.global[sc.first].t;
    for (uint32_t i = 0; i < sc.count; ++i) spline[i] = source.global[sc.first + i].t + offset;

    if (scale_source) {
        float target_length = 0.0f;
        for (uint32_t i = 1; i < tc.count; ++i) target_length += dmath::distance(out[bones[i - 1]].t, out[bones[i]].t);
        const float source_length = chain_length(&source.global[sc.first], sc.count);
        const float factor = target_length < c.space.cm(1.0e-4f) ? 1.0f : source_length / target_length;
        for (uint32_t i = 0; i < sc.count; ++i) spline[i] = origin + (spline[i] - origin) * factor;
    }

    uint32_t index = 0;
    float alpha = 0.0f;
    for (uint32_t i = 0; i + 1 < tc.count; ++i) {
        const int32_t bone = bones[i];
        const ages_vec3 start = out[bone].t;
        const ages_vec3 end = out[bones[i + 1]].t;
        const ages_vec3 end_local = out[bone].inverse_transform_position(end);
        spline_advance(spline, sc.count, dmath::distance(end, start), index, alpha);
        const ages_vec3 aim = normalized(spline_point(spline, sc.count, index, alpha) - start);
        out[bone].q = anim::quat_normalize(from_to(normalized(end - start), aim) * out[bone].q);
        const ages_vec3 delta = out[bone].transform_position(end_local) - end;
        for (uint32_t k = i + 1; k < tc.count; ++k) out[bones[k]].t = out[bones[k]].t + delta;
    }
}

void blend_by_alpha(Context& c, const FkPair& pair)
{
    const float rotation = pair.settings.rotation_alpha;
    const float translation = pair.settings.translation_alpha;
    if (anim::absf(rotation - 1.0f) <= 1.0e-8f && anim::absf(translation - 1.0f) <= 1.0e-8f) return;
    ChainSet& target = c.target.chains;
    const ResolvedChain& tc = target.chains[pair.target_chain];
    const anim::SkeletonView& skeleton = c.target.skeleton();
    for (uint32_t k = tc.first; k < tc.first + tc.count; ++k) {
        const int32_t bone = target.bones[k];
        target.local[k] = c.out[bone].relative_to(parent_global(skeleton, c.out, bone));
    }
    for (uint32_t k = tc.first; k < tc.first + tc.count; ++k) {
        Transform& local = target.local[k];
        const Transform& ref = target.ref_local[k];
        local.t = dmath::lerp(ref.t, local.t, translation);
        local.q = anim::quat_nlerp(ref.q, local.q, rotation);
        const int32_t bone = target.bones[k];
        c.out[bone] = local * parent_global(skeleton, c.out, bone);
    }
}

void decode(Context& c, FkData& d, const FkPair& pair)
{
    ChainSet& source = c.source.chains;
    const ChainSet& target = c.target.chains;
    const ResolvedChain& sc = source.chains[pair.source_chain];
    const ResolvedChain& tc = target.chains[pair.target_chain];
    const anim::SkeletonView& skeleton = c.target.skeleton();
    Transform* out = c.out;

    for (uint32_t i = pair.inter_first; i < pair.inter_first + pair.inter_count; ++i) {
        const int32_t bone = d.intermediates[i];
        out[bone] = d.intermediate_local[i] * parent_global(skeleton, out, bone);
    }

    // Move the source chain under the target chain's parent.
    const Transform chain_parent_now = sc.parent < 0 ? Transform() : c.source_pose[sc.parent];
    const Transform delta = sc.parent_initial.relative_to(tc.parent_initial);
    const Transform parent_transform = delta * (tc.parent < 0 ? Transform() : out[tc.parent]);
    source.global[sc.first] = source.local[sc.first] * parent_transform;
    for (uint32_t k = sc.first + 1; k < sc.first + sc.count; ++k)
        source.global[k] = source.local[k] * source.global[k - 1];

    const int32_t* bones = &target.bones[tc.first];
    if (!pair.settings.enabled) {
        for (uint32_t k = 0; k < tc.count; ++k)
            out[bones[k]] = target.ref_local[tc.first + k] * parent_global(skeleton, out, bones[k]);
        return;
    }

    const float* source_params = &source.params[sc.first];
    const Transform* source_global = &source.global[sc.first];
    const Transform* source_ref = &source.ref_global[sc.first];
    const int32_t mode = pair.settings.rotation_mode;

    for (uint32_t k = 0; k < tc.count; ++k) {
        const int32_t bone = bones[k];
        const float param = target.params[tc.first + k];
        const Transform parent = parent_global(skeleton, out, bone);
        const Transform& target_ref = target.ref_global[tc.first + k];
        const Transform& target_ref_local = target.ref_local[tc.first + k];

        Transform current, initial;
        ages_quat rotation;
        if (mode == AGES_RT_FK_ROT_COPY_LOCAL) {
            const uint32_t s = chain_closest_to_param(source_params, sc.count, param);
            current = source_global[s];
            initial = source_ref[s];
            const ages_quat local_delta =
                source.local[sc.first + s].q * anim::quat_inverse(source.ref_local[sc.first + s].q);
            rotation = parent.q * (local_delta * target_ref_local.q);
        } else {
            switch (mode) {
            case AGES_RT_FK_ROT_ONE_TO_ONE: {
                const uint32_t s = k < sc.count ? k : sc.count - 1;
                current = source_global[s];
                initial = source_ref[s];
                break;
            }
            case AGES_RT_FK_ROT_ONE_TO_ONE_REVERSED: {
                const uint32_t target_start = tc.count > sc.count ? tc.count - sc.count : 0;
                const uint32_t source_start = sc.count > tc.count ? sc.count - tc.count : 0;
                if (k < target_start) {
                    current = initial = source_ref[0];
                } else {
                    current = source_global[source_start + (k - target_start)];
                    initial = source_ref[source_start + (k - target_start)];
                }
                break;
            }
            case AGES_RT_FK_ROT_NONE:
                initial = source_ref[0];
                current = source.ref_local[sc.first] * chain_parent_now;
                break;
            default:  // interpolated and the chain matching modes
                current = chain_at_param(source_params, source_global, sc.count, param);
                initial = chain_at_param(source_params, source_ref, sc.count, param);
                break;
            }
            rotation = (current.q * anim::quat_inverse(initial.q)) * target_ref.q;
        }
        rotation = anim::quat_normalize(rotation);

        const ages_vec3 local_offset = c.target.ref_local[bone].t;
        ages_vec3 position = parent.transform_position(local_offset);
        switch (pair.settings.translation_mode) {
        case AGES_RT_FK_POS_GLOBALLY_SCALED:
            position = scale_horizontal_vertical(c.space, current.t,
                                                 c.pelvis.scale_factor * c.pelvis.scale_horizontal,
                                                 c.pelvis.scale_factor * c.pelvis.scale_vertical);
            break;
        case AGES_RT_FK_POS_ABSOLUTE: position = current.t; break;
        case AGES_RT_FK_POS_STRETCH_UNIFORM: {
            if (k == 0) break;
            const float initial_length = chain_length(source_ref, sc.count);
            const float current_length = chain_length(source_global, sc.count);
            const float ratio = initial_length < c.space.cm(1.0e-4f) ? 1.0f : current_length / initial_length;
            position = parent.transform_position(local_offset * ratio);
            break;
        }
        case AGES_RT_FK_POS_STRETCH_NONUNIFORM: {
            float ratio = 1.0f;
            if (sc.count > 1 && param >= 1.0e-4f) {
                uint32_t a, b;
                if (param > 1.0f - 1.0e-4f) {
                    a = sc.count - 2;
                    b = sc.count - 1;
                } else {
                    const uint32_t closest = chain_closest_to_param(source_params, sc.count, param);
                    a = closest == 0 ? 0 : closest - 1;
                    b = closest == 0 ? 1 : closest;
                }
                const float initial_length = dmath::distance(source_ref[a].t, source_ref[b].t);
                const float current_length = dmath::distance(source_global[a].t, source_global[b].t);
                if (initial_length >= c.space.cm(1.0e-4f)) ratio = current_length / initial_length;
            }
            position = parent.transform_position(local_offset * ratio);
            break;
        }
        case AGES_RT_FK_POS_ORIENT_AND_SCALE: {
            const uint32_t cache = pair.cache_first + k;
            const int32_t sb = d.cache_source[cache];
            const float source_ref_length = d.cache_source_length[cache];
            const float target_ref_length = d.cache_target_length[cache];
            const ages_vec3 translation =
                c.source_pose[sb].t - parent_global(c.source.skeleton(), c.source_pose, sb).t;
            const float length = dmath::length(translation);
            const ages_vec3 direction = normalized(translation);
            const float threshold = c.space.cm(0.1f);
            ages_vec3 offset;
            if (target_ref_length <= threshold || source_ref_length <= threshold) {
                offset = (parent.transform_position(local_offset) - parent.t) +
                         direction * (length - source_ref_length);
            } else {
                offset = direction * (target_ref_length * (length / source_ref_length));
                const ages_quat turn = (d.cache_from_to[cache] * rotation) * anim::quat_inverse(rotation);
                offset = turn * offset;
            }
            position = parent.t + offset;
            break;
        }
        default: break;
        }

        const ages_vec3 scale = current.s + (target_ref.s - initial.s);
        out[bone] = Transform(rotation, position, scale);
    }

    if (mode == AGES_RT_FK_ROT_MATCH_CHAIN || mode == AGES_RT_FK_ROT_MATCH_SCALED_CHAIN)
        match_chain(c, d, pair, mode == AGES_RT_FK_ROT_MATCH_SCALED_CHAIN);
    blend_by_alpha(c, pair);
}

void run(Context& c, void* data, float)
{
    FkData& d = *static_cast<FkData*>(data);
    const anim::SkeletonView& skeleton = c.target.skeleton();
    for (uint32_t i = 0; i < d.intermediates.size(); ++i) {
        const int32_t bone = d.intermediates[i];
        d.intermediate_local[i] = c.out[bone].relative_to(parent_global(skeleton, c.out, bone));
    }
    for (uint32_t i = 0; i < d.children.size(); ++i) {
        const int32_t bone = d.children[i];
        d.child_local[i] = c.out[bone].relative_to(parent_global(skeleton, c.out, bone));
    }
    for (uint32_t p = 0; p < d.pairs.size(); ++p) {
        encode_source(c, uint32_t(d.pairs[p].source_chain));
        decode(c, d, d.pairs[p]);
    }
    for (uint32_t i = 0; i < d.children.size(); ++i) {
        const int32_t bone = d.children[i];
        c.out[bone] = d.child_local[i] * parent_global(skeleton, c.out, bone);
    }
}

}  // namespace

const OpType kFkChainsOp = {create,  destroy, collect, post_init, nullptr, run,
                            nullptr, nullptr, nullptr, nullptr,   nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
