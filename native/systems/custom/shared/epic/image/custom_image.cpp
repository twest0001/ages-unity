// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/Image.cpp, OpImagePixelFormat.cpp,
//           OpImageResize.cpp, ImageResizeUtils.cpp, OpImageMipmap.cpp, OpImageSwizzle.cpp, OpImageInvert.h, OpImageSaturate.h,
//           OpImageLuminance.h, OpImageBinarise.h, OpImageColorMap.h, OpImageInterpolate.h, OpImageCrop.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <string.h>

#include "../internal/kernel_util.hpp"

namespace ages {
namespace custom {

uint32_t image_bytes_per_pixel(uint8_t format)
{
    return format >= AGES_CUSTOM_FORMAT_L8 && format <= AGES_CUSTOM_FORMAT_RGBA8 ? format : 0u;
}

uint32_t image_channels(uint8_t format)
{
    switch (format) {
    case AGES_CUSTOM_FORMAT_L8: case AGES_CUSTOM_FORMAT_BC4: return 1;
    case AGES_CUSTOM_FORMAT_RG8: case AGES_CUSTOM_FORMAT_BC5: return 2;
    case AGES_CUSTOM_FORMAT_RGB8: case AGES_CUSTOM_FORMAT_BC1: return 3;
    case AGES_CUSTOM_FORMAT_RGBA8: case AGES_CUSTOM_FORMAT_BC3: return 4;
    default: return 0;
    }
}

uint64_t image_mip_bytes(uint16_t width, uint16_t height, uint8_t format, uint32_t mip)
{
    const uint64_t w = mip_size(width, mip), h = mip_size(height, mip);
    if (const uint32_t pixel = image_bytes_per_pixel(format)) return w * h * pixel;
    if (format < AGES_CUSTOM_FORMAT_BC1 || format > AGES_CUSTOM_FORMAT_BC5) return 0;
    const uint64_t block = format == AGES_CUSTOM_FORMAT_BC1 || format == AGES_CUSTOM_FORMAT_BC4 ? 8 : 16;
    return ((w + 3) / 4) * ((h + 3) / 4) * block;
}

bool image_init(Image& out, uint32_t width, uint32_t height, uint32_t mips, uint8_t format)
{
    if (!width || !height || width > AGES_CUSTOM_MAX_IMAGE_SIZE || height > AGES_CUSTOM_MAX_IMAGE_SIZE ||
        !mips || mips > 15 || !image_channels(format))
        return false;
    uint64_t bytes = 0;
    for (uint32_t mip = 0; mip < mips; ++mip)
        bytes += image_mip_bytes(uint16_t(width), uint16_t(height), format, mip);
    if (bytes > 0x7fffffffull) return false;
    out.width = uint16_t(width);
    out.height = uint16_t(height);
    out.mips = uint8_t(mips);
    out.format = format;
    out.data.SetNumUninitialized(int32(bytes));
    return true;
}

namespace {

/* One pixel as RGBA. L replicates; missing channels are 0, alpha 255. */
void read_rgba(const uint8_t* p, uint8_t format, uint8_t c[4])
{
    c[0] = p[0];
    c[1] = format == AGES_CUSTOM_FORMAT_L8 ? p[0] : p[1];
    c[2] = format == AGES_CUSTOM_FORMAT_L8 ? p[0] : (format == AGES_CUSTOM_FORMAT_RG8 ? 0 : p[2]);
    c[3] = format == AGES_CUSTOM_FORMAT_RGBA8 ? p[3] : 255;
}

uint8_t luminance(const uint8_t* c) { return uint8_t((77u * c[0] + 150u * c[1] + 29u * c[2]) >> 8); }

void write_rgba(uint8_t* p, uint8_t format, const uint8_t c[4])
{
    if (format == AGES_CUSTOM_FORMAT_L8) { p[0] = luminance(c); return; }
    for (uint32_t i = 0; i < image_bytes_per_pixel(format); ++i) p[i] = c[i];
}

bool uncompressed(const Image& image) { return !image.empty() && pixel_size(image); }

/* f(source_pixel, out_pixel) for every pixel of every mip; same dimensions. */
template <class F>
void each_pixel(const Context& context, const Image& source, Image& out, const F& f)
{
    const uint32_t from = pixel_size(source), to = pixel_size(out);
    const uint32_t count = uint32_t(uint32_t(source.data.Num()) / from);
    for_range(context, count, 4096, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i)
            f(source.data.GetData() + uint64_t(i) * from, out.data.GetData() + uint64_t(i) * to);
    });
}

/* Box average of the previous mip. Four-channel pixels use UE's round-up
 * pairwise average, the others (a + b + c + d + 2) / 4. */
void next_mip(const Context& context, const uint8_t* source, uint8_t* out, uint32_t width, uint32_t height,
              uint32_t pixel)
{
    const uint32_t out_width = (width + 1) / 2, out_height = (height + 1) / 2;
    for_range(context, out_height, 16, [&](uint32_t begin, uint32_t end) {
        for (uint32_t y = begin; y < end; ++y) {
            const uint32_t y1 = 2 * y + 1 < height ? 2 * y + 1 : 2 * y;
            for (uint32_t x = 0; x < out_width; ++x) {
                const uint32_t x1 = 2 * x + 1 < width ? 2 * x + 1 : 2 * x;
                const uint8_t* a = source + (uint64_t(2 * y) * width + 2 * x) * pixel;
                const uint8_t* b = source + (uint64_t(2 * y) * width + x1) * pixel;
                const uint8_t* c = source + (uint64_t(y1) * width + 2 * x) * pixel;
                const uint8_t* d = source + (uint64_t(y1) * width + x1) * pixel;
                uint8_t* to = out + (uint64_t(y) * out_width + x) * pixel;
                for (uint32_t k = 0; k < pixel; ++k)
                    to[k] = pixel == 4
                                ? uint8_t((((a[k] + c[k] + 1) >> 1) + ((b[k] + d[k] + 1) >> 1) + 1) >> 1)
                                : uint8_t((a[k] + b[k] + c[k] + d[k] + 2) >> 2);
            }
        }
    });
}

/* Builds mips [first, image.mips) from their predecessors. */
void build_mips(const Context& context, Image& image, uint32_t first)
{
    for (uint32_t mip = first ? first : 1u; mip < image.mips; ++mip)
        next_mip(context, image.data.GetData() + mip_offset(image, mip - 1), image.data.GetData() + mip_offset(image, mip),
                 mip_size(image.width, mip - 1), mip_size(image.height, mip - 1), pixel_size(image));
}

/* One line of UE's fixed-point linear resize (ImageMagnifyX / ImageMinifyX);
 * `step` is the distance between neighbours in bytes. */
void resize_line(const uint8_t* source, uint8_t* out, uint32_t from, uint32_t to, uint64_t source_step,
                 uint64_t out_step, uint32_t channels)
{
    const uint32_t dx = (from << 16) / to;
    uint32_t px16 = 0;
    for (uint32_t x = 0; x < to; ++x, px16 += dx) {
        uint8_t* o = out + x * out_step;
        if (to > from) { /* magnify */
            const uint32_t px = px16 >> 16, next = px + 1 < from ? px + 1 : from - 1;
            const uint32_t f1 = px16 & 0xffff, f0 = 0x10000 - f1;
            for (uint32_t c = 0; c < channels; ++c)
                o[c] = uint8_t((source[px * source_step + c] * f0 + source[next * source_step + c] * f1) >> 16);
        } else { /* minify: average the covered span */
            for (uint32_t c = 0; c < channels; ++c) {
                const uint32_t end16 = px16 + dx;
                uint32_t px = px16 >> 16, sum = 0;
                if (px16 & 0xffff) sum += (0x10000 - (px16 & 0xffff)) * source[(px++) * source_step + c];
                while (px < (end16 >> 16)) sum += uint32_t(source[(px++) * source_step + c]) << 16;
                if (end16 & 0xffff) sum += (end16 & 0xffff) * source[px * source_step + c];
                o[c] = uint8_t(sum / dx);
            }
        }
    }
}

} // namespace

bool op_image_plain_color(const Context& context, Image& out, const FVector4f& color, uint16_t width, uint16_t height,
                          uint8_t format, uint8_t mips)
{
    if (!image_bytes_per_pixel(format) || !image_init(out, width, height, mips ? mips : 1u, format))
        return kernel_fail(context, "plain colour: bad size or format");
    const float v[4] = {color.X, color.Y, color.Z, color.W};
    uint8_t c[4], pixel[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; ++i) c[i] = uint8_t(v[i] > 0.0f ? (v[i] < 1.0f ? v[i] * 255.0f : 255.0f) : 0.0f);
    write_rgba(pixel, format, c);
    const uint32_t size = image_bytes_per_pixel(format);
    for (int32 i = 0; i < out.data.Num(); ++i) out.data[i] = pixel[uint32_t(i) % size];
    return true;
}

bool op_image_pixel_format(const Context& context, Image& out, const Image& source, uint8_t format)
{
    /* Block compressed formats are M2. */
    if (!uncompressed(source) || !image_bytes_per_pixel(format) ||
        !image_init(out, source.width, source.height, source.mips, format))
        return kernel_fail(context, "pixel format: unsupported format");
    each_pixel(context, source, out, [&](const uint8_t* from, uint8_t* to) {
        uint8_t c[4];
        read_rgba(from, source.format, c);
        write_rgba(to, format, c);
    });
    return true;
}

bool op_image_mipmap(const Context& context, Image& out, const Image& source, uint8_t levels, uint8_t, uint32_t)
{
    if (!uncompressed(source)) return kernel_fail(context, "mipmap: unsupported format");
    const uint32_t full = full_mip_count(source.width, source.height);
    uint32_t count = !levels || levels > full ? full : levels;
    if (count < source.mips) count = source.mips;
    if (!image_init(out, source.width, source.height, count, source.format))
        return kernel_fail(context, "mipmap: too large");
    memcpy(out.data.GetData(), source.data.GetData(), size_t(source.data.Num()));
    build_mips(context, out, source.mips);
    return true;
}

namespace {

/* Mip 0 only. UE converts to bytes by truncation (VectorStoreByte4). */
void resize_bilinear(const Context& context, Image& out, const Image& source)
{
    const uint32_t pixel = pixel_size(source), width = out.width;
    const float step_x = float(source.width) / float(out.width), step_y = float(source.height) / float(out.height);
    for_range(context, out.height, 8, [&](uint32_t begin, uint32_t end) {
        for (uint32_t y = begin; y < end; ++y) {
            const float cy = float(y) * step_y;
            const uint32_t y0 = uint32_t(cy) < source.height ? uint32_t(cy) : source.height - 1u;
            const uint32_t y1 = y0 + 1 < source.height ? y0 + 1 : y0;
            const float fy = cy - float(uint32_t(cy));
            const uint8_t* row0 = source.data.GetData() + uint64_t(y0) * source.width * pixel;
            const uint8_t* row1 = source.data.GetData() + uint64_t(y1) * source.width * pixel;
            uint8_t* to = out.data.GetData() + uint64_t(y) * width * pixel;
            for (uint32_t x = 0; x < width; ++x) {
                const float cx = float(x) * step_x;
                const uint32_t x0 = uint32_t(cx) < source.width ? uint32_t(cx) : source.width - 1u;
                const uint32_t x1 = x0 + 1 < source.width ? x0 + 1 : x0;
                const float fx = cx - float(uint32_t(cx));
                for (uint32_t c = 0; c < pixel; ++c) {
                    const float p00 = row0[x0 * pixel + c], p10 = row0[x1 * pixel + c];
                    const float p01 = row1[x0 * pixel + c], p11 = row1[x1 * pixel + c];
                    const float top = fx * (p10 - p00) + p00;
                    const float value = fy * ((fx * (p11 - p01) + p01) - top) + top;
                    to[x * pixel + c] = uint8_t(value > 0.0f ? (value < 255.0f ? value : 255.0f) : 0.0f);
                }
            }
        }
    });
}

} // namespace

/* As UE (ImageResizeLinear): a bilinear sample for reductions under 2x on both
 * axes (ImageResizeUtils.cpp), the separable X-then-Y filter otherwise. */
bool op_image_resize(const Context& context, Image& out, const Image& source, uint16_t width, uint16_t height)
{
    const uint32_t mips = source.mips > 1 ? full_mip_count(width, height) : 1u;
    if (!uncompressed(source) || !image_init(out, width, height, mips, source.format))
        return kernel_fail(context, "resize: bad size or format");
    if (source.width >= width && source.height >= height && source.width < 2u * width &&
        source.height < 2u * height) {
        resize_bilinear(context, out, source);
        build_mips(context, out, 1);
        return true;
    }
    const uint32_t pixel = pixel_size(source);
    TArray<uint8> middle;
    middle.SetNumUninitialized(int32(uint32_t(width) * source.height * pixel));
    for_range(context, source.height, 8, [&](uint32_t begin, uint32_t end) {
        for (uint32_t y = begin; y < end; ++y)
            resize_line(source.data.GetData() + uint64_t(y) * source.width * pixel,
                        middle.GetData() + uint64_t(y) * width * pixel, source.width, width, pixel, pixel, pixel);
    });
    for_range(context, width, 8, [&](uint32_t begin, uint32_t end) {
        for (uint32_t x = begin; x < end; ++x)
            resize_line(middle.GetData() + uint64_t(x) * pixel, out.data.GetData() + uint64_t(x) * pixel,
                        source.height, height, uint64_t(width) * pixel, uint64_t(width) * pixel, pixel);
    });
    build_mips(context, out, 1);
    return true;
}

bool op_image_swizzle(const Context& context, Image& out, uint8_t format, const Image* const* sources,
                      const uint8_t* channels)
{
    const Image* first = nullptr;
    for (int i = 0; i < 4 && !first; ++i) first = sources[i];
    const uint32_t out_pixel = image_bytes_per_pixel(format);
    if (!first || !uncompressed(*first) || !out_pixel) return kernel_fail(context, "swizzle: bad input");

    /* Sources of another size are resized; then only mip 0 is made. */
    Image resized[4];
    const Image* use[4] = {nullptr, nullptr, nullptr, nullptr};
    uint32_t mips = first->mips;
    for (int i = 0; i < 4; ++i) {
        if (!sources[i]) continue;
        if (!uncompressed(*sources[i]) || channels[i] >= pixel_size(*sources[i]))
            return kernel_fail(context, "swizzle: bad source channel");
        use[i] = sources[i];
        if (use[i]->width != first->width || use[i]->height != first->height) {
            if (!op_image_resize(context, resized[i], *sources[i], first->width, first->height)) return false;
            use[i] = &resized[i];
            mips = 1;
        }
        if (use[i]->mips < mips) mips = 1;
    }
    if (!image_init(out, first->width, first->height, mips, format)) return kernel_fail(context, "swizzle: too large");
    memset(out.data.GetData(), 0, size_t(out.data.Num()));
    const uint32_t pixels = uint32_t(out.data.Num()) / out_pixel;
    for (uint32_t c = 0; c < out_pixel; ++c) {
        if (!use[c]) continue;
        const uint32_t in_pixel = pixel_size(*use[c]);
        for_range(context, pixels, 4096, [&](uint32_t begin, uint32_t end) {
            for (uint32_t i = begin; i < end; ++i)
                out.data[int32(i * out_pixel + c)] = use[c]->data[int32(i * in_pixel + channels[c])];
        });
    }
    return true;
}

bool op_image_invert(const Context& context, Image& out, const Image& source)
{
    if (!uncompressed(source) || !image_init(out, source.width, source.height, source.mips, source.format))
        return kernel_fail(context, "invert: unsupported format");
    const uint32_t pixel = pixel_size(source);
    each_pixel(context, source, out, [&](const uint8_t* from, uint8_t* to) {
        for (uint32_t i = 0; i < pixel; ++i) to[i] = i == 3 ? from[i] : uint8_t(255 - from[i]);
    });
    return true;
}

bool op_image_saturate(const Context& context, Image& out, const Image& source, float factor)
{
    if (!uncompressed(source) || pixel_size(source) < 3 ||
        !image_init(out, source.width, source.height, source.mips, source.format))
        return kernel_fail(context, "saturate: needs RGB or RGBA");
    const int32_t f = factor > 0.0f ? (factor < 256.0f ? int32_t(factor * 255.0f) : 65280) : 0;
    const uint32_t pixel = pixel_size(source);
    each_pixel(context, source, out, [&](const uint8_t* from, uint8_t* to) {
        const int32_t lum = (76 * from[0] + 150 * from[1] + 29 * from[2]) / 255;
        for (uint32_t i = 0; i < pixel; ++i) {
            const int32_t v = i == 3 ? from[i] : (from[i] * f + lum * (255 - f)) / 255;
            to[i] = uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v));
        }
    });
    return true;
}

bool op_image_luminance(const Context& context, Image& out, const Image& source)
{
    if (!uncompressed(source) ||
        !image_init(out, source.width, source.height, source.mips, AGES_CUSTOM_FORMAT_L8))
        return kernel_fail(context, "luminance: unsupported format");
    each_pixel(context, source, out, [&](const uint8_t* from, uint8_t* to) {
        uint8_t c[4];
        read_rgba(from, source.format, c);
        *to = source.format == AGES_CUSTOM_FORMAT_L8 ? c[0] : luminance(c);
    });
    return true;
}

bool op_image_binarise(const Context& context, Image& out, const Image& source, float threshold)
{
    if (!uncompressed(source) ||
        !image_init(out, source.width, source.height, source.mips, AGES_CUSTOM_FORMAT_L8))
        return kernel_fail(context, "binarise: unsupported format");
    const uint32_t t = threshold > 0.0f ? (threshold < 1.0f ? uint32_t(threshold * 255.0f) : 255u) : 0u;
    each_pixel(context, source, out, [&](const uint8_t* from, uint8_t* to) {
        uint8_t c[4];
        read_rgba(from, source.format, c);
        const uint32_t v = source.format == AGES_CUSTOM_FORMAT_L8 ? c[0] : (uint32_t(c[0]) + c[1] + c[2]) / 3u;
        *to = v >= t ? 255 : 0;
    });
    return true;
}

bool op_image_color_map(const Context& context, Image& out, const Image& base, const Image& mask, const Image& map)
{
    if (!uncompressed(base) || !uncompressed(map) || mask.format != AGES_CUSTOM_FORMAT_L8 || mask.empty())
        return kernel_fail(context, "colour map: unsupported format");
    uint8_t palette[256][4];
    for (int i = 0; i < 256; ++i) {
        FVector4f c(0, 0, 0, 0);
        if (!image_sample(map, float(i) / 255.0f, 0.0f, 0, c)) return false;
        const float v[4] = {c.X, c.Y, c.Z, c.W};
        for (int k = 0; k < 4; ++k) palette[i][k] = uint8_t(v[k] * 255.0f);
    }
    Image resized;
    const Image* use = &mask;
    if (mask.width != base.width || mask.height != base.height) {
        if (!op_image_resize(context, resized, mask, base.width, base.height)) return false;
        use = &resized;
    }
    if (!image_init(out, base.width, base.height, base.mips, base.format))
        return kernel_fail(context, "colour map: too large");
    const uint32_t pixel = pixel_size(base);
    const bool one_mip = use->mips < base.mips; /* then only mip 0 is mapped and the rest rebuilt */
    const uint32_t count = one_mip ? uint32_t(base.width) * base.height : uint32_t(base.data.Num()) / pixel;
    for_range(context, count, 4096, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i) {
            const uint8_t m = use->data[int32(i)];
            const bool mapped = base.format == AGES_CUSTOM_FORMAT_RGB8 ? m != 0 : m > 127;
            for (uint32_t k = 0; k < pixel; ++k) {
                const uint8_t v = base.data[int32(i * pixel + k)];
                out.data[int32(i * pixel + k)] = mapped ? palette[v][k] : v;
            }
        }
    });
    if (one_mip) build_mips(context, out, 1);
    return true;
}

bool op_image_interpolate(const Context& context, Image& out, const Image* const* targets, uint32_t target_count,
                          float factor)
{
    if (!target_count) return kernel_fail(context, "interpolate: no targets");
    const float x = factor > 0.0f ? (factor < 1.0f ? factor : 1.0f) * float(target_count - 1) : 0.0f;
    uint32_t lo = uint32_t(x);
    if (lo >= target_count) lo = target_count - 1;
    const float t = x - float(lo);
    const uint32_t hi = t > 0.0f && lo + 1 < target_count ? lo + 1 : lo;
    const Image& a = *targets[lo];
    const Image& b = *targets[hi];
    if (!uncompressed(a) || a.format != b.format || a.width != b.width || a.height != b.height)
        return kernel_fail(context, "interpolate: targets differ in size or format");
    if (t < 1e-8f || hi == lo || t > 1.0f - 1e-8f) {
        out = t > 0.5f ? b : a;
        return true;
    }
    if (!image_init(out, a.width, a.height, a.mips < b.mips ? a.mips : b.mips, a.format))
        return kernel_fail(context, "interpolate: too large");
    const uint32_t f = uint32_t(t * 255.0f);
    for_range(context, uint32_t(out.data.Num()), 16384, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i)
            out.data[int32(i)] = uint8_t((a.data[int32(i)] * (255u - f) + b.data[int32(i)] * f) / 255u);
    });
    return true;
}

bool op_image_crop(const Context& context, Image& out, const Image& source, uint16_t x, uint16_t y, uint16_t width,
                   uint16_t height)
{
    if (!uncompressed(source) || uint32_t(x) + width > source.width || uint32_t(y) + height > source.height ||
        !image_init(out, width, height, 1, source.format))
        return kernel_fail(context, "crop: rectangle outside the image");
    const uint32_t pixel = pixel_size(source);
    for (uint32_t row = 0; row < height; ++row)
        memcpy(out.data.GetData() + uint64_t(row) * width * pixel,
               source.data.GetData() + (uint64_t(y + row) * source.width + x) * pixel, size_t(width) * pixel);
    return true;
}

bool op_image_patch(const Context& context, Image& out, const Image& base, const Image& patch, uint16_t x, uint16_t y)
{
    if (!uncompressed(base) || base.format != patch.format || patch.empty() ||
        uint32_t(x) + patch.width > base.width || uint32_t(y) + patch.height > base.height)
        return kernel_fail(context, "patch: does not fit");
    out = base;
    const uint32_t pixel = pixel_size(base);
    for (uint32_t row = 0; row < patch.height; ++row)
        memcpy(out.data.GetData() + (uint64_t(y + row) * base.width + x) * pixel,
               patch.data.GetData() + uint64_t(row) * patch.width * pixel, size_t(patch.width) * pixel);
    build_mips(context, out, 1);
    return true;
}

/* UE samples the nearest pixel of mip 0 whatever the filter. */
bool image_sample(const Image& source, float u, float v, uint32_t, FVector4f& out_color)
{
    if (!uncompressed(source)) return false;
    auto pixel_at = [](float coordinate, uint32_t size) {
        const float p = coordinate * float(size);
        return p > 0.0f ? (p < float(size) ? uint32_t(p) : size - 1) : 0u;
    };
    const uint64_t at = uint64_t(pixel_at(v, source.height)) * source.width + pixel_at(u, source.width);
    uint8_t c[4];
    read_rgba(source.data.GetData() + at * pixel_size(source), source.format, c);
    out_color = FVector4f(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f);
    return true;
}

} // namespace custom
} // namespace ages
