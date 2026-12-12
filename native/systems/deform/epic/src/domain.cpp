// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusDataDomain.cpp,
//           Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusDataTypeRegistry.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Value types (a fixed table instead of a type registry) and data domains (an
// expression over the mesh dimensions; "" is the singleton).

#include "ages/epic/ages_deform_compile.h"
#include "ages/epic/ages_deform_epic.h"

namespace ages {
namespace deform {
namespace epic {
namespace {

struct TypeInfo {
    const char* hlsl;
    uint32_t size;
    bool integer;
};
// Indexed by AGES_DEFORM_TYPE_*.
const TypeInfo kTypes[] = {
    {"", 0, false},         {"uint", 4, true},      {"float", 4, false},     {"float2", 8, false},
    {"float3", 12, false},  {"float4", 16, false},  {"int", 4, true},        {"int2", 8, true},
    {"int3", 12, true},     {"int4", 16, true},     {"uint", 4, true},       {"uint2", 8, true},
    {"uint3", 12, true},    {"uint4", 16, true},    {"float3x4", 48, false}, {"float4x4", 64, false},
};
static_assert(sizeof(kTypes) / sizeof(kTypes[0]) == AGES_DEFORM_TYPE_FLOAT4X4 + 1, "one entry per type");

const char* const kDimensions[DIM_COUNT] = {"Vertex", "Triangle", "Bone", "UVChannel", "Morph"};

}  // namespace

bool type_is_valid(int32_t type) { return type > AGES_DEFORM_TYPE_NONE && type <= AGES_DEFORM_TYPE_FLOAT4X4; }
uint32_t type_size(int32_t type) { return type_is_valid(type) ? kTypes[type].size : 0u; }
const char* type_hlsl(int32_t type) { return type_is_valid(type) ? kTypes[type].hlsl : ""; }
bool type_is_integer(int32_t type) { return type_is_valid(type) && kTypes[type].integer; }

ages_result domain_parse(const char* text, uint32_t length, Array<ExprOp>& ops, ExprRange* out)
{
    out->first = ops.size();
    out->count = 0;
    const ages_result r = expr_parse(text, length, kDimensions, DIM_COUNT, ops, nullptr);
    if (r != AGES_OK) return r;
    out->count = ops.size() - out->first;
    return AGES_OK;
}

bool domain_equal(const Array<ExprOp>& ops, ExprRange a, ExprRange b)
{
    if (a.count != b.count) return false;
    for (uint32_t i = 0; i < a.count; ++i) {
        const ExprOp& x = ops[a.first + i];
        const ExprOp& y = ops[b.first + i];
        if (x.op != y.op || x.value != y.value) return false;
    }
    return true;
}

}  // namespace epic
}  // namespace deform
}  // namespace ages
