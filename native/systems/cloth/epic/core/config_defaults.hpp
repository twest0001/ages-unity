// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothConfig.h,
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothConfig.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The 5.9 property defaults of UChaosClothConfig and UChaosClothSharedSimConfig.
#ifndef AGES_CLOTH_CONFIG_DEFAULTS_HPP
#define AGES_CLOTH_CONFIG_DEFAULTS_HPP

#include "ages/epic/ages_cloth_config.h"

namespace ages {
namespace cloth {

// Every field but size, version and gravity. Lengths are in UE units (cm); the
// caller converts them to host units and supplies gravity along the host's up.
void config_defaults_ue(ages_cloth_config& out);

}  // namespace cloth
}  // namespace ages

#endif
