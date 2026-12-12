// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessFFTBloom.cpp
//           (frequency-domain size: kernel support padding and power-of-two rounding)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: the downscale is an integer divisor and the transform is also limited
// by the quality block. Not compiled yet.

#include "epic/post_epic.hpp"

#include <math.h>

namespace post_epic {
namespace {

constexpr uint32_t kMaxScanLineLength = 4096u; // GPUFFT::MaxScanLineLength

uint32_t round_up_pow2(uint32_t v, uint32_t max_size)
{
    uint32_t p = 1u;
    while (p < v && p < max_size) p *= 2u;
    return p;
}

} // namespace

void bloom_fft_size(uint32_t view_width, uint32_t view_height, uint32_t divisor, float size, float buffer_scale,
                    uint32_t max_size, uint32_t* out_width, uint32_t* out_height)
{
    const uint32_t d = divisor != 0u ? divisor : 1u;
    const uint32_t image_w = (view_width + d - 1u) / d;
    const uint32_t image_h = (view_height + d - 1u) / d;
    const uint32_t max_dim = image_w > image_h ? image_w : image_h;

    const float support = size < 0.0f ? 0.0f : (size > 1.0f ? 1.0f : size);
    const float clamp_scale = buffer_scale < 0.0f ? 0.0f : (buffer_scale > 1.0f ? 1.0f : buffer_scale);
    const float padding_scale = clamp_scale > 0.0f && clamp_scale < support ? clamp_scale : support;
    uint32_t padding = static_cast<uint32_t>(ceilf(0.5f * padding_scale * static_cast<float>(image_w)));
    if (max_dim < kMaxScanLineLength && max_dim + padding > kMaxScanLineLength) padding = kMaxScanLineLength - max_dim;

    const uint32_t kernel = static_cast<uint32_t>(ceilf(support * static_cast<float>(max_dim)));
    const uint32_t padded_w = image_w + padding > kernel ? image_w + padding : kernel;
    const uint32_t padded_h = image_h + padding > kernel ? image_h + padding : kernel;

    const uint32_t limit = max_size < kMaxScanLineLength ? max_size : kMaxScanLineLength;
    *out_width = round_up_pow2(padded_w, limit);
    *out_height = round_up_pow2(padded_h, limit);
}

} // namespace post_epic
