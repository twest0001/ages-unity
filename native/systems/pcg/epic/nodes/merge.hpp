// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGMergeElement.cpp, Private/Helpers/PCGHelpers.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_PCG_EPIC_NODES_MERGE_HPP
#define AGES_PCG_EPIC_NODES_MERGE_HPP

#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {

PointData* merge_points(TaskCtx& ctx, const PointData* const* inputs, uint32_t n, bool merge_attributes);

}  // namespace nodes
}  // namespace pcg
}  // namespace ages

#endif
