// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Linear-blend skinning from the wind bone buffer. The cooked mesh carries bone
// indices in TEXCOORD3 and weights in TEXCOORD4.
#ifndef AGES_WIND_SKIN_HLSL
#define AGES_WIND_SKIN_HLSL

struct AgesWindBone
{
    float4 rot;    // quaternion x, y, z, w
    float3 trans;  // skinned = rotate(rot, bindPosition) + trans
    float pad0;
};

struct AgesWindInstanceData
{
    float4x4 objectToWorld;
    uint boneOffset;
    uint3 pad0;
};

StructuredBuffer<AgesWindBone> _AgesWindBones;
StructuredBuffer<AgesWindBone> _AgesWindPreviousBones;
StructuredBuffer<AgesWindInstanceData> _AgesWindInstances;

#define AGES_WIND_NO_BONES 0xFFFFFFFFu

float3 AgesWindRotate(float4 q, float3 v)
{
    float3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

float3 AgesWindSkinPosition(StructuredBuffer<AgesWindBone> bones, uint offset, float4 indices, float4 weights,
                            float3 position)
{
    if (offset == AGES_WIND_NO_BONES) return position;
    float3 result = 0;
    float total = 0;
    [unroll] for (int i = 0; i < 4; i++)
    {
        if (weights[i] <= 0) continue;
        AgesWindBone b = bones[offset + (uint)indices[i]];
        result += weights[i] * (AgesWindRotate(b.rot, position) + b.trans);
        total += weights[i];
    }
    return total > 0 ? result / total : position;
}

float3 AgesWindSkinDirection(StructuredBuffer<AgesWindBone> bones, uint offset, float4 indices, float4 weights,
                             float3 direction)
{
    if (offset == AGES_WIND_NO_BONES) return direction;
    float3 result = 0;
    [unroll] for (int i = 0; i < 4; i++)
    {
        if (weights[i] <= 0) continue;
        result += weights[i] * AgesWindRotate(bones[offset + (uint)indices[i]].rot, direction);
    }
    return dot(result, result) > 1e-12 ? normalize(result) : direction;
}

#endif
