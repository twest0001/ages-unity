// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Core/CameraRigTransition.cpp,
//             Private/Transitions/DefaultTransitionConditions.cpp, FindTransition in Private/Core/TransientBlendStackCameraNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_camera_epic.h"

namespace {

bool has_tag(const ages_camera_rig* rig, uint32_t tag)
{
    for (uint32_t i = 0; i < rig->tag_count && i < AGES_CAMERA_MAX_TAGS; ++i) {
        if (rig->tags[i] == tag) return true;
    }
    return false;
}

const ages_camera_transition* search(const ages_camera_epic_set* set, uint32_t first, uint32_t count,
                                     const ages_camera_rig* from, const ages_camera_rig* to)
{
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t index = first + i;
        if (index >= set->transition_count) break;
        const ages_camera_transition* t = &set->transitions[index];
        if (t->from_rig != 0 && t->from_rig != from->name) continue;
        if (t->to_rig != 0 && t->to_rig != to->name) continue;
        if (t->from_tag != 0 && !has_tag(from, t->from_tag)) continue;
        if (t->to_tag != 0 && !has_tag(to, t->to_tag)) continue;
        return t;
    }
    return nullptr;
}

}  // namespace

const ages_camera_rig* ages_camera_epic_find_rig(const ages_camera_epic_set* set, uint32_t name)
{
    if (set == nullptr || name == 0) return nullptr;
    for (uint32_t i = 0; i < set->rig_count; ++i) {
        if (set->rigs[i].name == name) return &set->rigs[i];
    }
    return nullptr;
}

const ages_camera_transition* ages_camera_epic_find_transition(const ages_camera_epic_set* from_set,
                                                               const ages_camera_rig* from_rig,
                                                               const ages_camera_epic_set* to_set,
                                                               const ages_camera_rig* to_rig)
{
    if (from_set == nullptr || from_rig == nullptr || to_set == nullptr || to_rig == nullptr) return nullptr;
    const ages_camera_transition* t = search(from_set, from_rig->first_exit, from_rig->exit_count, from_rig, to_rig);
    if (!t) t = search(from_set, from_set->first_shared_transition, from_set->shared_transition_count, from_rig, to_rig);
    if (!t) t = search(to_set, to_rig->first_enter, to_rig->enter_count, from_rig, to_rig);
    if (!t) t = search(to_set, to_set->first_shared_transition, to_set->shared_transition_count, from_rig, to_rig);
    return t;
}
