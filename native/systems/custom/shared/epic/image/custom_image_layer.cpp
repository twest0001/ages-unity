// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/OpImageBlend.h, OpImageLayer.cpp,
//           CodeRunnerTasked.cpp (layer and compose tasks), OpImageCompose.cpp, OpImageMultiCompose.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <string.h>

#include "../internal/kernel_util.hpp"
#include "ages/ages_customc.h" /* the blend mode values */

namespace ages {
namespace custom {
namespace {

constexpr uint8_t BLEND_NONE = 255; /* the channel is left as in the base */

uint32_t screen(uint32_t b, uint32_t s) { return 255u - (((255u - b) * (255u - s)) >> 8); }
uint32_t hard_light(uint32_t b, uint32_t s)
{
    const uint32_t v = s > 128 ? 255u - (((255u - b) * (255u - 2u * (s - 128u))) >> 8) : (b * (2u * s)) >> 8;
    return v < 255u ? v : 255u;
}
uint32_t burn(uint32_t b, uint32_t s)
{
    const int32_t v = 255 - int32_t(((255u - b) << 8) / (s + 1u));
    return v > 0 ? uint32_t(v) : 0u;
}

/* One channel of one blend mode (UE's BlendChannel family). `mask` < 0: none.
 * Each mode keeps UE's rounding; results over 255 are clamped. */
uint8_t blend_channel(uint8_t mode, uint32_t base, uint32_t blended, int32_t mask)
{
    uint32_t v;
    switch (mode) {
    case AGES_CUSTOMC_BLEND_MULTIPLY: v = (base * blended) / 255u; break;
    case AGES_CUSTOMC_BLEND_SOFT_LIGHT:
        v = ((255u - base) * ((base * blended) >> 8) + base * screen(base, blended)) >> 8;
        break;
    case AGES_CUSTOMC_BLEND_HARD_LIGHT: v = hard_light(base, blended); break;
    case AGES_CUSTOMC_BLEND_BURN: v = burn(base, blended); break;
    case AGES_CUSTOMC_BLEND_DODGE: v = (base << 8) / (256u - blended); break;
    case AGES_CUSTOMC_BLEND_SCREEN: v = screen(base, blended); break;
    case AGES_CUSTOMC_BLEND_OVERLAY: v = (base * (base + ((2u * blended * (255u - base)) >> 8))) >> 8; break;
    case AGES_CUSTOMC_BLEND_LIGHTEN: v = base + ((blended * (255u - base)) >> 8); break;
    default: v = blended; break;
    }
    if (v > 255u) v = 255u;
    if (mask >= 0) {
        const uint32_t mixed = (255u - uint32_t(mask)) * base + uint32_t(mask) * v;
        const bool by_255 = mode == AGES_CUSTOMC_BLEND_BLEND || mode == AGES_CUSTOMC_BLEND_MULTIPLY;
        v = by_255 ? mixed / 255u : mixed >> 8;
    }
    return uint8_t(v);
}

void combine_normal(const uint8_t* base, const uint8_t* blended, int32_t mask, uint8_t* out)
{
    float a[3], b[3], plain[3];
    for (int i = 0; i < 3; ++i) {
        plain[i] = float(base[i]) / 255.0f * 2.0f - 1.0f;
        a[i] = plain[i];
        b[i] = float(blended[i]) / 255.0f * 2.0f - 1.0f;
    }
    a[2] += 1.0f;
    b[0] = -b[0];
    b[1] = -b[1];
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    float n[3];
    for (int i = 0; i < 3; ++i) n[i] = a[i] * d - b[i] * a[2];
    if (mask >= 0) {
        const float m = float(mask) / 255.0f;
        for (int i = 0; i < 3; ++i) n[i] = plain[i] + (n[i] - plain[i]) * m;
    }
    const float length = __builtin_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int i = 0; i < 3; ++i) {
        const float v = length > 1e-8f ? n[i] / length : (i == 2 ? 1.0f : 0.0f);
        const float c = (v + 1.0f) * 0.5f * 255.0f;
        out[i] = uint8_t(c > 0.0f ? (c < 255.0f ? c : 255.0f) : 0.0f);
    }
}

bool plain(const Image& image) { return !image.empty() && pixel_size(image); }

/* Layer with an image (`blended`) or, when it is null, with `constant`. */
bool layer(const Context& context, Image& out, const Image& base, const Image* blended, const uint8_t* constant,
           const Image* mask, uint8_t blend, uint8_t blend_alpha, uint8_t alpha_source_channel, uint8_t flags)
{
    if (!plain(base)) return kernel_fail(context, "layer: unsupported base format");
    if (blended && (!plain(*blended) || blended->width != base.width || blended->height != base.height))
        return kernel_fail(context, "layer: blended image differs in size");
    if (mask && (mask->format != AGES_CUSTOM_FORMAT_L8 || mask->width != base.width || mask->height != base.height))
        return kernel_fail(context, "layer: the mask must be L8 and the base's size");
    if (!image_init(out, base.width, base.height, base.mips, base.format))
        return kernel_fail(context, "layer: too large");

    /* A source with fewer mips: blend mip 0 and rebuild the rest. */
    const bool one_mip = (blended && blended->mips < base.mips) || (mask && mask->mips < base.mips);
    const uint32_t pixel = pixel_size(base);
    const uint32_t count = one_mip ? uint32_t(base.width) * base.height : uint32_t(base.data.Num()) / pixel;
    const uint32_t blended_pixel = blended ? pixel_size(*blended) : 0;
    memcpy(out.data.GetData(), base.data.GetData(), size_t(base.data.Num()));

    for_range(context, count, 4096, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i) {
            const uint8_t* from = base.data.GetData() + uint64_t(i) * pixel;
            uint8_t* to = out.data.GetData() + uint64_t(i) * pixel;
            uint8_t s[4] = {0, 0, 0, 255};
            if (blended) {
                const uint8_t* p = blended->data.GetData() + uint64_t(i) * blended_pixel;
                s[0] = p[0];
                s[1] = blended_pixel > 1 ? p[1] : p[0];
                s[2] = blended_pixel > 2 ? p[2] : (blended_pixel > 1 ? 0 : p[0]);
                s[3] = blended_pixel > 3 ? p[3] : 255;
            } else {
                memcpy(s, constant, 4);
            }
            int32_t m = mask ? int32_t(mask->data[int32(i)]) : -1;
            if (flags & LAYER_MASK_FROM_BLENDED) m = alpha_source_channel == 0 ? s[0] : s[3];

            uint8_t b[3] = {from[0], pixel > 1 ? from[1] : from[0], pixel > 2 ? from[2] : from[0]};
            if ((flags & LAYER_BASE_RGB_FROM_ALPHA) && pixel > 3) b[0] = b[1] = b[2] = from[3];
            if (flags & LAYER_BLENDED_RGB_FROM_ALPHA) s[0] = s[1] = s[2] = s[3];

            if (blend == AGES_CUSTOMC_BLEND_NORMAL_COMBINE) {
                if (pixel >= 3) combine_normal(b, s, m, to);
                continue;
            }
            if (pixel == 1 && blended_pixel != 1) s[0] = uint8_t((77u * s[0] + 150u * s[1] + 29u * s[2]) >> 8);
            for (uint32_t c = 0; c < pixel && c < 3; ++c) to[c] = blend_channel(blend, b[c], s[c], m);
            if (pixel > 3) {
                const uint8_t mode = (flags & LAYER_APPLY_TO_ALPHA) ? blend : blend_alpha;
                if (mode != BLEND_NONE) to[3] = blend_channel(mode, from[3], s[3], m);
            }
        }
    });

    if (one_mip && out.mips > 1) {
        Image top, chain;
        if (!image_init(top, out.width, out.height, 1, out.format)) return false;
        memcpy(top.data.GetData(), out.data.GetData(), size_t(top.data.Num()));
        if (!op_image_mipmap(context, chain, top, out.mips, 0, 0)) return false;
        out = chain;
    }
    return true;
}

const Block* find_block(const Layout& layout, uint64_t id)
{
    for (const Block& block : layout.blocks)
        if (block.id == id) return &block;
    return nullptr;
}

/* Writes `block` over the pixel rectangle of mip 0, resizing and converting it. */
bool paste(const Context& context, Image& out, const Image& block, const Image* mask, uint32_t x, uint32_t y,
           uint32_t width, uint32_t height)
{
    if (!width || !height || x + width > out.width || y + height > out.height)
        return kernel_fail(context, "compose: block outside the image");
    Image resized, resized_mask;
    const Image* use = &block;
    if (block.width != width || block.height != height) {
        if (!op_image_resize(context, resized, block, uint16_t(width), uint16_t(height))) return false;
        use = &resized;
    }
    if (mask && (mask->width != width || mask->height != height)) {
        if (!op_image_resize(context, resized_mask, *mask, uint16_t(width), uint16_t(height))) return false;
        mask = &resized_mask;
    }
    if (mask && mask->format != AGES_CUSTOM_FORMAT_L8) return kernel_fail(context, "compose: the mask must be L8");
    Image converted;
    if (use->format != out.format) {
        if (!op_image_pixel_format(context, converted, *use, out.format)) return false;
        use = &converted;
    }
    const uint32_t pixel = pixel_size(out);
    for_range(context, height, 16, [&](uint32_t begin, uint32_t end) {
        for (uint32_t row = begin; row < end; ++row) {
            uint8_t* to = out.data.GetData() + (uint64_t(y + row) * out.width + x) * pixel;
            const uint8_t* from = use->data.GetData() + uint64_t(row) * width * pixel;
            if (!mask) {
                memcpy(to, from, size_t(width) * pixel);
                continue;
            }
            for (uint32_t col = 0; col < width; ++col)
                for (uint32_t c = 0; c < pixel; ++c)
                    to[col * pixel + c] = blend_channel(AGES_CUSTOMC_BLEND_BLEND, to[col * pixel + c], from[col * pixel + c],
                                                        mask->data[int32(row * width + col)]);
        }
    });
    return true;
}

/* A copy of `base` in `format` holding mip 0 only, ready to paste into. */
bool compose_target(const Context& context, Image& out, const Image& base, uint8_t format)
{
    Image top;
    if (!image_init(top, base.width, base.height, 1, base.format)) return false;
    memcpy(top.data.GetData(), base.data.GetData(), size_t(top.data.Num()));
    if (format == base.format) {
        out = top;
        return true;
    }
    return op_image_pixel_format(context, out, top, format);
}

/* Rebuilds the mips the base had. */
bool finish_compose(const Context& context, Image& out, Image& top, uint8_t mips)
{
    if (mips <= 1) {
        out = top;
        return true;
    }
    return op_image_mipmap(context, out, top, mips, 0, 0);
}

} // namespace

bool op_image_layer(const Context& context, Image& out, const Image& base, const Image& blended, const Image* mask,
                    uint8_t blend, uint8_t blend_alpha, uint8_t alpha_source_channel, uint8_t flags)
{
    return layer(context, out, base, &blended, nullptr, mask, blend, blend_alpha, alpha_source_channel, flags);
}

bool op_image_layer_color(const Context& context, Image& out, const Image& base, const FVector4f& color,
                          const Image* mask, uint8_t blend, uint8_t blend_alpha, uint8_t alpha_source_channel,
                          uint8_t flags)
{
    const float v[4] = {color.X, color.Y, color.Z, color.W};
    uint8_t c[4];
    for (int i = 0; i < 4; ++i) c[i] = uint8_t(v[i] > 0.0f ? (v[i] < 1.0f ? v[i] * 255.0f : 255.0f) : 0.0f);
    return layer(context, out, base, nullptr, c, mask, blend, blend_alpha, alpha_source_channel, flags);
}

bool op_image_compose(const Context& context, Image& out, const Image& base, const Image& block, const Image* mask,
                      const Layout& layout_, uint64_t block_id)
{
    if (!plain(base) || !plain(block) || !layout_.grid_x || !layout_.grid_y)
        return kernel_fail(context, "compose: bad input");
    const Block* b = find_block(layout_, block_id);
    if (!b) {
        out = base;
        return true;
    }
    /* The wider of the two formats (ids grow with the channel count). */
    const uint8_t format = base.format > block.format ? base.format : block.format;
    Image top;
    if (!compose_target(context, top, base, format)) return false;
    const uint32_t bx = base.width / layout_.grid_x, by = base.height / layout_.grid_y;
    if (!paste(context, top, block, mask, b->min_x * bx, b->min_y * by, b->size_x * bx, b->size_y * by)) return false;
    return finish_compose(context, out, top, base.mips);
}

bool op_image_multi_compose(const Context& context, Image& out, const Image& base, const Image& source,
                            const Layout& layout_, const Layout& source_layout, const ImageMultiComposeArgs&)
{
    if (!plain(base) || !plain(source) || !layout_.grid_x || !layout_.grid_y || !source_layout.grid_x ||
        !source_layout.grid_y)
        return kernel_fail(context, "multi-compose: bad input");
    const uint8_t format = base.format > source.format ? base.format : source.format;
    Image top;
    if (!compose_target(context, top, base, format)) return false;
    const uint32_t bx = base.width / layout_.grid_x, by = base.height / layout_.grid_y;
    const uint32_t sx = source.width / source_layout.grid_x, sy = source.height / source_layout.grid_y;
    for (const Block& from : source_layout.blocks) {
        const Block* to = find_block(layout_, from.id);
        if (!to) continue;
        Image part;
        if (!op_image_crop(context, part, source, uint16_t(from.min_x * sx), uint16_t(from.min_y * sy),
                           uint16_t(from.size_x * sx), uint16_t(from.size_y * sy)))
            return false;
        if (!paste(context, top, part, nullptr, to->min_x * bx, to->min_y * by, to->size_x * bx, to->size_y * by))
            return false;
    }
    return finish_compose(context, out, top, base.mips);
}

} // namespace custom
} // namespace ages
