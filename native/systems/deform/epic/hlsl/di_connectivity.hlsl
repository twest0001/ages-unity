// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Shaders/Private/DataInterfaceConnectivity.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Twelve neighbour slots per vertex, ascending; 0xFFFFFFFF = none.
StructuredBuffer<uint> {DI}_Neighbours;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
uint {DI}_ReadNumConnectedVertices(uint VertexIndex) { return 12u; }
uint {DI}_ReadConnectedVertex(uint VertexIndex, uint SubIndex)
{
    return {DI}_Neighbours[VertexIndex * 12u + SubIndex];
}
