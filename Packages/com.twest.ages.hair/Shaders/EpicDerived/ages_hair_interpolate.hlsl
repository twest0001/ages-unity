// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/HairStrands/HairStrandsInterpolation.usf (guide-to-strand deformation)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A strand point is its rest point carried by the strand's own skinned root, plus
// the displacements of its two guides sampled at the same arc coordinate.
// The including shader declares the buffers named below.
#ifndef AGES_HAIR_INTERPOLATE_HLSL
#define AGES_HAIR_INTERPOLATE_HLSL

#include "../../ShaderLibrary/ages_hair_layout.hlsl"

float3 AgesHairGuideDeltaAt(uint guide, float u)
{
    float x = saturate(u) * (_HairPointsPerGuide - 1);
    uint i = min((uint)x, _HairPointsPerGuide - 2);
    uint first = guide * _HairPointsPerGuide;
    return lerp(_HairDeltas[first + i].delta, _HairDeltas[first + i + 1].delta, x - i);
}

// Rigid motion of curve `curve`'s root from its rest triangle to the skinned one.
float3 AgesHairSkinRoot(uint curve, float3 restPoint)
{
    if (_HairBound == 0)
        return restPoint;
    AgesHairRoot root = _HairRoots[curve];
    AgesHairTriangle t = _HairTriangles[root.tri];
    float3 r0 = _HairRestVertices[t.v0], r1 = _HairRestVertices[t.v1], r2 = _HairRestVertices[t.v2];
    float3 p0 = _HairVertices[t.v0], p1 = _HairVertices[t.v1], p2 = _HairVertices[t.v2];
    float3 restOrigin = r0 * (1 - root.b1 - root.b2) + r1 * root.b1 + r2 * root.b2;
    float3 origin = p0 * (1 - root.b1 - root.b2) + p1 * root.b1 + p2 * root.b2;
    float3x3 restFrame = AgesHairTriangleFrame(r0, r1, r2);
    float3x3 frame = AgesHairTriangleFrame(p0, p1, p2);
    float3 local = mul(restFrame, restPoint - restOrigin); // rows are the axes
    return origin + mul(local, frame);
}

float3 AgesHairStrandPoint(uint curve, uint pointIndex)
{
    AgesHairPoint p = _HairPoints[pointIndex];
    float u = AgesHairU(p.radiusU);
    AgesHairInterp interp = _HairInterp[curve];
    float3 delta = AgesHairGuideDeltaAt(interp.guide0, u) * interp.weight0
                 + AgesHairGuideDeltaAt(interp.guide1, u) * (1 - interp.weight0);
    return AgesHairSkinRoot(curve, p.pos) + delta;
}

#endif
