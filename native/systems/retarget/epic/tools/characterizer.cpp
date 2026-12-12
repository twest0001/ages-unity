// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Private/RigEditor/IKRigAutoCharacterizer.cpp
// Original: Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Private/RigEditor/IKRigAutoFBIK.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: matching and adaptation work on bone indices of a cooked skeleton; the
// knee and elbow bend axes come from the reference pose, so they do not depend on
// the bone axes an importer chose. The template's axis is kept for other joints.

#include "epic/tools/characterizer.hpp"

#include <string.h>

#include "ages/core/array.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {

namespace {

constexpr uint32_t kMaxTemplateBones = 128;
constexpr float kMinTemplateScore = 0.1f;
constexpr float kMinExpandSimilarity = 0.9f;
constexpr float kPreferredAngleDegrees = 90.0f;

int compare_names(const char* a, const char* b)
{
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
    while (*a && lower(*a) == lower(*b)) {
        ++a;
        ++b;
    }
    return int(uint8_t(lower(*a))) - int(uint8_t(lower(*b)));
}

// Names without the prefix all of them share, with parent indices.
struct Hierarchy {
    const char** names;
    const int32_t* parents;
    uint32_t count;

    int32_t find(const char* name) const
    {
        if (name)
            for (uint32_t i = 0; i < count; ++i)
                if (compare_names(names[i], name) == 0) return int32_t(i);
        return -1;
    }
    bool is_below(int32_t ancestor, int32_t bone) const
    {
        for (int32_t p = parents[bone]; p >= 0; p = parents[p])
            if (p == ancestor) return true;
        return false;
    }
};

void strip_common_prefix(const char** names, uint32_t count)
{
    if (!count) return;
    const char* first = names[0];
    const char* last = names[0];
    for (uint32_t i = 1; i < count; ++i) {
        if (compare_names(names[i], first) < 0) first = names[i];
        if (compare_names(names[i], last) > 0) last = names[i];
    }
    uint32_t length = 0;
    while (first[length] && first[length] == last[length]) ++length;
    for (uint32_t i = 0; i < count; ++i) names[i] += length;
}

// The bone of `h` named like bone `i` of `of` exists and has a parent of the same name.
void bone_exists(const Hierarchy& of, uint32_t i, const Hierarchy& h, bool* exists, bool* same_parent)
{
    *exists = false;
    *same_parent = false;
    const int32_t other = h.find(of.names[i]);
    if (other < 0) return;
    *exists = true;
    const int32_t self = of.find(of.names[i]);
    const int32_t a = of.parents[self], b = h.parents[other];
    *same_parent = (a < 0 || b < 0) ? a < 0 && b < 0 : compare_names(of.names[a], h.names[b]) == 0;
}

struct Match {
    uint32_t matching;  // bones of the skeleton found in the template with the same parent
    uint32_t missing;   // template bones the skeleton lacks
    float score;
};

Match compare(const Hierarchy& pattern, const Hierarchy& skeleton)
{
    uint32_t missing = 0, different = 0, matching = 0;
    for (uint32_t i = 0; i < pattern.count; ++i) {
        bool exists, same_parent;
        bone_exists(pattern, i, skeleton, &exists, &same_parent);
        if (!exists)
            ++missing;
        else if (!same_parent)
            ++different;
    }
    for (uint32_t i = 0; i < skeleton.count; ++i) {
        bool exists, same_parent;
        bone_exists(skeleton, i, pattern, &exists, &same_parent);
        matching += exists && same_parent;
    }
    const float total = float(pattern.count);
    return Match{matching, missing, ((total - float(missing)) / total + (total - float(different)) / total) * 0.5f};
}

// The template as a hierarchy, in the caller's storage.
Hierarchy template_hierarchy(const SkeletonTemplate& t, const char** names, int32_t* parents)
{
    const uint32_t count = t.bone_count < kMaxTemplateBones ? t.bone_count : kMaxTemplateBones;
    for (uint32_t i = 0; i < count; ++i) {
        names[i] = t.bones[i];
        parents[i] = t.parents[i];
    }
    strip_common_prefix(names, count);
    return Hierarchy{names, parents, count};
}

struct Limb {
    int32_t start, end;
    bool leg;
};

// Grows a spine, neck or tail chain over children whose names continue the series.
int32_t expand_chain(const Hierarchy& h, int32_t end)
{
    for (;;) {
        int32_t best = -1;
        float best_score = -1.0f;
        for (uint32_t i = uint32_t(end) + 1; i < h.count; ++i) {
            if (h.parents[i] != end) continue;
            const float score = name_similarity(h.names[end], h.names[i]);
            if (score > best_score) {
                best = int32_t(i);
                best_score = score;
            }
        }
        if (best_score < kMinExpandSimilarity) return end;
        end = best;
    }
}

void set_preferred_angle(ages_fbik_bone_settings& b, int axis, float sign)
{
    // The angles are listed about x, y, z; x and y turn left-handed.
    b.use_preferred_angles = 1;
    b.preferred_angles[axis] = sign * Space::deg(kPreferredAngleDegrees);
    for (int k = 0; k < 3; ++k)
        if (k != axis) b.limit_type[k] = AGES_FBIK_LIMIT_LOCKED;
}

// Preferred bend turning the segment `from` toward `toward` (both model space)
// about the bone's own axes. False if the two are too close to parallel.
bool bend_from_pose(ages_fbik_bone_settings& b, ages_quat bone_rotation, ages_vec3 from, ages_vec3 toward)
{
    const float length = dmath::length(from);
    if (!(length > 1e-6f)) return false;
    from = from * (1.0f / length);
    if (!(anim::absf(dmath::dot(from, toward)) < 0.9f)) return false;
    const ages_vec3 axis_model = dmath::normalize(anim::quat_to_rotation_vector(anim::quat_from_to(from, toward)));
    const ages_vec3 axis = dmath::quat_rotate(anim::quat_inverse(bone_rotation), axis_model);
    const float c[3] = {axis.x, axis.y, axis.z};  // AGES-AXIS-OK: components about the bone's own axes
    int major = 0;
    for (int k = 1; k < 3; ++k)
        if (anim::absf(c[k]) > anim::absf(c[major])) major = k;
    if (anim::absf(c[major]) >= 0.966f) {  // within 15 degrees of a bone axis: a hinge
        const float direction = c[major] < 0.0f ? -1.0f : 1.0f;
        set_preferred_angle(b, major, major < 2 ? -direction : direction);
        return true;
    }
    float pitch, yaw, roll;
    anim::quat_to_euler_bone_local(dmath::quat_axis_angle(axis, Space::deg(kPreferredAngleDegrees)), &pitch, &yaw,
                                   &roll);
    b.use_preferred_angles = 1;
    b.preferred_angles[0] = roll;
    b.preferred_angles[1] = pitch;
    b.preferred_angles[2] = yaw;
    return true;
}

}  // namespace

ages_result auto_rig(Host host, const anim::SkeletonView& skeleton, const anim::Space& space, AutoRig* out)
{
    memset(out, 0, sizeof *out);
    out->template_index = -1;
    const uint32_t count = skeleton.bone_count;
    if (!count) return AGES_OK;
    Array<const char*> names(host, AGES_MEM_TEMP);
    if (!names.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) names[i] = skeleton.name(i);
    strip_common_prefix(names.data(), count);
    const Hierarchy target = {names.data(), skeleton.parents, count};

    const char* pattern_names[kMaxTemplateBones];
    int32_t pattern_parents[kMaxTemplateBones];
    int32_t best = -1;
    Match best_match = {0, 0, 0.0f};
    for (uint32_t t = 0; t < kSkeletonTemplateCount; ++t) {
        const Match m =
            compare(template_hierarchy(kSkeletonTemplates[t], pattern_names, pattern_parents), target);
        if (m.matching > best_match.matching) {
            best = int32_t(t);
            best_match = m;
        }
    }
    out->score = best_match.score;
    out->missing_bone_count = best_match.missing;
    if (best < 0 || !(best_match.score > kMinTemplateScore)) return AGES_OK;

    const SkeletonTemplate& chosen = kSkeletonTemplates[best];
    const Hierarchy pattern = template_hierarchy(chosen, pattern_names, pattern_parents);
    const int32_t pelvis = target.find(chosen.pelvis);

    uint32_t chain_count = 0, goal_count = 0;
    Limb limbs[4];
    uint32_t limb_count = 0;
    int32_t left_leg = -1, right_leg = -1;
    for (uint32_t c = 0; c < chosen.chain_count && chain_count < AGES_RETARGET_MAX_CHAINS; ++c) {
        const TemplateChain& chain = chosen.chains[c];
        const int32_t first = pattern.find(chain.start), last = pattern.find(chain.end);
        if (first < 0 || last < 0 || (first != last && !pattern.is_below(first, last))) continue;

        // The ends of the template chain that the skeleton has: walk it leaf to root.
        int32_t start = -1, end = -1;
        for (int32_t b = last;; b = pattern.parents[b]) {
            const int32_t found = target.find(pattern.names[b]);
            if (found >= 0) {
                if (end < 0) end = found;
                start = found;
            }
            if (b == first) break;
        }
        if (start < 0 || (start != end && !target.is_below(start, end))) continue;
        if (!strcmp(chain.name, "Spine") || !strcmp(chain.name, "Neck") || !strcmp(chain.name, "Tail"))
            end = expand_chain(target, end);

        bool duplicate = false;
        for (uint32_t k = 0; k < chain_count; ++k) duplicate |= !strcmp(out->chains[k].name, chain.name);
        if (duplicate) continue;
        ages_rig_chain_desc& d = out->chains[chain_count++];
        d.name = chain.name;
        d.start_bone = start;
        d.end_bone = end;
        d.goal = nullptr;
        if (chain.goal && goal_count < AGES_RETARGET_MAX_GOALS) {
            bool exists = false;
            for (uint32_t k = 0; k < goal_count; ++k) exists |= !strcmp(out->goals[k].name, chain.goal);
            if (!exists) out->goals[goal_count++] = ages_rig_goal_desc{chain.goal, end, 0};
            d.goal = chain.goal;
        }
        const bool leg = !strcmp(chain.name, "LeftLeg") || !strcmp(chain.name, "RightLeg");
        const bool arm = !strcmp(chain.name, "LeftArm") || !strcmp(chain.name, "RightArm");
        if ((leg || arm) && limb_count < 4) limbs[limb_count++] = Limb{start, end, leg};
        if (!strcmp(chain.name, "LeftLeg")) left_leg = start;
        if (!strcmp(chain.name, "RightLeg")) right_leg = start;
    }
    if (!chain_count) return AGES_OK;
    out->template_index = best;

    // The character faces the way that puts its right leg on its right.
    ages_vec3 forward = space.forward();
    if (left_leg >= 0 && right_leg >= 0) {
        const ages_vec3 across =
            Transform::from(skeleton.ref_model[right_leg]).t - Transform::from(skeleton.ref_model[left_leg]).t;
        if (dmath::dot(across, space.right()) < 0.0f) forward = forward * -1.0f;
    }

    uint32_t bone_count = 0, excluded_count = 0;
    for (uint32_t s = 0; s < chosen.setting_count; ++s) {
        const TemplateBone& setting = chosen.settings[s];
        const int32_t bone = target.find(setting.bone);
        if (bone < 0) continue;
        if (setting.excluded && excluded_count < kMaxTemplateSettings) out->excluded[excluded_count++] = bone;
        if (!(setting.rotation_stiffness > 0.0f) && !(setting.position_stiffness > 0.0f) && !setting.preferred_axis)
            continue;
        if (bone_count >= kMaxTemplateSettings) continue;
        ages_fbik_bone_settings& b = out->fbik_bones[bone_count++];
        b.bone = bone;
        b.rotation_stiffness = anim::clampf(setting.rotation_stiffness, 0.0f, 1.0f);
        b.position_stiffness = anim::clampf(setting.position_stiffness, 0.0f, 1.0f);
        if (!setting.preferred_axis) continue;

        bool derived = false;
        for (uint32_t l = 0; l < limb_count && !derived; ++l) {
            const Limb& limb = limbs[l];
            if (!target.is_below(limb.start, bone) || !target.is_below(bone, limb.end)) continue;
            const Transform joint = Transform::from(skeleton.ref_model[bone]);
            derived = bend_from_pose(b, joint.q, Transform::from(skeleton.ref_model[limb.end]).t - joint.t,
                                     limb.leg ? forward * -1.0f : forward);
        }
        if (!derived) {
            const int axis = setting.preferred_axis;
            set_preferred_angle(b, (axis < 0 ? -axis : axis) - 1, axis < 0 ? -1.0f : 1.0f);
        }
    }

    ages_fbik_settings& f = out->fbik;
    f.size = sizeof f;
    f.version = AGES_FBIK_SETTINGS_VERSION;
    f.root_bone = pelvis;
    f.iterations = 20;
    f.sub_iterations = 10;
    f.mass_multiplier = 1.0f;
    f.root_behavior = AGES_FBIK_ROOT_FREE;
    f.prepull_position_alpha = 1.0f;
    for (int k = 0; k < 3; ++k) {
        f.prepull_rotation_axis_alpha[k] = 1.0f;
        f.prepull_position_axis_alpha[k] = 1.0f;
    }
    f.pull_chain_alpha = 0.0f;
    f.max_angle = Space::deg(30.0f);
    f.over_relaxation = 1.3f;
    for (uint32_t i = 0; i < goal_count; ++i) out->fbik_goals[i] = ages_fbik_goal_settings{i, 2, 1.0f, 1.0f, 1.0f, 0};
    f.goal_count = goal_count;
    f.goals = out->fbik_goals;
    f.bones = out->fbik_bones;
    f.bone_count = bone_count;
    out->solver = ages_rig_solver_desc{AGES_IK_SOLVER_FULL_BODY, 1, &f};

    ages_rig_desc& d = out->desc;
    d.size = sizeof d;
    d.version = AGES_RIG_DESC_VERSION;
    d.goals = out->goals;
    d.goal_count = goal_count;
    d.chains = out->chains;
    d.chain_count = chain_count;
    d.solvers = &out->solver;
    d.solver_count = pelvis >= 0 && goal_count ? 1 : 0;  // the solver needs a pelvis
    d.retarget_root = pelvis >= 0 ? pelvis : AGES_ANIM_NO_BONE;
    d.excluded_bones = out->excluded;
    d.excluded_count = excluded_count;
    return AGES_OK;
}

}  // namespace retarget
}  // namespace ages
