// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Default (plain HLSL) forms of the resource binding macros the
// VSM kernels declare their resources with. An adapter that needs other forms
// defines them before including anything else.
#ifndef AGES_VSM_BINDINGS_HLSL
#define AGES_VSM_BINDINGS_HLSL

#ifndef AGES_VSM_TEXTURE2D_UINT
#define AGES_VSM_TEXTURE2D_UINT(name)           Texture2D<uint> name
#endif
#ifndef AGES_VSM_TEXTURE2D_FLOAT
#define AGES_VSM_TEXTURE2D_FLOAT(name)          Texture2D<float> name
#endif
#ifndef AGES_VSM_TEXTURE2D_FLOAT4
#define AGES_VSM_TEXTURE2D_FLOAT4(name)         Texture2D<float4> name
#endif
#ifndef AGES_VSM_TEXTURE2DARRAY_UINT
#define AGES_VSM_TEXTURE2DARRAY_UINT(name)      Texture2DArray<uint> name
#endif
#ifndef AGES_VSM_RWTEXTURE2D_UINT
#define AGES_VSM_RWTEXTURE2D_UINT(name)         RWTexture2D<uint> name
#endif
#ifndef AGES_VSM_RWTEXTURE2D_FLOAT
#define AGES_VSM_RWTEXTURE2D_FLOAT(name)        RWTexture2D<float> name
#endif
#ifndef AGES_VSM_RWTEXTURE2D_FLOAT4
#define AGES_VSM_RWTEXTURE2D_FLOAT4(name)       RWTexture2D<float4> name
#endif
#ifndef AGES_VSM_RWTEXTURE2DARRAY_UINT
#define AGES_VSM_RWTEXTURE2DARRAY_UINT(name)    RWTexture2DArray<uint> name
#endif
#ifndef AGES_VSM_BUFFER
#define AGES_VSM_BUFFER(type, name)             StructuredBuffer<type> name
#endif
#ifndef AGES_VSM_RWBUFFER
#define AGES_VSM_RWBUFFER(type, name)           RWStructuredBuffer<type> name
#endif
#ifndef AGES_VSM_BYTEBUFFER
#define AGES_VSM_BYTEBUFFER(name)               ByteAddressBuffer name
#endif
#ifndef AGES_VSM_RWBYTEBUFFER
#define AGES_VSM_RWBYTEBUFFER(name)             RWByteAddressBuffer name
#endif

#endif // AGES_VSM_BINDINGS_HLSL
