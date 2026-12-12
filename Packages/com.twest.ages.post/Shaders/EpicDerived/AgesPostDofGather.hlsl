// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DiaphragmDOF/DOFGatherPass.usf, DOFGatherKernel.ush, DOFGatherAccumulator.ush,
//           DOFGatherCommon.ush, DOFGatherTileSuggest.ush, DOFBokehLUT.usf, DOFVignetteCommon.ush,
//           DOFHybridScatterVertexShader.usf (Petzval transform), DOFHybridScatterCompilation.ush (scatter factor)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: one layer per call with the layer a constant of the call site (the
// reference compiles one permutation per layer); the quality tier is the high
// one (CONFIG_WEIGHT_SAMPLE_FROM_COC, mirrored sampler, Petzval); the kernel
// density is constant and the input is read at mip 0 with a point sampler (the
// fast accumulator, mip loading, hole filling layer and scatter occlusion
// buffer are not taken); coc is read in full resolution pixels and divided by
// the gather divisor; the shared random helpers are ours. Packed half maths of
// the scatter shader is plain float here.
#ifndef AGES_POST_DOF_GATHER_INCLUDED
#define AGES_POST_DOF_GATHER_INCLUDED

#include "../../ShaderLibrary/ages_post_bindings.hlsl"

#define AGES_DOF_TILE 8u
#define AGES_DOF_TILE_STRIDE 4u                 // per tile: farthest foreground, farthest background, nearest foreground, nearest background
#define AGES_DOF_EXTREME_COC 16384.0f
#define AGES_DOF_MAX_RECOMBINE_COC 3.0f         // kMaxSlightOutOfFocusCocRadius
#define AGES_DOF_FAST_GATHER_COC_ERROR 0.05f
#define AGES_DOF_PI 3.14159265f
#define AGES_DOF_MIN_SCATTER_COC 3.0f           // kMinScatteringCocRadius
#define AGES_DOF_NEIGHBOR_COMPARE_MAX_COLOR 10.0f

Texture2D<float4> _AgesPostGatherIn;            // rgb, coc in full resolution pixels (negative in front of the focus)
Texture2D<float4> _AgesPostBokehPos;            // gather sample positions of the aperture (DOFBokehLUT, LUT_FORMAT_GATHER_SAMPLE_POS)
Texture2D<float4> _AgesPostBokehEdge;           // coc to bokeh edge factor (LUT_FORMAT_DISTANCE_FACTOR)
SamplerState sampler_PointClamp;
SamplerState sampler_PointRepeat;
SamplerState sampler_LinearRepeat;

uint AgesDofFrame() { return view_frame.x; }
float AgesDofDivisor() { return (float)max(dof_gather.w, 1u); }
float AgesDofSqueeze() { return max(dof_depth_blur.z, 1.0e-3f); }
uint AgesDofLutSize() { return max(dof_tiles.w, 32u); }

bool AgesIsForeground(float coc) { return coc < 0.0f; }
float AgesSafeRcp(float x) { return x > 0.0f ? rcp(x) : 0.0f; }
float AgesLuma4(float3 c) { return c.g * 2.0f + c.r + c.b; }
// Maps [a, b] to [0, 1], saturated (GenerateSaturatedAffineTransformation).
float2 AgesAffine(float a, float b) { return float2(rcp(b - a), -a * rcp(b - a)); }
float AgesSaturateAffine(float x, float2 t) { return saturate(x * t.x + t.y); }

// Interleaved gradient noise of a pixel and a frame (ours).
float AgesInterleavedNoise(uint2 p, uint channel)
{
    const float2 q = (float2)p + (float)((AgesDofFrame() + channel * 5u) % 64u) * 5.588238f;
    return frac(52.9829189f * frac(dot(q, float2(0.06711056f, 0.00583715f))));
}

// ---- Petzval (swirl): stretches the kernel tangentially or sagittally away from the centre.

float2x2 AgesPetzvalTransform(float2 bokehCenterClip, bool forGather)
{
    float2x2 identity = float2x2(1.0f, 0.0f, 0.0f, 1.0f);
    const float petzval = dof_petzval.x;
    if (petzval == 0.0f)
        return identity;
    const float2 extents = dof_petzval.zw;
    const float radius = dof_barrel.x * min(extents.x, extents.y);
    const float2 boxToBokeh = sign(bokehCenterClip) * max(abs(bokehCenterClip) - extents + radius, 0.0f);
    float bokehDistance = max(0.0f, length(boxToBokeh));
    const float2 normal = boxToBokeh / max(bokehDistance, 1.0e-12f);
    bokehDistance = max(0.0f, bokehDistance - radius);
    if (bokehDistance <= 0.0f)
        return identity;
    const float intensity = pow(bokehDistance, dof_petzval.y);
    const float stretch = forGather ? rcp(1.0f + abs(petzval) * intensity) : 1.0f + abs(petzval) * intensity;
    const float2 tangent = float2(normal.y, -normal.x);
    const float2x2 toSagittal = float2x2(normal.x, normal.y, tangent.x, tangent.y);
    const bool mask = petzval > 0.0f;
    const float2x2 scale = float2x2(mask ? stretch : 1.0f, 0.0f, 0.0f, !mask ? stretch : 1.0f);
    return mul(mul(toSagittal, scale), transpose(toSagittal));
}

// ---- Bokeh tables (DOFBokehLUT.usf). Kernels BuildBokehTables call these.

float AgesCocToBokehEdgeFactor(float pixelAngle)
{
    const float blades = max(dof_aperture.x, 3.0f);
    const uint shape = (uint)(dof_aperture.z + 0.5f);
    const float edgeId = floor(pixelAngle * rcp(2.0f * AGES_DOF_PI) * blades);
    const float edgeAngle = (edgeId + 0.5f) * (2.0f * AGES_DOF_PI) * rcp(blades);
    const float alpha = pixelAngle - edgeAngle;
    if (shape == 0u)
        return 1.0f;
    if (shape == 1u)
        return dof_blades.y / cos(alpha);
    const float d = dof_blades.w, r = dof_blades.z;
    const float b = 2.0f * d * cos(alpha);
    const float c = d * d - r * r;
    return (-b + sqrt(b * b - 4.0f * c)) * 0.5f;
}

void AgesRingCoordinate(float2 c, out float ringRadius, out float ringSampleId)
{
    float2 dial = c;
    float dialId = 0.0f;
    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        if (dial.x < 0.0f || dial.y < 0.0f)
        {
            dial = float2(dial.y, -dial.x);
            dialId += 1.0f;
        }
    }
    ringRadius = max(abs(dial.x), abs(dial.y));
    ringSampleId = dialId * 2.0f * ringRadius;
    if (dial.x > dial.y)
        ringSampleId += dial.y;
    else
        ringSampleId += 2.0f * ringRadius - dial.x;
}

float2 AgesBokehSamplePosition(uint2 texel)
{
    const float lutSize = (float)AgesDofLutSize();
    const float2 relative = (float2)texel - lutSize * 0.5f;
    const float blades = max(dof_aperture.x, 3.0f);
    const uint shape = (uint)(dof_aperture.z + 0.5f);
    const float rotation = dof_aperture.y;
    float ringRadius, ringSampleId;
    AgesRingCoordinate(relative, ringRadius, ringSampleId);
    const float ringSampleCount = max(1.0f, ringRadius * 8.0f);
    const float pixelAngle = ((ringSampleId + frac(ringRadius * 0.5f)) / ringSampleCount) * (2.0f * AGES_DOF_PI) + AGES_DOF_PI;
    const float edgeId = floor(pixelAngle * rcp(2.0f * AGES_DOF_PI) * blades);
    const float edgeInterp = frac(pixelAngle * rcp(2.0f * AGES_DOF_PI) * blades);
    float2 unitPos = float2(cos(pixelAngle), sin(pixelAngle));
    if (shape == 1u)
    {
        const float a0 = edgeId * ((2.0f * AGES_DOF_PI) / blades) - rotation;
        const float a1 = a0 + ((2.0f * AGES_DOF_PI) / blades);
        unitPos = dof_blades.x * lerp(float2(cos(a0), sin(a0)), float2(cos(a1), sin(a1)), edgeInterp);
    }
    else if (shape == 2u)
    {
        const float beta = asin(clamp(dof_blades.x / dof_blades.z * sin(AGES_DOF_PI / blades), -1.0f, 1.0f));
        const float bladeSample = beta * (edgeInterp * 2.0f - 1.0f);
        const float2 bladePos = float2(dof_blades.z * cos(bladeSample) - dof_blades.w, dof_blades.z * sin(bladeSample));
        const float bladeAngle = (edgeId + 0.5f) * (2.0f * AGES_DOF_PI) / blades - rotation;
        unitPos = float2(bladePos.x * cos(bladeAngle) - bladePos.y * sin(bladeAngle),
                         bladePos.x * sin(bladeAngle) + bladePos.y * cos(bladeAngle));
    }
    float2 position = unitPos * ringRadius;
    position.x *= rcp(AgesDofSqueeze());
    return position;
}

// Table centred on the origin, wrapping (CONFIG_CENTER_BOKEH_AT_UV_ORIGIN).
float AgesBokehEdgeFactor(uint2 texel)
{
    const float lutSize = (float)AgesDofLutSize();
    float2 relative = (float2)texel + 0.5f;
    if (relative.x > lutSize * 0.5f) relative.x -= lutSize;
    if (relative.y > lutSize * 0.5f) relative.y -= lutSize;
    const float angle = atan2(relative.y, relative.x) + dof_aperture.y + AGES_DOF_PI;
    return AgesCocToBokehEdgeFactor(angle);
}

// ---- Gather kernel.

struct AgesGatherSample
{
    float4 color;
    float coc;          // gather pixels
    float distance;
    float intersection;
};

struct AgesGatherInput
{
    uint ringCount;
    float2 centerUV;
    float2 viewportUV;
    float kernelRadius;
    float closestCoc;
    float random0, random1;
    float2 considerCoc0;
    float2 considerAbsCoc;
    float2 invSize;
    float2 maxUV;
    float sampleToPosition;
    float2x2 petzval;
    bool foreground;
    uint layer;      // 0 foreground, 1 background, 2 foreground hole filling
};

struct AgesGatherAccumulator
{
    // Foreground (Jimenez 2014 layers).
    float4 layer0, layer1;
    float weight0, weight1;
    float intersectionSum, foregroundSum;
    bool holeFilling;
    // Background (ring binning buckets).
    float4 prevColor, curColor;
    float prevCoc, prevCocSq, prevWeight;
    float curCoc, curCocSq, curWeight, curTranslucency;
    float borderingRadius;
    bool firstRing;
    // Hole filling (simple accumulator).
    float4 holeColor;
    float holeWeight, nearestForeground;
};

float AgesSampleWeight(float coc)
{
    const float pixelRadius = 0.25f;
    return min(rcp(AGES_DOF_PI * max(coc * coc, 1.0e-8f)), rcp(AGES_DOF_PI * pixelRadius * pixelRadius));
}

AgesGatherSample AgesFetchSample(in AgesGatherInput g, float2 uv)
{
    uv = max(uv, -uv);
    uv = min(uv, 2.0f * g.maxUV - uv);
    uv = min(uv, g.maxUV);
    const float4 raw = _AgesPostGatherIn.SampleLevel(sampler_PointClamp, uv, 0);
    AgesGatherSample s;
    s.color = float4(raw.rgb, 1.0f);
    s.coc = raw.a / AgesDofDivisor();
    s.distance = 0.0f;
    s.intersection = 1.0f;
    return s;
}

float AgesIntersection(float coc, float distance)
{
    return saturate((abs(coc) - distance) + 0.5f);
}

float AgesIsConsidered(in AgesGatherInput g, float coc)
{
    return AgesSaturateAffine(coc, g.considerCoc0) * AgesSaturateAffine(abs(coc), g.considerAbsCoc);
}

float AgesForegroundFading(float coc)
{
    return saturate((-coc) - (AGES_DOF_MAX_RECOMBINE_COC - 1.0f));
}

void AgesAccumulateForeground(inout AgesGatherAccumulator a, in AgesGatherInput g, AgesGatherSample s, float weight)
{
    if (!AgesIsForeground(s.coc))
        s.intersection = 0.0f;
    s.intersection *= AgesForegroundFading(s.coc);
    const float layerId = smoothstep(0.0f, 1.0f, saturate((s.coc - g.closestCoc) * 0.5f));
    const float inLayer1 = layerId, inLayer0 = 1.0f - layerId;
    const float w = s.intersection * weight;
    a.layer1 += s.color * (inLayer1 * w);
    a.weight1 += inLayer1 * w;
    a.layer0 += s.color * (inLayer0 * w);
    a.weight0 += inLayer0 * w;
    a.intersectionSum += s.intersection;
    a.foregroundSum += (AgesIsForeground(s.coc) ? 1.0f : 0.0f) * AgesForegroundFading(s.coc);
}

void AgesAccumulateBackground(inout AgesGatherAccumulator a, in AgesGatherInput g, AgesGatherSample s, float weight)
{
    if (AgesIsForeground(s.coc))
        s.intersection = 0.0f;
    else if (a.holeFilling)
        s.intersection = 1.0f;
    const float considered = AgesIsConsidered(g, s.coc);
    float toPrevious = smoothstep(0.0f, 1.0f, saturate(s.coc - a.borderingRadius + 0.5f));
    if (a.firstRing)
        toPrevious = 0.0f;
    const float toCurrent = 1.0f - toPrevious;
    const float curW = s.intersection * considered * weight * toCurrent;
    a.curColor += s.color * curW;
    a.curCoc += s.coc * curW;
    a.curCocSq += s.coc * (s.coc * curW);
    a.curWeight += curW;
    const float prevW = s.intersection * considered * weight * toPrevious;
    a.prevColor += s.color * prevW;
    a.prevCoc += s.coc * prevW;
    a.prevCocSq += s.coc * (s.coc * prevW);
    a.prevWeight += prevW;
    a.curTranslucency += saturate(s.coc - a.borderingRadius);
}

void AgesAccumulateHole(inout AgesGatherAccumulator a, in AgesGatherInput g, AgesGatherSample s)
{
    if (s.coc < -(AGES_DOF_MAX_RECOMBINE_COC - 1.0f))
    {
        a.nearestForeground = min(a.nearestForeground, s.distance);
    }
    else
    {
        const float w = s.intersection * AgesIsConsidered(g, s.coc);
        a.holeColor += s.color * w;
        a.holeWeight += w;
    }
}

void AgesMergeBucket(inout AgesGatherAccumulator a, float sampleCount)
{
    if (a.curWeight == 0.0f)
        return;
    const float ringOpacity = saturate(1.0f - a.curTranslucency * rcp(sampleCount));
    const float prevCoc = a.prevCoc * rcp(a.prevWeight);
    const float curCoc = a.curCoc * rcp(a.curWeight);
    const float occluding = saturate(prevCoc - curCoc);
    const float factor = (a.prevWeight == 0.0f) ? 0.0f : (1.0f - ringOpacity * occluding);
    a.prevColor = a.prevColor * factor + a.curColor;
    a.prevCoc = a.prevCoc * factor + a.curCoc;
    a.prevCocSq = a.prevCocSq * factor + a.curCocSq;
    a.prevWeight = a.prevWeight * factor + a.curWeight;
}

void AgesAccumulateCenter(inout AgesGatherAccumulator a, in AgesGatherInput g, AgesGatherSample s)
{
    if (g.layer == 2u)
    {
        AgesAccumulateHole(a, g, s);
    }
    else if (g.foreground)
    {
        s.intersection *= AgesForegroundFading(s.coc);
        AgesAccumulateForeground(a, g, s, AgesSampleWeight(s.coc));
        a.holeFilling = AgesIsForeground(s.coc);
    }
    else
    {
        // The centre sample is its own, last, ring.
        a.borderingRadius = (0.5f + 1.0f) * g.kernelRadius * rcp(0.5f + (float)g.ringCount);
        a.firstRing = false;
        AgesAccumulateBackground(a, g, s, AgesSampleWeight(s.coc));
        AgesMergeBucket(a, 1.0f);
    }
}

void AgesAccumulateMirror(inout AgesGatherAccumulator a, in AgesGatherInput g, AgesGatherSample sa, AgesGatherSample sb)
{
    float wa = AgesSampleWeight(sa.coc), wb = AgesSampleWeight(sb.coc);
    if (g.layer == 2u)
    {
        // A foreground sample lends its intersection to the farther one it hides.
        if (AgesIsForeground(sa.coc) && sb.coc > sa.coc)
            sb.intersection = max(sb.intersection, sa.intersection);
        else if (AgesIsForeground(sb.coc) && sa.coc > sb.coc)
            sa.intersection = max(sb.intersection, sa.intersection);
        AgesAccumulateHole(a, g, sa);
        AgesAccumulateHole(a, g, sb);
    }
    else if (g.foreground)
    {
        sa.intersection *= AgesForegroundFading(sa.coc);
        sb.intersection *= AgesForegroundFading(sb.coc);
        if (sb.coc > sa.coc)
        {
            sb.intersection = sa.intersection;
            sb.coc = sa.coc;
            wb = wa;
        }
        else
        {
            sa.intersection = sb.intersection;
            sa.coc = sb.coc;
            wa = wb;
        }
        AgesAccumulateForeground(a, g, sa, wa);
        AgesAccumulateForeground(a, g, sb, wb);
    }
    else
    {
        AgesAccumulateBackground(a, g, sa, wa);
        AgesAccumulateBackground(a, g, sb, wb);
    }
}

float2 AgesSampleConst(uint batchSampleId, float2 c)
{
    return batchSampleId == 1u ? float2(-c.y, c.x) : c;
}

float2 AgesBokehOffset(float2 squarePos, float mirror)
{
    const float lutSize = (float)AgesDofLutSize();
    const float2 uv = 0.5f + (0.5f + mirror * squarePos) / lutSize;
    return _AgesPostBokehPos.SampleLevel(sampler_PointRepeat, uv, 0).xy;
}

void AgesGatherRing(inout AgesGatherAccumulator a, in AgesGatherInput g, uint ringId, bool firstRing)
{
    const uint pairCount = (ringId + 1u) * 4u;
    const uint batchSize = (pairCount % 2u) != 0u ? 1u : 2u;
    const uint batchCount = pairCount / batchSize;
    const uint ringDistance = ringId + 1u;
    const float ringRadius = (float)ringDistance * g.sampleToPosition;
    const float mirror = g.layer == 1u ? -1.0f : 1.0f;
    const float sampleCount = (float)(pairCount * 2u);
    if (g.layer == 1u)
    {
        a.firstRing = firstRing;
        a.borderingRadius = ((float)ringId + 2.5f) * (g.kernelRadius * rcp(0.5f + (float)g.ringCount));
    }

    for (uint batchId = 0u; batchId < batchCount; ++batchId)
    {
        float2 batchSquare;
        if (batchId < ringDistance)
            batchSquare = float2((float)ringDistance, (float)batchId);
        else if (batchId < ringDistance * 3u)
            batchSquare = float2((float)ringDistance - (float)(batchId - ringDistance), (float)ringDistance);
        else
            batchSquare = float2(-(float)ringDistance, (float)ringDistance - (float)(batchId - ringDistance * 3u));
        for (uint batchSampleId = 0u; batchSampleId < batchSize; ++batchSampleId)
        {
            const float2 squarePos = AgesSampleConst(batchSampleId, batchSquare);
            float2 offset[2];
            offset[0] = g.sampleToPosition * AgesBokehOffset(squarePos, mirror);
            offset[1] = g.sampleToPosition * AgesBokehOffset(squarePos, -mirror);
            AgesGatherSample s[2];
            [unroll]
            for (uint k = 0u; k < 2u; ++k)
            {
                offset[k] = mul(offset[k], g.petzval);
                s[k] = AgesFetchSample(g, g.centerUV + offset[k] * g.invSize);
                s[k].distance = ringRadius;
                s[k].intersection = AgesIntersection(s[k].coc, ringRadius);
            }
            AgesAccumulateMirror(a, g, s[0], s[1]);
        }
    }

    if (g.layer == 1u)
    {
        if (firstRing)
        {
            a.prevColor = a.curColor;
            a.prevCoc = a.curCoc;
            a.prevCocSq = a.curCocSq;
            a.prevWeight = a.curWeight;
        }
        else
            AgesMergeBucket(a, sampleCount);
        a.curColor = 0.0f;
        a.curCoc = 0.0f;
        a.curCocSq = 0.0f;
        a.curWeight = 0.0f;
        a.curTranslucency = 0.0f;
    }
}

struct AgesTile
{
    float fgMax, bgMax, fgMin, bgMin; // absolute full resolution pixels
};

AgesTile AgesLoadTile(StructuredBuffer<uint> tiles, uint2 tile)
{
    const uint index = (tile.y * dof_tiles.x + tile.x) * AGES_DOF_TILE_STRIDE;
    AgesTile t;
    t.fgMax = asfloat(tiles[index + 0u]);
    t.bgMax = asfloat(tiles[index + 1u]);
    t.fgMin = asfloat(tiles[index + 2u]);
    t.bgMin = asfloat(tiles[index + 3u]);
    return t;
}

// One gathered layer for the gather pixel `id`. Foreground: colour times alpha, alpha. Background: colour, 1 if any weight.
// layer: 0 foreground, 1 background, 2 foreground hole filling. Foreground: colour times alpha, alpha. Background: colour,
// 1 if any weight; `occlusion` gets the average and variance of the coc it gathered (for the sprites). Hole filling: colour
// to add under the foreground, translucency.
float4 AgesGatherLayer(uint2 id, uint layer, AgesTile tile, out float2 occlusion)
{
    const float divisor = AgesDofDivisor();
    const float border = AGES_DOF_MAX_RECOMBINE_COC - 1.0f;
    const bool foreground = layer == 0u;
    const bool holeFilling = layer == 2u;
    occlusion = float2(0.0f, 1.0f);
    float kernelRadius, closest;
    if (layer == 1u)
    {
        kernelRadius = tile.bgMax / divisor;
        closest = tile.bgMin / divisor;
        if (kernelRadius <= border)
            return 0.0f;
    }
    else
    {
        kernelRadius = tile.fgMax / divisor;
        closest = -kernelRadius;
        const float minimum = tile.fgMin / divisor;
        if (holeFilling)
        {
            // Nothing to fill where the foreground is flat, or far past the slight blur, or small.
            if (kernelRadius - minimum < kernelRadius * AGES_DOF_FAST_GATHER_COC_ERROR || minimum > AGES_DOF_MAX_RECOMBINE_COC ||
                kernelRadius <= border)
                return float4(0.0f, 0.0f, 0.0f, 1.0f);
        }
        else if (kernelRadius <= border)
            return 0.0f;
    }

    AgesGatherInput g;
    g.foreground = foreground;
    g.layer = layer;
    g.ringCount = max(dof_gather.z, 1u);
    g.kernelRadius = kernelRadius;
    g.closestCoc = closest;
    g.invSize = 1.0f / (float2)dof_gather.xy;
    g.maxUV = ((float2)dof_gather.xy - 0.5f) * g.invSize;
    g.viewportUV = ((float2)id + 0.5f) * g.invSize;
    g.random0 = AgesInterleavedNoise(id, 0u);
    g.random1 = AgesInterleavedNoise(id, 1u);
    g.considerCoc0 = foreground ? AgesAffine(-(border - 1.0f), -border)
                   : (holeFilling ? AgesAffine(border, border + 1.0f) : AgesAffine(border - 1.0f, border));
    g.considerAbsCoc = holeFilling ? float2(0.0f, 1.0f) : AgesAffine(border - 1.0f, border);
    const float unitSampleRadius = rcp((float)g.ringCount + 0.5f);
    const float2 randomCircle = (0.48f * sqrt(g.random0)) * float2(cos(2.0f * AGES_DOF_PI * g.random1), sin(2.0f * AGES_DOF_PI * g.random1));
    g.centerUV = g.viewportUV + randomCircle * (kernelRadius * unitSampleRadius) * g.invSize;
    g.sampleToPosition = kernelRadius * unitSampleRadius;
    g.petzval = AgesPetzvalTransform(g.viewportUV * 2.0f - 1.0f, true);

    AgesGatherAccumulator a = (AgesGatherAccumulator)0;
    a.firstRing = false;
    a.nearestForeground = AGES_DOF_EXTREME_COC;
    if (foreground || holeFilling)
    {
        const AgesGatherSample center = AgesFetchSample(g, g.centerUV);
        AgesAccumulateCenter(a, g, center);
        for (uint ring = 0u; ring < g.ringCount; ++ring)
            AgesGatherRing(a, g, ring, ring == 0u);
        if (holeFilling)
        {
            if (a.nearestForeground != AGES_DOF_EXTREME_COC && a.holeWeight > 0.0f)
            {
                const float translucency = a.nearestForeground / kernelRadius;
                return float4(a.holeColor.rgb * AgesSafeRcp(a.holeWeight) * (1.0f - translucency), translucency);
            }
            return float4(0.0f, 0.0f, 0.0f, 1.0f);
        }
        const float totalSamples = 1.0f + 4.0f * (float)g.ringCount * (float)(g.ringCount + 1u);
        const float kernelWeight = AgesSampleWeight(kernelRadius * (((float)g.ringCount + 0.5f) / (float)g.ringCount));
        const float kernelArea = rcp(kernelWeight);
        const float layer0Opacity = saturate((a.weight1 == 0.0f ? 1.0f : 0.0f) + (1.0f / totalSamples) * kernelArea * a.weight0);
        const float4 color = lerp(a.layer1 * AgesSafeRcp(a.weight1), a.layer0 * AgesSafeRcp(a.weight0), layer0Opacity);
        float alpha = a.foregroundSum * rcp(totalSamples);
        alpha = (a.weight0 + a.weight1) > 0.0f ? alpha : 0.0f;
        return float4(color.rgb * alpha, alpha);
    }
    // Background: the largest ring first, the centre last.
    for (int ring = (int)g.ringCount - 1; ring >= 0; --ring)
        AgesGatherRing(a, g, (uint)ring, ring == (int)g.ringCount - 1);
    AgesAccumulateCenter(a, g, AgesFetchSample(g, g.centerUV));
    const float inv = AgesSafeRcp(a.prevWeight);
    const float cocAverage = a.prevCoc * inv;
    occlusion = float2(cocAverage, max(max(0.0f, a.prevCocSq * inv - cocAverage * cocAverage), 1.0f));
    return float4(a.prevColor.rgb * inv, a.prevWeight > 0.0f ? 1.0f : 0.0f);
}

// ---- Scatter selection (DOFHybridScatterCompilation.ush and DOFReduce.usf).

float AgesScatterNeighborFactor(float3 color, float2 uv)
{
    const float threshold = 0.7f;
    const float maxColor = AGES_DOF_NEIGHBOR_COMPARE_MAX_COLOR;
    const float3 saturated = min(color, maxColor);
    const float2 invSize = 1.0f / (float2)dof_gather.xy;
    const float2 offsets[4] = { float2(0, -1), float2(-1, 0), float2(1, 0), float2(0, 1) };
    float factor = 0.0f;
    [unroll]
    for (uint i = 0u; i < 4u; ++i)
    {
        const float2 sampleUV = clamp(uv + offsets[i] * invSize, 0.0f, 1.0f);
        const float3 other = min(_AgesPostGatherIn.SampleLevel(sampler_PointClamp, sampleUV, 0).rgb, maxColor);
        const float3 diff = max(saturated - other, 0.0f);
        factor = max(factor, saturate(max(diff.r, max(diff.g, diff.b)) * rcp(threshold) - 1.0f));
    }
    return factor;
}

float AgesScatterLumaFactor(float3 color)
{
    return saturate(AgesLuma4(color) * rcp(0.4f) - 1.0f);
}

// ---- Optical vignetting by the lens barrel (DOFVignetteCommon.ush), per sprite.

// x: aperture diameter mm, y: image distance mm, z, w: sensor size mm. focus in mm in _AgesPostLens2.x.
float4 _AgesPostLens;
float4 _AgesPostLens2;

float4 AgesProjectCylinder(float signedCoc, float2 bokehCenterClip)
{
    const float cocInfinity = max(dof_coc.x / AgesDofDivisor(), 1.0e-4f);
    const float absCoc = max(abs(signedCoc), 1.0e-4f);
    const float ratio = min(signedCoc / cocInfinity, 0.999f);
    const float sampleDepth = _AgesPostLens2.x / (1.0f - ratio);
    const float radiusAtBarrelEnd = lerp(_AgesPostLens.x * 0.5f, 0.0f, dof_barrel.y / sampleDepth);
    const float factor = -1.0f * radiusAtBarrelEnd / absCoc;
    const float2 centerAtBarrelEnd = bokehCenterClip * (_AgesPostLens.zw * 0.5f) * (dof_barrel.z / _AgesPostLens.y) * -1.0f;
    return float4(centerAtBarrelEnd, factor, 1.0f);
}

float AgesBarrelVisibility(float4 barrel, float2 pixelOffset)
{
    if (barrel.w <= 0.0f)
        return 1.0f;
    const float2 atEnd = barrel.xy + pixelOffset * barrel.z;
    return saturate(dof_barrel.y * dof_barrel.y - dot(atEnd, atEnd));
}

#endif
