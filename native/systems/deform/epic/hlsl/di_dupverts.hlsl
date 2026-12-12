// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Shaders/Private/DataInterfaceDuplicateVertices.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Ranges[v] = {length, start} into Dups.
StructuredBuffer<uint2> {DI}_Ranges;
StructuredBuffer<uint> {DI}_Dups;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
uint {DI}_ReadNumDuplicateVertices() { return {DI}_NumDuplicateVertices; }
// Returns {start, length}.
int2 {DI}_ReadDuplicateVerticesStartAndLength(uint VertexIndex)
{
    const uint2 Range = {DI}_Ranges[VertexIndex];
    return int2(Range.y, Range.x);
}
uint {DI}_ReadDuplicateVertex(uint Index) { return {DI}_Dups[Index]; }
