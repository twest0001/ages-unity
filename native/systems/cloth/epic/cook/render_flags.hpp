// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/SkeletalMeshTypes.h (FMeshToMeshVertData::Padding, layout as
//   given in ages/cloth/mesh.hpp)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Bits of MeshToMeshVertData::padding in a render binding (RMAP): the tangent
// handedness deform_range writes to w. 0 in LOD transition data.
#ifndef AGES_CLOTH_RENDER_FLAGS_HPP
#define AGES_CLOTH_RENDER_FLAGS_HPP

#include <stdint.h>

namespace ages {
namespace cloth {

constexpr uint32_t kRenderTangentNegative = 1u;  // tangent w is -1
constexpr uint32_t kRenderTangentAbsent = 2u;    // cooked without tangents: deform_range writes none

}  // namespace cloth
}  // namespace ages

#endif
