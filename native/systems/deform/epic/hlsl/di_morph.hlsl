// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Shaders/Private/DataInterfaceMorphTarget.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The deltas of a vertex are accumulated in the kernel that reads them, instead
// of in a separate morph pass.
struct {DI}_Delta
{
    uint morph;
    float3 position;
    float3 normal;
};
StructuredBuffer<uint2> {DI}_Ranges; // {start, count} per vertex
StructuredBuffer<{DI}_Delta> {DI}_Deltas;
StructuredBuffer<float> {DI}_Weights;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
float3 {DI}_ReadDeltaPosition(uint VertexIndex)
{
    const uint2 Range = {DI}_Ranges[VertexIndex];
    float3 Sum = 0;
    for (uint i = 0; i < min(Range.y, 256u); ++i)
    {
        const {DI}_Delta Delta = {DI}_Deltas[Range.x + i];
        Sum += Delta.position * {DI}_Weights[Delta.morph];
    }
    return Sum;
}
float3 {DI}_ReadDeltaNormal(uint VertexIndex)
{
    const uint2 Range = {DI}_Ranges[VertexIndex];
    float3 Sum = 0;
    for (uint i = 0; i < min(Range.y, 256u); ++i)
    {
        const {DI}_Delta Delta = {DI}_Deltas[Range.x + i];
        Sum += Delta.normal * {DI}_Weights[Delta.morph];
    }
    return Sum;
}
