// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageMarking.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageManagement.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageOverlap.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Receiver masks: 8 x 8 bits per page saying where this frame's receivers are,
// so that casters are drawn only where a shadow can be seen. The mask texture
// is twice the page table each way; a page owns 2 x 2 words of 4 x 4 bits.
// Mip m + 1 of it goes with mip m of the page flags.
#ifndef AGES_VSM_RECEIVER_MASK_HLSL
#define AGES_VSM_RECEIVER_MASK_HLSL

// The word of a virtual texel, from the mask address of its page (entry * 2).
uint2 AgesVsmReceiverMaskWord(uint2 pageMaskAddress, uint2 virtualAddress)
{
    return pageMaskAddress + ((virtualAddress >> (AGES_VSM_LOG2_PAGE_SIZE - 1u)) & 1u);
}

uint AgesVsmReceiverMaskBit(uint2 virtualAddress)
{
    const uint2 address = (virtualAddress >> (AGES_VSM_LOG2_PAGE_SIZE - AGES_VSM_LOG2_RECEIVER_MASK_SIZE))
        & AGES_VSM_RECEIVER_MASK_SUBMASK;
    return 1u << (address.y * 4u + address.x);
}

// Two 4 x 4 masks side by side (8 x 4 bits) into 4 x 2 bits.
uint AgesVsmMipMask8x4(uint2 mask2x1)
{
    uint packed = mask2x1.x | (mask2x1.y << 16u);
    packed |= packed >> 4u;             // merge rows
    packed |= packed >> 1u;             // merge columns
    packed &= 0x5050505u;
    packed |= packed >> 1u;             // close the gaps
    packed &= 0x3030303u;
    packed |= packed >> 4u;             // fold the rows down
    packed |= packed >> 14u;
    return packed & 0xFFu;
}

// Four words, in gather order, into one.
uint AgesVsmMipMask8x8(uint4 mask2x2)
{
    return (AgesVsmMipMask8x4(mask2x2.xy) << 8u) | AgesVsmMipMask8x4(mask2x2.wz);
}

// One word into the quarter of its parent that fracPosition names.
uint AgesVsmMipMask4x4(uint mask4x4, uint2 fracPosition)
{
    const uint mask2x2 = AgesVsmMipMask8x4(uint2(mask4x4, 0u)) & 0x33u;
    return mask2x2 << (fracPosition.y * 8u + fracPosition.x * 2u);
}

uint AgesVsmBitField(uint width, uint location)
{
    return ((1u << (width & 31u)) - 1u) << (location & 31u);
}

// True if a bit of the inclusive rect [lo, hi], within the 8 x 8 bits of four
// words in gather order, is set.
bool AgesVsmIntersectMask8x8(uint4 mask2x2, uint2 lo, uint2 hi)
{
    const uint xMask8 = AgesVsmBitField(hi.x - lo.x + 1u, lo.x);
    const uint xMaskLow = xMask8 & 0xFu, xMaskHigh = xMask8 >> 4u;

    // One bit per nibble of an eight row mask.
    const uint minY4 = lo.y << 2u;
    const uint yMask8 = AgesVsmBitField((hi.y << 2u) - minY4 + 1u, minY4);
    const uint rowLow = 0x1111u & yMask8, rowHigh = 0x1111u & (yMask8 >> 16u);

    // x: (-, +) y: (+, +) z: (+, -) w: (-, -)
    const uint4 test = uint4(xMaskLow * rowHigh, xMaskHigh * rowHigh, xMaskHigh * rowLow, xMaskLow * rowLow);
    return any((mask2x2 & test) != 0u);
}

#endif // AGES_VSM_RECEIVER_MASK_HLSL
