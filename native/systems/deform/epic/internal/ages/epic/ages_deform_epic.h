// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Public/OptimusExpressionEvaluator.h,
//           Engine/Source/Runtime/Engine/Private/Rendering/SkeletalMeshHalfEdgeBuffer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Count and domain expressions: operators + - * / % ** // and unary minus,
// divide, floor-divide and modulo by zero give 0, and the functions
// clamp min max abs round ceil floor sin cos tan asin acos atan sqrt isqrt log
// exp pi() e().
#pragma once

#include "src/internal/ages_deform_model.h"

namespace ages {
namespace deform {
namespace epic {

struct ExprError {
    uint32_t begin;  // byte range in the expression text
    uint32_t end;
    char message[80];
};

// Appends bytecode to `ops`. `names` are the variables the expression may use;
// a CONSTANT-variable op stores the index into `names`. On failure `ops` is
// left as it was and AGES_ERR_INVALID_ARG is returned.
ages_result expr_parse(const char* text, uint32_t length, const char* const* names, uint32_t name_count,
                       Array<ExprOp>& ops, ExprError* out_error);

// `values` holds one float per name. Never fails: a malformed range gives 0.
float expr_eval(const ExprOp* ops, uint32_t count, const float* values, uint32_t value_count);

// ---- mesh topology (topology.cpp) --------------------------------------------
// `rep[v]` is the lowest vertex index at the same position as v.
// Half edge e is corner e % 3 of triangle e / 3. `vertex_edge` holds
// vertex_count entries (-1 for an unused vertex), `twins` index_count entries.
bool build_half_edges(Host host, const uint32_t* rep, uint32_t vertex_count, const uint32_t* indices,
                      uint32_t index_count, int32_t* vertex_edge, int32_t* twins);
// 12 ascending neighbour slots per vertex, 0xFFFFFFFF = none. `dropped` counts
// connections that did not fit.
void build_neighbours(const uint32_t* rep, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
                      uint32_t* out, uint32_t* dropped);

}  // namespace epic
}  // namespace deform
}  // namespace ages
