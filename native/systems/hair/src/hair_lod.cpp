// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Screen-size LOD (M2). Curves are shuffled at cook time, so the first n curves
// are a uniform subset; widening them keeps the coverage.
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

namespace {
constexpr float kFullDetailPixels = 600.0f; // projected height that draws every curve
constexpr float kMinFraction = 0.05f;
constexpr float kMaxWidthScale = 4.0f;
constexpr float kNoSimulationPixels = 40.0f;
} // namespace

ages_result AGES_CALL lod_evaluate(ages_plugin_ctx* ctx, ages_hair_instance instance, float screen_pixels,
                                   float bias, ages_hair_lod* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_HAIR_STRUCT_VERSION ||
        !(screen_pixels >= 0.0f) || !__builtin_isfinite(screen_pixels) || !__builtin_isfinite(bias)) {
        return AGES_ERR_INVALID_ARG;
    }
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;

    // bias > 0 drops detail earlier: the size is divided by 1 + bias (and
    // multiplied by 1 - bias below zero).
    const float b = bias < -8.0f ? -8.0f : (bias > 8.0f ? 8.0f : bias);
    const float pixels = b >= 0.0f ? screen_pixels / (1.0f + b) : screen_pixels * (1.0f - b);
    float fraction = pixels / kFullDetailPixels;
    fraction = fraction < kMinFraction ? kMinFraction : (fraction > 1.0f ? 1.0f : fraction);
    const float width = 1.0f / fraction;
    const uint32_t curves = (uint32_t)(fraction * (float)in->curve_count + 0.5f);

    out->curve_fraction = fraction;
    out->width_scale = width > kMaxWidthScale ? kMaxWidthScale : width;
    out->curve_count = curves > 0u ? curves : (in->curve_count > 0u ? 1u : 0u);
    out->simulate = pixels >= kNoSimulationPixels ? 1u : 0u;
    return AGES_OK;
}

} // namespace hair
} // namespace ages
