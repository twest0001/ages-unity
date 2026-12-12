// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Shaders/Private/DataInterfaceHalfEdge.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Half edge e is corner e % 3 of triangle e / 3.
StructuredBuffer<int> {DI}_VertexEdge;
StructuredBuffer<int> {DI}_Twins;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
uint {DI}_ReadNumTriangles() { return {DI}_NumTriangles; }
int {DI}_ReadEdge(uint VertexIndex) { return {DI}_VertexEdge[VertexIndex]; }
int {DI}_ReadTwinEdge(uint EdgeIndex) { return {DI}_Twins[EdgeIndex]; }
