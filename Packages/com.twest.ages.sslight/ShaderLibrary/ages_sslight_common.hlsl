// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Depth, projection, noise and sampling helpers. "k" is device depth flipped so
// that LARGER IS NEARER and 0 is the far plane on every graphics API.
#ifndef AGES_SSLIGHT_COMMON_HLSL
#define AGES_SSLIGHT_COMMON_HLSL

#include "ages_sslight_bindings.hlsl"

#define AGES_SS_PI 3.14159265358979323846

bool AgesSSOrtho() { return (AgesSS_Frame.z & AGES_SSLIGHT_CLIP_ORTHOGRAPHIC) != 0u; }
float AgesSSYSign() { return (AgesSS_Frame.z & AGES_SSLIGHT_CLIP_UV_Y_DOWN) != 0u ? -1.0 : 1.0; }

// Direction in uv rows of view-space up. A projection that renders into a texture
// flipped (Unity) has a negative y scale, so this is not just the api's row order.
float AgesSSViewUpSign() { return AgesSS_ViewToClip._m11 < 0.0 ? -AgesSSYSign() : AgesSSYSign(); }

// Its own inverse: device depth <-> k.
float AgesSSDepthK(float d) { return (AgesSS_Frame.z & AGES_SSLIGHT_CLIP_REVERSED_Z) != 0u ? d : 1.0 - d; }

float AgesSSViewZ(float device_depth)
{
    float v = device_depth * AgesSS_Depth.x + AgesSS_Depth.y;
    return AgesSSOrtho() ? v : 1.0 / v;
}

float2 AgesSSUvToNdc(float2 uv) { return (uv * 2.0 - 1.0) * float2(1.0, AgesSSYSign()); }
float2 AgesSSNdcToUv(float2 ndc) { return ndc * float2(0.5, 0.5 * AgesSSYSign()) + 0.5; }

float3 AgesSSViewPosition(float2 uv, float device_depth)
{
    float2 ndc = AgesSSUvToNdc(uv) - 2.0 * AgesSS_Jitter.xy * AgesSS_Viewport.zw;
    float z = AgesSSViewZ(device_depth);
    float2 xy = ndc * AgesSS_Unproject.xy + AgesSS_Unproject.zw;
    return float3(xy * (AgesSSOrtho() ? 1.0 : z), z);
}

// xy NDC, z k.
float3 AgesSSNdcK(float4 clip)
{
    float3 ndc = clip.xyz / clip.w;
    float d = (AgesSS_Frame.z & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) != 0u ? ndc.z : ndc.z * 0.5 + 0.5;
    return float3(ndc.xy, AgesSSDepthK(d));
}

float3 AgesSSProject(float3 view_position) { return AgesSSNdcK(mul(AgesSS_ViewToClip, float4(view_position, 1.0))); }

// Where this uv/depth was last frame.
float2 AgesSSPreviousUv(float2 uv, float device_depth)
{
#ifdef AGES_SSLIGHT_MOTION_VECTORS
    return uv - AGES_SSLIGHT_LOAD_MOTION(int2(uv * AgesSS_Viewport.xy));
#else
    float z = (AgesSS_Frame.z & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) != 0u ? device_depth : device_depth * 2.0 - 1.0;
    float2 ndc = AgesSSUvToNdc(uv) - 2.0 * AgesSS_Jitter.xy * AgesSS_Viewport.zw;
    float4 prev = mul(AgesSS_ClipToPrevClip, float4(ndc, z, 1.0));
    return AgesSSNdcToUv(prev.xy / prev.w);
#endif
}

float AgesSSLuminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

// Interleaved gradient noise (J. Jimenez, 2014), shifted per frame.
float AgesSSGradientNoise(float2 pixel, float frame)
{
    pixel += frame * 5.588238;
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// PCG 2D hash (Jarzynski and Olano, JCGT 2020).
uint2 AgesSSHash2(uint2 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return v;
}

// Hammersley point i of n, scrambled by a per-pixel random pair.
float2 AgesSSHammersley(uint i, uint n, uint2 random)
{
    float u = frac(float(i) / float(n) + float(random.x & 0xffffu) / 65536.0);
    float v = float(reversebits(i) ^ random.y) * 2.3283064365386963e-10;
    return float2(u, v);
}

// Orthonormal basis around a unit vector (Duff et al., JCGT 2017). Rows t, b, n.
float3x3 AgesSSBasis(float3 n)
{
    float s = n.z >= 0.0 ? 1.0 : -1.0;
    float a = -1.0 / (s + n.z);
    float b = n.x * n.y * a;
    float3 t = float3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    float3 u = float3(b, s + n.y * n.y * a, -n.y);
    return float3x3(t, u, n);
}

// GGX half vector from the distribution of visible normals (Heitz, JCGT 2018),
// isotropic. v and the result are in the basis above; alpha = roughness squared.
float3 AgesSSVisibleNormal(float2 xi, float alpha, float3 v)
{
    float3 vh = normalize(float3(alpha * v.xy, v.z));
    float len2 = dot(vh.xy, vh.xy);
    float3 t1 = len2 > 0.0 ? float3(-vh.y, vh.x, 0.0) / sqrt(len2) : float3(1.0, 0.0, 0.0);
    float3 t2 = cross(vh, t1);
    float r = sqrt(xi.x);
    float phi = 2.0 * AGES_SS_PI * xi.y;
    float p1 = r * cos(phi);
    float p2 = r * sin(phi);
    float s = 0.5 * (1.0 + vh.z);
    p2 = (1.0 - s) * sqrt(1.0 - p1 * p1) + s * p2;
    float3 nh = p1 * t1 + p2 * t2 + sqrt(max(0.0, 1.0 - p1 * p1 - p2 * p2)) * vh;
    return normalize(float3(alpha * nh.xy, max(0.0, nh.z)));
}

#endif
