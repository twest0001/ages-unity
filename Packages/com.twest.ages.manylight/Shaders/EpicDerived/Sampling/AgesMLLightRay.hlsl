// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/RayTracing/{RayTracingLightSampling.ush,RayTracingSphereLight.ush,
//           RayTracingRectLight.ush,RayTracingCapsuleLight.ush},
//           Engine/Shaders/Private/{RectLight.ush,CapsuleLightSampling.ush,MonteCarlo.ush},
//           Engine/Shaders/Private/MegaLights/MegaLightsRayTracing.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The shadow ray of one light sample: spheres, rectangles and capsules are
// sampled by the solid angle they cover as seen from the surface. Included at the end of
// ages_manylight_lights.hlsl.
#ifndef AGES_ML_LIGHT_RAY_HLSL
#define AGES_ML_LIGHT_RAY_HLSL

#define AGES_ML_RAY_PI 3.14159265359
#define AGES_ML_RECT_MIN_SOLID_ANGLE 1e-3

// Concentric square-to-disk mapping: xy = point on the unit circle, z = radius.
float3 AgesMLRayDisk(float2 e)
{
    float2 p = 2.0 * e - 0.99999994;
    float2 a = abs(p);
    float lo = min(a.x, a.y);
    float hi = max(a.x, a.y);
    float phi = (AGES_ML_RAY_PI / 4.0) * (lo / (hi + 5.42101086243e-20) + 2.0 * float(a.y >= a.x));
    const uint signMask = 0x80000000u;
    float2 disk = asfloat((asuint(float2(cos(phi), sin(phi))) & ~signMask) | (asuint(p) & signMask));
    return float3(disk, hi);
}

// Orthonormal basis with `z` as the third row.
float3x3 AgesMLTangentBasis(float3 z)
{
    float s = z.z >= 0.0 ? 1.0 : -1.0;
    float a = -rcp(s + z.z);
    float b = z.x * z.y * a;
    float3 x = { 1.0 + s * a * z.x * z.x, s * b, -s * z.x };
    float3 y = { b, s + a * z.y * z.y, -z.y };
    return float3x3(x, y, z);
}

// `toCenter` runs from the surface to the sphere's centre.
void AgesMLSampleSphereRay(float3 toCenter, float radius, float2 uv, out float3 direction, out float distance_)
{
    float d2 = dot(toCenter, toCenter);
    float r2 = radius * radius;
    if (d2 <= r2)
    {
        // Inside the emitter: any point of its surface.
        float phi = 2.0 * AGES_ML_RAY_PI * uv.x;
        float cosTheta = 1.0 - 2.0 * uv.y;
        float sinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta));
        float3 toPoint = toCenter + radius * float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
        distance_ = length(toPoint);
        direction = toPoint / max(distance_, 1e-6);
    }
    else
    {
        float sinThetaMax2 = r2 / d2;
        float3 disk = AgesMLRayDisk(uv);
        float sinTheta = disk.z * sqrt(sinThetaMax2);
        float cosTheta = sqrt(1.0 - sinTheta * sinTheta);
        float3 local = float3(disk.xy * sinTheta, cosTheta);

        float len = sqrt(d2);
        float3 axis = toCenter * rcp(len + 1e-4);
        direction = mul(local, AgesMLTangentBasis(axis));
        // The ray stops at the near side of the sphere.
        float sinTheta2 = 1.0 - cosTheta * cosTheta;
        distance_ = len * (cosTheta - sqrt(max(sinThetaMax2 - sinTheta2, 0.0)));
    }
}

float AgesMLSphericalRectAsin(float x)
{
    float a = saturate(abs(x));
    bool inner = a < 0.5;
    float a2 = inner ? a * a : 0.5 - 0.5 * a;
    a = inner ? a : sqrt(a2);
    float r = 0.100323;
    r = mad(r, a2, 0.163288);
    r = mad(r, a2, 1.00011) * a;
    r = inner ? r : AGES_ML_RAY_PI / 2.0 - 2.0 * r;
    return asfloat(asuint(r) ^ (asuint(x) & 0x80000000u));
}

// A rectangle seen from the surface, prepared for uniform sampling of the solid
// angle it covers.
struct AgesMLSphericalRect
{
    float3 axisX, axisY, axisZ;
    float x0, x1, y0, y1, z0;
    float b0, b1, k;
    float solidAngle;
};

// `toCenter` runs from the surface to the rectangle's centre; axisX / axisY are
// its unit width and height axes, axisZ its unit normal.
AgesMLSphericalRect AgesMLBuildSphericalRect(float3 toCenter, float3 axisX, float3 axisY, float3 axisZ, float2 extent)
{
    AgesMLSphericalRect rect;
    float3 local = float3(dot(axisX, toCenter), dot(axisY, toCenter), dot(axisZ, toCenter));
    rect.x0 = local.x - extent.x;
    rect.x1 = local.x + extent.x;
    rect.y0 = local.y - extent.y;
    rect.y1 = local.y + extent.y;
    rect.z0 = -abs(local.z);
    rect.axisX = axisX;
    rect.axisY = axisY;
    rect.axisZ = axisZ * (local.z > 0.0 ? -1.0 : 1.0);

    float z0sq = local.z * local.z;
    float n0z = -rect.y0 * rsqrt(z0sq + rect.y0 * rect.y0);
    float n1z = rect.x1 * rsqrt(z0sq + rect.x1 * rect.x1);
    float n2z = rect.y1 * rsqrt(z0sq + rect.y1 * rect.y1);
    float n3z = -rect.x0 * rsqrt(z0sq + rect.x0 * rect.x0);
    float g0g1 = AgesMLSphericalRectAsin(n0z * n1z) + AgesMLSphericalRectAsin(n1z * n2z);
    float g2g3 = AgesMLSphericalRectAsin(n2z * n3z) + AgesMLSphericalRectAsin(n3z * n0z);
    rect.b0 = n0z;
    rect.b1 = n2z;
    rect.k = g2g3;
    rect.solidAngle = g0g1 + g2g3;
    return rect;
}

void AgesMLSampleSphericalRect(AgesMLSphericalRect rect, float2 uv, out float3 direction, out float distance_)
{
    float xu, yv;
    if (rect.solidAngle > AGES_ML_RECT_MIN_SOLID_ANGLE)
    {
        float au = uv.x * rect.solidAngle - rect.k;
        float fu = (cos(au) * rect.b0 + rect.b1) / sin(au);
        float cu = rsqrt(fu * fu + rect.b0 * rect.b0) * (fu > 0.0 ? 1.0 : -1.0);
        cu = clamp(cu, -1.0, 1.0);
        xu = -(cu * rect.z0) * rsqrt(1.0 - cu * cu);
        xu = clamp(xu, rect.x0, rect.x1);

        float d2 = xu * xu + rect.z0 * rect.z0;
        float h0 = rect.y0 * rsqrt(d2 + rect.y0 * rect.y0);
        float h1 = rect.y1 * rsqrt(d2 + rect.y1 * rect.y1);
        float hv = h0 + uv.y * (h1 - h0);
        float rv = 1.0 - hv * hv;
        yv = (rv > 0.0) ? (hv * d2 * rsqrt(rv * d2)) : rect.y1;
    }
    else
    {
        // Tiny solid angle: sample the area instead.
        xu = lerp(rect.x0, rect.x1, uv.x);
        yv = lerp(rect.y0, rect.y1, uv.y);
    }

    float3 toPoint = xu * rect.axisX + yv * rect.axisY + rect.z0 * rect.axisZ;
    float distanceSquared = xu * xu + yv * yv + rect.z0 * rect.z0;
    float invDistance = rsqrt(max(distanceSquared, 1e-12));
    distance_ = distanceSquared * invDistance;
    direction = toPoint * invDistance;
}

float AgesMLSqrtOneMinus(float x) { return x < 0.01 ? 1.0 - x * (0.5 + x * 0.125) : sqrt(1.0 - x); }

float AgesMLOneMinusCosThetaMax(float sinThetaMax2)
{
    return sinThetaMax2 < 0.01 ? sinThetaMax2 * (0.5 + 0.125 * sinThetaMax2) : 1.0 - sqrt(1.0 - sinThetaMax2);
}

float3 AgesMLSampleCone(float2 uv, float sinThetaMax2, float3 axis)
{
    float phi = 2.0 * AGES_ML_RAY_PI * uv.x;
    float cosTheta = 1.0 - AgesMLOneMinusCosThetaMax(sinThetaMax2) * uv.y;
    float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
    return mul(float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta), AgesMLTangentBasis(axis));
}

// How far the bounding rectangle must reach past one end (hi) of the capsule.
float AgesMLCapsuleExtension(float3 toCenter, float3 axis, float radius, float hi)
{
    float3 end = toCenter + axis * hi;
    float invDistance = rsqrt(dot(end, end));
    float sinSphere = saturate(radius * invDistance);
    float cosSphere = AgesMLSqrtOneMinus(sinSphere * sinSphere);
    float cosAxis = -dot(axis, end) * invDistance;
    cosAxis = sign(cosAxis * hi) * saturate(abs(cosAxis));
    float sinAxis = AgesMLSqrtOneMinus(cosAxis * cosAxis);
    return radius / (sinAxis * cosSphere + cosAxis * sinSphere);
}

// A capsule is bounded by a rectangle or a cone; the one with the smaller solid
// angle is sampled. False when the sampled direction misses the capsule.
bool AgesMLSampleCapsuleRay(float3 toCenter, float3 axis, float radius, float len, float2 uv,
                            out float3 direction, out float distance_)
{
    float h = dot(axis, toCenter);
    float3 closest = toCenter - axis * h;
    float axisDistance2 = dot(closest, closest);
    float radius2 = radius * radius;

    if (axisDistance2 <= radius2)
    {
        // Inside the infinite cylinder: only one cap can be visible.
        float3 cap = toCenter - axis * len * 0.5 * sign(h);
        direction = AgesMLSampleCone(uv, saturate(radius2 / dot(cap, cap)), normalize(cap));
    }
    else
    {
        float3 axisZ = normalize(-closest);
        float3 axisX = cross(axis, axisZ);
        float sinCylinder = radius * rsqrt(axisDistance2);
        float halfWidth = radius * rsqrt(1.0 - sinCylinder * sinCylinder);

        float below = AgesMLCapsuleExtension(toCenter, axis, radius, len * -0.5);
        float above = AgesMLCapsuleExtension(toCenter, axis, radius, len * 0.5);
        float3 center = toCenter + 0.5 * (above - below) * axis;
        float halfLength = 0.5 * len + 0.5 * (below + above);

        float3 r0 = center - axis * halfLength;
        float3 r1 = center + axis * halfLength;
        float invR0 = rsqrt(dot(r0, r0));
        float invR1 = rsqrt(dot(r1, r1));
        float3 coneAxis = normalize(lerp(r0, r1, saturate(invR1 / (invR0 + invR1))));
        float sinThetaMax2 = saturate(0.5 - 0.5 * dot(r0, r1) * invR0 * invR1);
        float coneSolidAngle = 2.0 * AGES_ML_RAY_PI * AgesMLOneMinusCosThetaMax(sinThetaMax2);

        AgesMLSphericalRect rect = AgesMLBuildSphericalRect(center, axisX, axis, axisZ, float2(halfWidth, halfLength));
        if (coneSolidAngle < rect.solidAngle)
        {
            direction = AgesMLSampleCone(uv, sinThetaMax2, coneAxis);
        }
        else
        {
            AgesMLSampleSphericalRect(rect, uv, direction, distance_);
        }
    }

    // Distance to the capsule along the ray, and whether it is hit at all.
    float along = dot(direction, axis);
    float t = clamp(dot(toCenter, along * direction - axis) / (1.0 - along * along), -0.5 * len, 0.5 * len);
    float3 toSphere = toCenter + t * axis;
    float3 miss = cross(direction, toSphere);
    distance_ = length(toSphere);
    return dot(miss, miss) <= radius2;
}

void AgesMLGetLightSampleRay(float3 positionCr, uint lightIndex, float2 rayUv, out float3 direction, out float distance_)
{
    AgesMLLight light = _AgesMLLights[lightIndex];
    float3 toCenter = light.positionCr - positionCr;
    distance_ = length(toCenter);
    direction = distance_ > 1e-6 ? toCenter / distance_ : float3(0, 0, 0);

    // Hard lights are traced to the centre.
    if ((light.flags & AGES_ML_LIGHT_SOFT) == 0 || !AgesMLHasFeature(AGES_ML_FEATURE_SOFT_SHADOWS)) return;

    float3 sampled;
    float sampledDistance;
    bool valid = true;
    if (AgesMLLightType(light) == AGES_ML_TYPE_RECT)
    {
        float3 height = cross(light.direction, light.tangent);
        AgesMLSphericalRect rect = AgesMLBuildSphericalRect(toCenter, light.tangent, height, light.direction,
                                                            float2(light.sourceRadius, light.sourceLength));
        AgesMLSampleSphericalRect(rect, rayUv, sampled, sampledDistance);
        // Behind the emitting side.
        valid = dot(sampled, light.direction) <= 0.0;
    }
    else if (light.sourceLength > 0.0)
    {
        valid = AgesMLSampleCapsuleRay(toCenter, light.tangent, light.sourceRadius, light.sourceLength, rayUv,
                                       sampled, sampledDistance);
    }
    else
    {
        AgesMLSampleSphereRay(toCenter, light.sourceRadius, rayUv, sampled, sampledDistance);
    }
    // An invalid sample keeps the centre ray.
    if (!valid) return;
    direction = sampled;
    distance_ = sampledDistance;
}

#endif
