// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableSampler.cpp
//           Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableSampler.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See sampler.cpp.
#ifndef AGES_AM_EPIC_TABLE_SAMPLER_HPP
#define AGES_AM_EPIC_TABLE_SAMPLER_HPP

#include <stdint.h>

#include "ages/ages_audiomod.h"

namespace ages {
namespace am {

/* `render` is already validated; `table` holds `count` > 0 samples. */
void table_sample(const float* table, uint32_t count, const ages_am_table_render& render);

} // namespace am
} // namespace ages

#endif
