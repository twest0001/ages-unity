// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Public/RigEditor/IKRigAutoCharacterizer.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: templates are constant tables, the result is a rig description instead
// of an editor asset, and knee and elbow bend axes come from the reference pose.

#ifndef AGES_EPIC_CHARACTERIZER_HPP
#define AGES_EPIC_CHARACTERIZER_HPP

#include <stdint.h>

#include "ages/ages_retarget.h"
#include "ages/epic/ages_retarget_defs.h"
#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/space.hpp"

namespace ages {
namespace retarget {

struct TemplateChain {
    const char* name;
    const char* start;
    const char* end;
    const char* goal;  // null without a goal
};

// Full-body solver set-up of one bone.
struct TemplateBone {
    const char* bone;
    float rotation_stiffness;
    float position_stiffness;
    int8_t preferred_axis;  // +-1, +-2, +-3 for +-x, y, z; 0 for none (not a hinge)
    bool excluded;
};

struct SkeletonTemplate {
    const char* id;
    const char* const* bones;
    const int16_t* parents;
    uint32_t bone_count;
    const char* pelvis;
    const char* root;  // null if the template names none
    const TemplateChain* chains;
    uint32_t chain_count;
    const TemplateBone* settings;
    uint32_t setting_count;
};

extern const SkeletonTemplate kSkeletonTemplates[];
extern const uint32_t kSkeletonTemplateCount;

constexpr uint32_t kMaxTemplateSettings = 64;

// A rig built from the closest template. `desc` points into this object.
struct AutoRig {
    int32_t template_index;  // -1: no template fits, `desc` is not filled
    float score;             // 0..1, share of the best template found in the skeleton
    uint32_t missing_bone_count;
    ages_rig_goal_desc goals[AGES_RETARGET_MAX_GOALS];
    ages_rig_chain_desc chains[AGES_RETARGET_MAX_CHAINS];
    ages_fbik_goal_settings fbik_goals[AGES_RETARGET_MAX_GOALS];
    ages_fbik_bone_settings fbik_bones[kMaxTemplateSettings];
    int32_t excluded[kMaxTemplateSettings];
    ages_fbik_settings fbik;
    ages_rig_solver_desc solver;
    ages_rig_desc desc;
};

ages_result auto_rig(Host host, const anim::SkeletonView& skeleton, const anim::Space& space, AutoRig* out);

}  // namespace retarget
}  // namespace ages

#endif
