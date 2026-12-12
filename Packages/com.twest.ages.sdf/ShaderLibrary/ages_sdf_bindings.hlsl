// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every GPU resource of the sdf shaders, by fixed name. Define a macro before
// including to declare a resource another way.
#ifndef AGES_SDF_BINDINGS_HLSL
#define AGES_SDF_BINDINGS_HLSL

#include "Generated/ages_sdf_types.g.hlsl"

#ifndef AGES_SDF_PAGE_ATLAS_DECLARED
Texture3D<float> _AgesSdfPageAtlas;
#endif

StructuredBuffer<AgesSdfGpuObject> _AgesSdfObjects;
StructuredBuffer<AgesSdfGpuAssetMip> _AgesSdfAssetMips;
StructuredBuffer<uint> _AgesSdfIndirection;
Texture3D<float> _AgesSdfBrickAtlas;
Texture3D<uint> _AgesSdfPageTable;
Texture3D<float> _AgesSdfCoarse;
SamplerState sampler_AgesSdfLinearClamp;

#endif
