// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Cheap approximations. The coefficients are our own minimax fits (least
// squares with iterative reweighting over [0, 1]).
#ifndef AGES_SKY_FASTMATH_HLSL
#define AGES_SKY_FASTMATH_HLSL

// acos(x), x in [-1, 1]; error below 4e-5 rad.
// acos(|x|) = sqrt(1 - |x|) * P(|x|), mirrored for negative x.
float AgesSkyAcosFast(float x)
{
    float a = abs(x);
    float p = ((-0.02089203 * a + 0.07689738) * a - 0.21287518) * a + 1.57075834;
    float r = p * sqrt(saturate(1.0 - a));
    return x >= 0.0 ? r : 3.14159265 - r;
}

// atan2(y, x) in (-pi, pi]; error below 2e-5 rad; (0, 0) gives 0.
float AgesSkyAtan2Fast(float y, float x)
{
    float ax = abs(x), ay = abs(y);
    float hi = max(ax, ay);
    if (hi == 0.0)
        return 0.0;
    float t = min(ax, ay) / hi; // octant reduction to [0, 1]
    float s = t * t;
    float r = ((((0.02084511 * s - 0.08515635) * s + 0.18015929) * s - 0.33030479) * s + 0.99986633) * t;
    if (ay > ax)
        r = 1.57079633 - r;
    if (x < 0.0)
        r = 3.14159265 - r;
    return y < 0.0 ? -r : r;
}

// 1/x for finite x > 0: negate the exponent in the bit pattern, then one
// Newton step. Relative error below 0.3%.
float AgesSkyRcpFast(float x)
{
    float r = asfloat(0x7EF311C2u - asuint(x));
    return r * (2.0 - x * r);
}

#endif
