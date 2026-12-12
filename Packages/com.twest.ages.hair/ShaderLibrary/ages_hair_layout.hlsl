// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HLSL twins of the records in ages_hair_asset.h, byte for byte, and the root
// frame formula documented there.
#ifndef AGES_HAIR_LAYOUT_HLSL
#define AGES_HAIR_LAYOUT_HLSL

struct AgesHairPoint      { float3 pos; uint radiusU; };                               // 16
struct AgesHairCurve      { uint firstPoint; uint pointCount; float rootU; float rootV; float curveLength; uint seed; }; // 24
struct AgesHairInterp     { uint guide0; uint guide1; float weight0; uint pad0; };     // 16
struct AgesHairTriangle   { uint v0; uint v1; uint v2; uint pad0; };                   // 16
struct AgesHairRoot       { uint tri; float b1; float b2; uint pad0; };                // 16
struct AgesHairGuideDelta { float3 delta; uint pad0; };                                // 16

float AgesHairRadius01(uint radiusU) { return (radiusU & 0xFFFFu) / 65535.0; }
float AgesHairU(uint radiusU)        { return (radiusU >> 16) / 65535.0; }

// Frame of a triangle: rows x, y, z. Identity when degenerate.
float3x3 AgesHairTriangleFrame(float3 v0, float3 v1, float3 v2)
{
    float3 e1 = v1 - v0;
    float3 n = cross(e1, v2 - v0);
    float lx = dot(e1, e1), ln = dot(n, n);
    if (!(lx > 0.0) || !(ln > 0.0))
        return float3x3(1, 0, 0, 0, 1, 0, 0, 0, 1);
    float3 x = e1 * rsqrt(lx);
    float3 z = n * rsqrt(ln);
    return float3x3(x, cross(z, x), z);
}

#endif
