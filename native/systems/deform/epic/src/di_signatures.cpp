// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/DataInterfaces/
//           OptimusDataInterface{SkinnedMesh,Skeleton,MorphTarget,SkinWeightsAsVertexMask,DuplicateVertices,
//           Connectivity,HalfEdge,RawBuffer,SkinnedMeshWrite,Scene,SceneComponent}.cpp (function names and signatures)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The table in docs/systems/deform/tracks/COMMON.md as data. The templates
// (hlsl/di_*.hlsl) implement these functions and declare these resources.

#include <string.h>

#include "ages/epic/ages_deform_compile.h"

namespace ages {
namespace deform {
namespace epic {
namespace {

#define AGES_COUNT(a) static_cast<uint32_t>(sizeof(a) / sizeof((a)[0]))
#define AGES_NUM_VERTICES {"NumVertices", "uint", CONST_COUNT, DIM_VERTEX}
#define AGES_READ_NUM_VERTICES {"ReadNumVertices", "uint", "", ""}

const DiFunction kMeshFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadNumTriangles", "uint", "", ""},
    {"ReadNumUVChannels", "uint", "", ""},
    {"ReadIndexBuffer", "uint", "uint Index", "Index"},
    {"ReadPosition", "float3", "uint VertexIndex", "VertexIndex"},
    {"ReadTangentX", "float4", "uint VertexIndex", "VertexIndex"},
    {"ReadTangentZ", "float4", "uint VertexIndex", "VertexIndex"},
    {"ReadUV", "float2", "uint VertexIndex, uint UVChannelIndex", "VertexIndex, UVChannelIndex"},
    {"ReadColor", "float4", "uint VertexIndex", "VertexIndex"},
};
const DiResource kMeshResources[] = {
    {"Positions", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_POSITIONS, 12},
    {"Tangents", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_TANGENTS, 16},
    {"UVs", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_UVS, 8},
    {"Colors", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_COLORS, 4},
    {"Indices", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_INDICES, 4},
};
const DiConstant kMeshConstants[] = {
    AGES_NUM_VERTICES,
    {"NumTriangles", "uint", CONST_COUNT, DIM_TRIANGLE},
    {"NumUVChannels", "uint", CONST_COUNT, DIM_UVCHANNEL},
};

const DiFunction kSkinFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadNumBones", "uint", "uint VertexIndex", "VertexIndex"},
    {"ReadBoneMatrix", "float3x4", "uint VertexIndex, uint BoneIndex", "VertexIndex, BoneIndex"},
    {"ReadBoneWeight", "float", "uint VertexIndex, uint BoneIndex", "VertexIndex, BoneIndex"},
    {"ReadWeightedBoneMatrix", "float3x4", "uint VertexIndex", "VertexIndex"},
};
const DiResource kSkinResources[] = {
    {"Influences", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_INFLUENCES, 8},
    {"Bones", AGES_DEFORM_BIND_BONES, 0, 16},
};
const DiConstant kSkinConstants[] = {
    AGES_NUM_VERTICES,
    {"NumBones", "uint", CONST_COUNT, DIM_BONE},
    {"NumInfluences", "uint", CONST_INFLUENCES, 0},
};

const DiFunction kMorphFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadDeltaPosition", "float3", "uint VertexIndex", "VertexIndex"},
    {"ReadDeltaNormal", "float3", "uint VertexIndex", "VertexIndex"},
};
const DiResource kMorphResources[] = {
    {"Ranges", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_MORPH_RANGES, 8},
    {"Deltas", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_MORPH_DELTAS, 28},
    {"Weights", AGES_DEFORM_BIND_INSTANCE_BUFFER, 0, 4},
};
const DiConstant kVertexConstants[] = {AGES_NUM_VERTICES};

const DiFunction kMaskFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadMask", "float", "uint VertexIndex", "VertexIndex"},
};
const DiResource kMaskResources[] = {{"Mask", AGES_DEFORM_BIND_INSTANCE_BUFFER, 0, 4}};

const DiFunction kDupFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadNumDuplicateVertices", "uint", "", ""},
    {"ReadDuplicateVerticesStartAndLength", "int2", "uint VertexIndex", "VertexIndex"},
    {"ReadDuplicateVertex", "uint", "uint Index", "Index"},
};
const DiResource kDupResources[] = {
    {"Ranges", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_DUP_RANGES, 8},
    {"Dups", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_DUPS, 4},
};
const DiConstant kDupConstants[] = {AGES_NUM_VERTICES, {"NumDuplicateVertices", "uint", CONST_DUP_COUNT, 0}};

const DiFunction kConnectivityFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadNumConnectedVertices", "uint", "uint VertexIndex", "VertexIndex"},
    {"ReadConnectedVertex", "uint", "uint VertexIndex, uint SubIndex", "VertexIndex, SubIndex"},
};
const DiResource kConnectivityResources[] = {
    {"Neighbours", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_NEIGHBOURS, 4},
};

const DiFunction kHalfEdgeFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"ReadNumTriangles", "uint", "", ""},
    {"ReadEdge", "int", "uint VertexIndex", "VertexIndex"},
    {"ReadTwinEdge", "int", "uint EdgeIndex", "EdgeIndex"},
};
const DiResource kHalfEdgeResources[] = {
    {"VertexEdge", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_VERTEX_EDGE, 4},
    {"Twins", AGES_DEFORM_BIND_MESH_STREAM, AGES_DEFORM_STREAM_EDGE_TWIN, 4},
};
const DiConstant kHalfEdgeConstants[] = {AGES_NUM_VERTICES, {"NumTriangles", "uint", CONST_COUNT, DIM_TRIANGLE}};

// {T} is the buffer's type. ReadValue and ReadValueUAV differ only in which view
// UE binds; here a kernel has one view per buffer.
const DiFunction kBufferFunctions[] = {
    {"ReadNumValues", "uint", "", ""},
    {"ReadValue", "{T}", "uint Index", "Index"},
    {"ReadValueUAV", "{T}", "uint Index", "Index"},
    {"WriteValue", "void", "uint Index, {T} Value", "Index, Value"},
    {"WriteAtomicAdd", "void", "uint Index, {T} Value", "Index, Value"},
    {"WriteAtomicMin", "void", "uint Index, {T} Value", "Index, Value"},
    {"WriteAtomicMax", "void", "uint Index, {T} Value", "Index, Value"},
};
const DiResource kBufferResources[] = {{"Values", AGES_DEFORM_BIND_INSTANCE_BUFFER, 0, 0}};
const DiConstant kBufferConstants[] = {{"NumValues", "uint", CONST_BUFFER_COUNT, 0}};

const DiFunction kOutputFunctions[] = {
    AGES_READ_NUM_VERTICES,
    {"WritePosition", "void", "uint VertexIndex, float3 Position", "VertexIndex, Position"},
    {"WriteTangentX", "void", "uint VertexIndex, float4 TangentX", "VertexIndex, TangentX"},
    {"WriteTangentZ", "void", "uint VertexIndex, float4 TangentZ", "VertexIndex, TangentZ"},
    {"WriteColor", "void", "uint VertexIndex, float4 Color", "VertexIndex, Color"},
};
const DiResource kOutputResources[] = {{"Vertices", AGES_DEFORM_BIND_OUTPUT_VERTICES, 0, 4}};
const DiConstant kOutputConstants[] = {
    AGES_NUM_VERTICES,
    {"Stride", "uint", CONST_LAYOUT, 0},
    {"PositionOffset", "uint", CONST_LAYOUT, 1},
    {"NormalOffset", "uint", CONST_LAYOUT, 2},
    {"TangentOffset", "uint", CONST_LAYOUT, 3},
    {"ColorOffset", "uint", CONST_LAYOUT, 4},
};

const DiFunction kSceneFunctions[] = {
    {"ReadGameTime", "float", "", ""},
    {"ReadGameTimeDelta", "float", "", ""},
    {"ReadFrameNumber", "uint", "", ""},
};
const DiConstant kSceneConstants[] = {
    {"GameTime", "float", CONST_TIME, 0},
    {"GameTimeDelta", "float", CONST_DELTA_TIME, 0},
    {"FrameNumber", "uint", CONST_FRAME, 0},
};

const DiFunction kComponentFunctions[] = {{"ReadWorldTransform", "float3x4", "", ""}};
// One 48-byte constant; the assembler declares it as Row0, Row1, Row2.
const DiConstant kComponentConstants[] = {{"World", "float3x4", CONST_WORLD, 0}};

#define AGES_DI(name, f, r, c) {name, f, AGES_COUNT(f), r, AGES_COUNT(r), c, AGES_COUNT(c)}
const DiInfo kInterfaces[] = {
    AGES_DI("di_mesh", kMeshFunctions, kMeshResources, kMeshConstants),
    AGES_DI("di_skin", kSkinFunctions, kSkinResources, kSkinConstants),
    AGES_DI("di_morph", kMorphFunctions, kMorphResources, kVertexConstants),
    AGES_DI("di_mask", kMaskFunctions, kMaskResources, kVertexConstants),
    AGES_DI("di_dupverts", kDupFunctions, kDupResources, kDupConstants),
    AGES_DI("di_connectivity", kConnectivityFunctions, kConnectivityResources, kVertexConstants),
    AGES_DI("di_halfedge", kHalfEdgeFunctions, kHalfEdgeResources, kHalfEdgeConstants),
    AGES_DI("di_buffer", kBufferFunctions, kBufferResources, kBufferConstants),
    AGES_DI("di_output", kOutputFunctions, kOutputResources, kOutputConstants),
    {"di_scene", kSceneFunctions, AGES_COUNT(kSceneFunctions), nullptr, 0, kSceneConstants, AGES_COUNT(kSceneConstants)},
    {"di_component", kComponentFunctions, AGES_COUNT(kComponentFunctions), nullptr, 0, kComponentConstants,
     AGES_COUNT(kComponentConstants)},
};
static_assert(AGES_COUNT(kInterfaces) == AGES_DEFORM_DI_COMPONENT, "one entry per AGES_DEFORM_DI_*");

}  // namespace

const DiInfo* di_info(int32_t di)
{
    return di >= 1 && di <= AGES_DEFORM_DI_COMPONENT ? &kInterfaces[di - 1] : nullptr;
}

const DiFunction* di_find(const DiInfo& info, const char* name, uint32_t length)
{
    for (uint32_t i = 0; i < info.function_count; ++i) {
        const DiFunction& f = info.functions[i];
        if (strlen(f.name) == length && memcmp(f.name, name, length) == 0) return &f;
    }
    return nullptr;
}

}  // namespace epic
}  // namespace deform
}  // namespace ages
