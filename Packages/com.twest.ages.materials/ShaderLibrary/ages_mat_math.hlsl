// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Small helpers with their own names, so they cannot clash with a host's.
#ifndef AGES_MAT_MATH_HLSL
#define AGES_MAT_MATH_HLSL

#define AGES_MAT_PI 3.14159265358979f

float AgesMatPow2(float x) { return x * x; }
float3 AgesMatPow2(float3 x) { return x * x; }
float AgesMatPow5(float x)
{
    float x2 = x * x;
    return x2 * x2 * x;
}

#endif
