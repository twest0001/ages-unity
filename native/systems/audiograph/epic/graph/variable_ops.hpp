// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Public/MetasoundVariableNodes.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Private/MetasoundVariableNodes.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Public/MetasoundVariable.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: see variable_ops.cpp.
#ifndef AGES_AG_EPIC_VARIABLE_OPS_HPP
#define AGES_AG_EPIC_VARIABLE_OPS_HPP

#include "src/ag_op.hpp"

namespace ages {
namespace ag {

// What the plan builder needs to know about a node whose op is one of these.
constexpr int32_t kVarNone = 0;
constexpr int32_t kVarSet = 1;
constexpr int32_t kVarGet = 2;
constexpr int32_t kVarGetDelayed = 3;

// kVar* for an op of the catalogue; *out_type is the variable type it works on.
int32_t variable_op_role(const OpDesc& op, int32_t* out_type);

extern const OpDesc* const g_variable_ops[];
extern const uint32_t g_variable_op_count;

} // namespace ag
} // namespace ages

#endif
