// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// GPU vertex sway for plants: bend weight from height inside the renderer's world bounds, gust from the shared wind.
// Included after the URP Lit input and before the URP Lit pass files, which then call the redefined transform
// functions below. Everything here is plain arithmetic on a few uniforms (about 40 ALU per vertex).
#ifndef AGES_WIND_SWAY_INCLUDED
#define AGES_WIND_SWAY_INCLUDED

// Global, set once a frame by AgesFoliageSway: xyz = smoothed wind velocity (m/s, world), w = unused.
float4 _AgesWindSway;
// Per renderer (MaterialPropertyBlock): x = world height of the plant's base, y = 1 / plant height (1/m),
// z = lean per 5 m/s as a fraction of the height, w = how stiff the stem is (weight exponent, 1 = bends from the base).
float4 _AgesSwayShape;
// Per renderer: x = leaf flutter amplitude per 5 m/s (m), y = sway frequency (Hz), z = spatial phase (rad/m), w = strength.
float4 _AgesSwayFlutter;

float3 AgesSwayOffsetWS(float3 p)
{
    float3 wind = _AgesWindSway.xyz;
    float speed = length(wind);
    float strength = _AgesSwayFlutter.w;
    if (speed < 1e-3 || strength <= 0) return 0;

    float height = 1.0 / max(_AgesSwayShape.y, 1e-4);
    float w = saturate((p.y - _AgesSwayShape.x) * _AgesSwayShape.y);
    float bendW = pow(w, max(_AgesSwayShape.w, 1.0));
    // Gentle winds still move the plants a little: the response grows with speed^0.6 (0.3 m/s is about 18% of the 5 m/s motion).
    float s5 = pow(min(speed * 0.2, 2.0), 0.6) * strength;
    float2 hdir = wind.xz / max(length(wind.xz), 1e-3);
    float2 side = float2(-hdir.y, hdir.x);

    float t = _Time.y * 6.2831853;
    float phase = t * _AgesSwayFlutter.y + dot(p.xz, float2(1.0, 0.7)) * _AgesSwayFlutter.z;
    float lean = height * _AgesSwayShape.z * s5 * bendW;
    float osc = 0.65 * sin(phase) + 0.35 * sin(phase * 1.73 + 1.3);
    float2 bend = hdir * (lean * (1.0 + 0.45 * osc)) + side * (lean * 0.3 * sin(phase * 0.81 + 2.0));

    // Leaf flutter: small, fast, strongest at the tips and in the leaves (any height still moves a little).
    float ph2 = t * _AgesSwayFlutter.y * 3.3 + dot(p, float3(7.1, 5.3, 9.7));
    float3 flutter = _AgesSwayFlutter.x * s5 * (0.25 + 0.75 * w) *
        float3(sin(ph2), 0.5 * sin(ph2 * 1.31 + 1.0), cos(ph2 * 0.87 + 0.5));

    // A bent stem keeps its length: it drops a little as it leans.
    float drop = dot(bend, bend) / (2.0 * max(w * height, 0.1));
    return float3(bend.x, -drop, bend.y) + flutter;
}

float3 AgesSwayPositionOS(float3 positionOS)
{
    float3 positionWS = TransformObjectToWorld(positionOS);
    return TransformWorldToObject(positionWS + AgesSwayOffsetWS(positionWS));
}

#endif
