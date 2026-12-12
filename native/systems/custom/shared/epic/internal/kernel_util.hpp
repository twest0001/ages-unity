// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/Operations.h (parallel ranges)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Helpers shared by the kernel files. */
#pragma once

#include "ages/epic/custom_data.hpp"

namespace ages {
namespace custom {

/* f(begin, end) over [0, count). */
template <class F>
void for_range(const Context& context, uint32_t count, uint32_t grain, const F& f)
{
    context.parallel_for(count, grain, [](void* user, uint32_t begin, uint32_t end, uint32_t) {
        (*static_cast<const F*>(user))(begin, end);
    }, const_cast<F*>(&f));
}

inline bool kernel_fail(const Context& context, const char* message)
{
    context.host->log(context.host->user, AGES_LOG_ERROR, "custom", message);
    return false;
}

inline uint16_t mip_size(uint16_t size, uint32_t mip) /* rounds up, as UE's mips do */
{
    return uint16_t((uint32_t(size) + (1u << mip) - 1u) >> mip);
}

inline uint32_t full_mip_count(uint32_t width, uint32_t height)
{
    uint32_t mips = 1;
    for (uint32_t s = width > height ? width : height; s > 1; s = (s + 1) / 2) ++mips;
    return mips;
}

/* An uncompressed format's bytes per pixel, else 0. */
inline uint32_t pixel_size(const Image& image) { return image_bytes_per_pixel(image.format); }

/* Mip `mip` of an uncompressed image. */
inline uint64_t mip_offset(const Image& image, uint32_t mip)
{
    uint64_t offset = 0;
    for (uint32_t i = 0; i < mip; ++i) offset += image_mip_bytes(image.width, image.height, image.format, i);
    return offset;
}

} // namespace custom
} // namespace ages
