// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
struct {DI}_Influence
{
    uint bone;
    float weight;
};
StructuredBuffer<{DI}_Influence> {DI}_Influences; // NumInfluences per vertex
StructuredBuffer<float4> {DI}_Bones;              // three rows per bone

float3x4 {DI}_Matrix(uint Bone)
{
    return float3x4({DI}_Bones[Bone * 3u], {DI}_Bones[Bone * 3u + 1u], {DI}_Bones[Bone * 3u + 2u]);
}
uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
uint {DI}_ReadNumBones(uint VertexIndex) { return {DI}_NumInfluences; }
float3x4 {DI}_ReadBoneMatrix(uint VertexIndex, uint BoneIndex)
{
    return {DI}_Matrix({DI}_Influences[VertexIndex * {DI}_NumInfluences + BoneIndex].bone);
}
float {DI}_ReadBoneWeight(uint VertexIndex, uint BoneIndex)
{
    return {DI}_Influences[VertexIndex * {DI}_NumInfluences + BoneIndex].weight;
}
float3x4 {DI}_ReadWeightedBoneMatrix(uint VertexIndex)
{
    float3x4 Sum = (float3x4)0;
    for (uint i = 0; i < min({DI}_NumInfluences, 8u); ++i)
    {
        const {DI}_Influence In = {DI}_Influences[VertexIndex * {DI}_NumInfluences + i];
        Sum += {DI}_Matrix(In.bone) * In.weight;
    }
    return Sum;
}
