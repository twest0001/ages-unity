// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassAvoidanceProcessors.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: declarations shared by the two ported files.

#ifndef AGES_CROWD_SIM_STEER_H
#define AGES_CROWD_SIM_STEER_H

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

// AgentRow::steer_flags. The top 24 bits hold the standing action id.
constexpr uint32_t kSteerUpdating = 1u;
constexpr uint32_t kSteerFromMove = 2u;
constexpr uint32_t kSteerFallingBehind = 4u;  // read by follow.cpp

void avoid_moving(const World& w, AgentRow& row, uint32_t slot);
void avoid_standing(const World& w, AgentRow& row, uint32_t slot);

}  // namespace crowd
}  // namespace ages

#endif
