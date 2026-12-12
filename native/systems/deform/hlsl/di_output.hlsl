// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writes the engine's vertex buffer. An offset of 0xFFFFFFFF means the vertex
// has no such attribute, and the write does nothing.
RWByteAddressBuffer {DI}_Vertices;

bool {DI}_Has(uint VertexIndex, uint Offset) { return Offset != 0xFFFFFFFFu && VertexIndex < {DI}_NumVertices; }
uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
void {DI}_WritePosition(uint VertexIndex, float3 Position)
{
    if ({DI}_Has(VertexIndex, {DI}_PositionOffset))
        {DI}_Vertices.Store3(VertexIndex * {DI}_Stride + {DI}_PositionOffset, asuint(Position));
}
void {DI}_WriteTangentX(uint VertexIndex, float4 TangentX)
{
    if ({DI}_Has(VertexIndex, {DI}_TangentOffset))
        {DI}_Vertices.Store3(VertexIndex * {DI}_Stride + {DI}_TangentOffset, asuint(TangentX.xyz));
}
// TangentZ.w is the bitangent sign; the vertex keeps it in the tangent's w.
void {DI}_WriteTangentZ(uint VertexIndex, float4 TangentZ)
{
    if ({DI}_Has(VertexIndex, {DI}_NormalOffset))
        {DI}_Vertices.Store3(VertexIndex * {DI}_Stride + {DI}_NormalOffset, asuint(TangentZ.xyz));
    if ({DI}_Has(VertexIndex, {DI}_TangentOffset))
        {DI}_Vertices.Store(VertexIndex * {DI}_Stride + {DI}_TangentOffset + 12u, asuint(TangentZ.w));
}
void {DI}_WriteColor(uint VertexIndex, float4 Color)
{
    if (!{DI}_Has(VertexIndex, {DI}_ColorOffset)) return;
    const uint4 C = (uint4)round(saturate(Color) * 255.0);
    {DI}_Vertices.Store(VertexIndex * {DI}_Stride + {DI}_ColorOffset, C.x | (C.y << 8) | (C.z << 16) | (C.w << 24));
}
