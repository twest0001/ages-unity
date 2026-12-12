// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
StructuredBuffer<float3> {DI}_Positions;
StructuredBuffer<float4> {DI}_Tangents; // per vertex: tangent, normal (w = sign)
StructuredBuffer<float2> {DI}_UVs;
StructuredBuffer<uint> {DI}_Colors;
StructuredBuffer<uint> {DI}_Indices;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
uint {DI}_ReadNumTriangles() { return {DI}_NumTriangles; }
uint {DI}_ReadNumUVChannels() { return {DI}_NumUVChannels; }
uint {DI}_ReadIndexBuffer(uint Index) { return {DI}_Indices[Index]; }
float3 {DI}_ReadPosition(uint VertexIndex) { return {DI}_Positions[VertexIndex]; }
float4 {DI}_ReadTangentX(uint VertexIndex) { return {DI}_Tangents[VertexIndex * 2u]; }
float4 {DI}_ReadTangentZ(uint VertexIndex) { return {DI}_Tangents[VertexIndex * 2u + 1u]; }
float2 {DI}_ReadUV(uint VertexIndex, uint UVChannelIndex)
{
    return {DI}_UVs[VertexIndex * {DI}_NumUVChannels + UVChannelIndex];
}
float4 {DI}_ReadColor(uint VertexIndex)
{
    const uint C = {DI}_Colors[VertexIndex];
    return float4(C & 255u, (C >> 8) & 255u, (C >> 16) & 255u, C >> 24) / 255.0;
}
