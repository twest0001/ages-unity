// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Accessors over the 512-byte frame constants. The word offsets are the scalar and
// vector members of the original uniform parameter block, in declaration order,
// under HLSL cbuffer packing; the native library writes the same table
// (native/systems/vsm/epic/vsm_gpu_layout.h).
#ifndef AGES_VSM_UNIFORMS_HLSL
#define AGES_VSM_UNIFORMS_HLSL

#include "../Contract/AgesVsmGpu.hlsl"

cbuffer _AgesVsmConstants
{
    uint4 _AgesVsmConstantRows[AGES_VSM_FRAME_CONSTANT_WORDS / 4];
};

#define AGES_VSM_WORD(i)    _AgesVsmConstantRows[(i) >> 2][(i) & 3]
#define AGES_VSM_FWORD(i)   asfloat(AGES_VSM_WORD(i))
#define AGES_VSM_IWORD(i)   asint(AGES_VSM_WORD(i))

uint   AgesVsmNumFullShadowMaps()                  { return AGES_VSM_WORD(0); }
uint   AgesVsmNumSinglePageShadowMaps()            { return AGES_VSM_WORD(1); }
uint   AgesVsmMaxPhysicalPages()                   { return AGES_VSM_WORD(2); }
uint   AgesVsmNumShadowMapSlots()                  { return AGES_VSM_WORD(3); }
uint   AgesVsmStaticCachedArrayIndex()             { return AGES_VSM_WORD(4); }
uint   AgesVsmStaticHzbArrayIndex()                { return AGES_VSM_WORD(5); }
uint   AgesVsmPhysicalPageRowMask()                { return AGES_VSM_WORD(6); }
uint   AgesVsmPhysicalPageRowShift()               { return AGES_VSM_WORD(7); }
uint   AgesVsmPackedShadowMaskMaxLightCount()      { return AGES_VSM_WORD(8); }
float4 AgesVsmRecPhysicalPoolSize()                { return asfloat(_AgesVsmConstantRows[3]); }
int2   AgesVsmPhysicalPoolSize()                   { return asint(_AgesVsmConstantRows[4].xy); }
int2   AgesVsmPhysicalPoolSizePages()              { return asint(_AgesVsmConstantRows[4].zw); }
uint   AgesVsmPageTableRowShift()                  { return AGES_VSM_WORD(20); }
uint   AgesVsmPageTableRowMask()                   { return AGES_VSM_WORD(21); }
float4 AgesVsmPageTableTextureSizeInvSize()        { return asfloat(_AgesVsmConstantRows[6]); }
float4 AgesVsmPageReceiverMaskTextureSizeInvSize() { return asfloat(_AgesVsmConstantRows[7]); }
uint   AgesVsmExcludeNonClusteredFromCoarsePages() { return AGES_VSM_WORD(32); }
float  AgesVsmCoarsePagePixelThresholdDynamic()    { return AGES_VSM_FWORD(33); }
float  AgesVsmCoarsePagePixelThresholdStatic()     { return AGES_VSM_FWORD(34); }
float  AgesVsmCoarsePagePixelThresholdDynamicCluster() { return AGES_VSM_FWORD(35); }
uint   AgesVsmSceneFrameNumber()                   { return AGES_VSM_WORD(36); }
float  AgesVsmGlobalResolutionLodBias()            { return AGES_VSM_FWORD(37); }
int    AgesVsmMipModeLocal()                       { return AGES_VSM_IWORD(38); }
float  AgesVsmScreenRayLength()                    { return AGES_VSM_FWORD(39); }
float  AgesVsmNormalBias()                         { return AGES_VSM_FWORD(40); }
uint   AgesVsmSmrtAdaptiveRayCount()               { return AGES_VSM_WORD(41); }
int    AgesVsmSmrtRayCountLocal()                  { return AGES_VSM_IWORD(42); }
int    AgesVsmSmrtSamplesPerRayLocal()             { return AGES_VSM_IWORD(43); }
float  AgesVsmSmrtExtrapolateMaxSlopeLocal()       { return AGES_VSM_FWORD(44); }
float  AgesVsmSmrtTexelDitherScaleLocal()          { return AGES_VSM_FWORD(45); }
float  AgesVsmSmrtMaxSlopeBiasLocal()              { return AGES_VSM_FWORD(46); }
float  AgesVsmSmrtCotMaxRayAngleFromLight()        { return AGES_VSM_FWORD(47); }
int    AgesVsmSmrtRayCountDirectional()            { return AGES_VSM_IWORD(48); }
int    AgesVsmSmrtSamplesPerRayDirectional()       { return AGES_VSM_IWORD(49); }
float  AgesVsmSmrtExtrapolateMaxSlopeDirectional() { return AGES_VSM_FWORD(50); }
float  AgesVsmSmrtTexelDitherScaleDirectional()    { return AGES_VSM_FWORD(51); }
float  AgesVsmSmrtRayLengthScaleDirectional()      { return AGES_VSM_FWORD(52); }
uint   AgesVsmSmrtHairRayCount()                   { return AGES_VSM_WORD(53); }
float4 AgesVsmRecFilterablePhysicalPoolSize()      { return asfloat(_AgesVsmConstantRows[14]); }
uint   AgesVsmMaxLightGridEntryIndex()             { return AGES_VSM_WORD(60); }
uint   AgesVsmDirectionalLightIdCount()            { return AGES_VSM_WORD(61); }

#endif // AGES_VSM_UNIFORMS_HLSL
