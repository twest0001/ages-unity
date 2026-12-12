// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Core/CameraEvaluationContextStack.cpp,
//             Private/Directors/{PriorityQueue,Single}CameraDirector.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_camera_epic.h"

namespace {

bool context_has_tag(const ages_camera_epic_context* c, uint32_t tag)
{
    for (uint32_t i = 0; i < c->tag_count && i < AGES_CAMERA_MAX_TAGS; ++i) {
        if (c->tags[i] == tag) return true;
    }
    return false;
}

}  // namespace

const ages_camera_epic_variable* ages_camera_epic_find_variable(const ages_camera_epic_context* context,
                                                                const ages_camera_epic_variable* view_variables,
                                                                uint32_t view_variable_count, uint32_t id)
{
    if (context != nullptr) {
        for (uint32_t i = 0; i < context->variable_count; ++i) {
            if (context->variables[i].id == id) return &context->variables[i];
        }
    }
    for (uint32_t i = 0; i < view_variable_count; ++i) {
        if (view_variables[i].id == id) return &view_variables[i];
    }
    return nullptr;
}

uint32_t ages_camera_epic_director_select(const ages_camera_epic_set* set, const ages_camera_epic_context* context,
                                          const ages_camera_epic_variable* view_variables, uint32_t view_variable_count)
{
    if (set == nullptr || context == nullptr) return 0;
    uint32_t rig = set->default_rig;
    int32_t best = 0;
    bool found = false;
    for (uint32_t i = 0; i < set->rule_count; ++i) {
        const ages_camera_rule* r = &set->rules[i];
        if (r->required_tag != 0 && !context_has_tag(context, r->required_tag)) continue;
        if (r->blocked_tag != 0 && context_has_tag(context, r->blocked_tag)) continue;
        if (r->variable != 0) {
            const ages_camera_epic_variable* v =
                ages_camera_epic_find_variable(context, view_variables, view_variable_count, r->variable);
            if (v == nullptr || v->value[0] == 0.0f) continue;
        }
        if (!found || r->priority > best) {  // first listed wins a tie
            found = true;
            best = r->priority;
            rig = r->rig;
        }
    }
    return rig;
}

int32_t ages_camera_epic_pick_context(const ages_camera_epic_context* contexts, uint32_t count)
{
    int32_t winner = -1;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_camera_epic_context* c = &contexts[i];
        if (c->flags & AGES_CAMERA_CONTEXT_DISABLED) continue;
        if (winner < 0 || c->priority > contexts[winner].priority ||
            (c->priority == contexts[winner].priority && c->order > contexts[winner].order)) {
            winner = static_cast<int32_t>(i);
        }
    }
    return winner;
}
