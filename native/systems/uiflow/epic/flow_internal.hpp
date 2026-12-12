// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/{CommonActivatableWidget.cpp,Widgets/CommonActivatableWidgetContainer.cpp,Input/UIActionRouterTypes.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Functions shared by the flow_*.cpp files and the plugin (track A).
#ifndef AGES_UIFLOW_FLOW_INTERNAL_HPP
#define AGES_UIFLOW_FLOW_INTERNAL_HPP

#include "ages/epic/ages_uiflow_epic.h"

namespace ages {
namespace uiflow {

// Queue an event about a screen (its layer is filled in).
void emit_screen(Context& ctx, Player& player, int32_t type, uint64_t screen);

// flow_tree.cpp
void activate(Context& ctx, Player& player, uint64_t screen);
// Deactivate and tell the screen's layer, which may close (pop) it.
void deactivate(Context& ctx, Player& player, uint64_t screen);
// Deactivate without the layer reacting.
void deactivate_quiet(Context& ctx, Player& player, uint64_t screen);
ages_result attach(Context& ctx, Player& player, uint64_t parent, uint64_t child);
ages_result detach(Context& ctx, Player& player, uint64_t child);
// Take a screen out of everything and free its id.
void destroy_screen(Context& ctx, Player& player, uint64_t screen);
// Recompute the active root, the leaf and the input config; queue what changed.
void refresh(Context& ctx, Player& player);

// flow_container.cpp
void container_screen_deactivated(Context& ctx, Player& player, uint64_t screen);
ages_result layer_push(Context& ctx, Player& player, Layer& layer, uint64_t screen);
ages_result layer_remove(Context& ctx, Player& player, Layer& layer, uint64_t screen);
ages_result layer_set_root(Context& ctx, Player& player, Layer& layer, uint64_t screen);
// Release every screen at once (no transition); keep_root keeps the root screen.
void layer_release_all(Context& ctx, Player& player, Layer& layer, bool keep_root);
// The screen is being destroyed: drop every reference the layer holds.
void layer_forget(Context& ctx, Player& player, Layer& layer, uint64_t screen);
void layer_tick(Context& ctx, Player& player, Layer& layer, float dt);

}  // namespace uiflow
}  // namespace ages

#endif
