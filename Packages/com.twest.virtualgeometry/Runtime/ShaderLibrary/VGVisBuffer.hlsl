// CONTRACT FILE (lead-owned). Visibility buffer format.
//
// One 64-bit value per pixel in a raw buffer (_VGVisBuffer, width*height*8 bytes, row-major, y down like SV_Position).
//   high 32 bits: asuint(device depth). Unity on D3D12/Vulkan/Metal uses reversed Z (near = 1, far = 0) and
//                 depth >= 0, so a larger uint is closer and a 64-bit atomic MAX does the depth test.
//   low 32 bits : vis ID = triangle (bits 0-6) | slot (bits 7-30) | HW-list flag (bit 31).
// Clear value: 0 (depth 0 = far plane = "empty"). A pixel is covered iff its depth word != 0.
// Little-endian: Load2(offset) returns uint2(lowWord = visId, highWord = depthBits).
//
// Reading (resolve, HZB build) needs no 64-bit support: use VGVisBufferLoad on a ByteAddressBuffer.
// Writing needs 64-bit buffer atomics: the shader declares the (Raw, stride-4) buffer as
//     RWStructuredBuffer<uint64_t> _VGVisBuffer;
// contains
//     #pragma require int64bufferatomics
//     #pragma use_dxc
// and defines VG_VISBUFFER_WRITE before including this file. Do NOT use RWByteAddressBuffer.InterlockedMax64:
// on Vulkan/RADV it compiled to a 32-bit atomic and lost the depth word (Track C spike, 2026-12-10).
// Open question: D3D12 is untested with a stride-8 structured view of a Raw stride-4 buffer; if it rejects it,
// VGViewResources must allocate the vis buffer as Raw | Structured with stride 8. Hosts check ComputeShader.IsSupported(kernel)
// and fall back (see DESIGN.md "Unity gaps") when it fails.
#ifndef VG_VISBUFFER_INCLUDED
#define VG_VISBUFFER_INCLUDED

uint  VGPixelIndex(uint2 pixel)   { return pixel.y * (uint)_VGViewport.x + pixel.x; }
uint  VGPixelByteOffset(uint2 px) { return VGPixelIndex(px) * 8u; }

uint VGPackVisId(uint slot, uint tri, bool hardware)
{
    return (tri & 0x7Fu) | ((slot & 0xFFFFFFu) << VG_VISID_TRIANGLE_BITS) | (hardware ? VG_VISID_HW_BIT : 0u);
}
uint VGVisIdTriangle(uint id)   { return id & 0x7Fu; }
uint VGVisIdSlot(uint id)       { return (id >> VG_VISID_TRIANGLE_BITS) & 0xFFFFFFu; }
bool VGVisIdIsHardware(uint id) { return (id & VG_VISID_HW_BIT) != 0u; }

struct VGVisSample
{
    bool  covered;
    float depth;   // device depth, reversed Z
    uint  visId;
};

VGVisSample VGDecodeVisSample(uint2 raw)
{
    VGVisSample s;
    s.visId = raw.x;
    s.depth = asfloat(raw.y);
    s.covered = raw.y != 0u;
    return s;
}

// Works on both ByteAddressBuffer and RWByteAddressBuffer (macro, not function, to avoid overloads).
#define VGVisBufferLoad(buf, pixel) VGDecodeVisSample((buf).Load2(VGPixelByteOffset(pixel)))

#ifdef VG_VISBUFFER_WRITE
// buf must be a RWStructuredBuffer<uint64_t> bound to the Raw _VGVisBuffer (RWByteAddressBuffer.InterlockedMax64 acts as 32-bit on Vulkan/RADV). depth = clip.z / clip.w (reversed Z, clamped to [0,1]).
#define VGVisBufferWrite(buf, pixel, depth, visId) \
    InterlockedMax((buf)[VGPixelIndex(pixel)], (((uint64_t)asuint(saturate(depth))) << 32) | (uint64_t)(visId))
#endif

#endif // VG_VISBUFFER_INCLUDED
