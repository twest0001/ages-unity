// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/PostProcess/DiaphragmDOFUtils.cpp
//           (FPhysicalCocModel::Compile and DepthToResCocRadius, FBokehModel::Compile),
//           Engine/Source/Runtime/Renderer/Private/PostProcess/DiaphragmDOF.cpp
//           (IsEnabled, bokeh LUT extent),
//           Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessLensFlares.cpp
//           (IsLensFlaresEnabled, ghost scale and colour)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: distances in metres and the sensor in millimetres; no dynamic CoC
// offset or matte box; lines marked "ours" guard divisions. Not compiled yet.

#include "epic/post_epic.hpp"

#include "ages/core/dmath.hpp"

#include <math.h>

namespace post_epic {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kLensFlareGuardBandScale = 2.0f;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void sincos_of(float angle, float* s, float* c) { ages::dmath::sincos(angle, s, c); }

} // namespace

coc_model compile_coc_model(const ages_post_dof_settings& dof, float tan_half_horizontal_fov, float view_width,
                            float view_height)
{
    coc_model m = {};
    m.focus_mm = dof.focal_distance_m * 1000.0f;

    // Radius at 1920 wide, doubled as upstream does for its half-resolution origin.
    m.max_depth_blur = dof.depth_blur_radius_px / 1920.0f * 2.0f;
    // depth_blur_km_for_50: distance in km at which the blur is half of the maximum.
    m.depth_blur_exponent = 1.0f / (dof.depth_blur_km_for_50 * 1.0e6f); // per mm

    if (!(dof.fstop > 0.0f) || !(m.focus_mm > 0.0f)) return m;

    const float squeeze = clampf(dof.squeeze_factor, 0.1f, 10.0f);
    const float aspect = view_width / view_height * dof.aspect_ratio_scalar;
    // ours: a vanishing scalar would overflow the focal length squared below
    if (!(dof.aspect_ratio_scalar > 1.0e-3f) || !(aspect > 0.0f)) return m;
    const float sensor_width = dof.sensor_width_mm;
    const float sensor_height = sensor_width / (aspect / squeeze);
    const float tan_half_vertical = tan_half_horizontal_fov * view_height / view_width;
    const float focal = 0.5f * sensor_height / tan_half_vertical;
    m.vertical_focal_length_mm = focal;
    if (!(m.focus_mm > focal * 1.01f)) m.focus_mm = focal * 1.01f; // ours

    const float diameter = focal * focal / (dof.fstop * (m.focus_mm - focal));
    const float uncropped = diameter * 0.5f / sensor_height;
    const float desqueezed = sensor_width / sensor_height * squeeze;
    const float crop = aspect / desqueezed;
    m.infinity_radius = uncropped * (crop > 1.0f ? crop : 1.0f) / aspect;
    return m;
}

float coc_radius(const coc_model& m, float depth_mm)
{
    const float coc = (depth_mm - m.focus_mm) / depth_mm * m.infinity_radius;
    const float blur = (1.0f - exp2f(-depth_mm * m.depth_blur_exponent)) * m.max_depth_blur;
    const float radius = fmaxf(fabsf(coc), blur);
    return coc < 0.0f ? -radius : radius;
}

bool depth_of_field_enabled(const ages_post_dof_settings& dof)
{
    return dof.focal_distance_m > 0.0f || dof.depth_blur_radius_px > 0.0f;
}

bool lens_flares_enabled(const ages_post_flare_settings& f)
{
    constexpr float kAlmostBlack = 1.0e-5f; // UE_DELTA, on the squared channel
    constexpr float kSmall = 1.0e-8f;       // SMALL_NUMBER
    const bool black = f.tint[0] * f.tint[0] < kAlmostBlack && f.tint[1] * f.tint[1] < kAlmostBlack &&
                       f.tint[2] * f.tint[2] < kAlmostBlack;
    return !black && f.bokeh_size_percent > kSmall && f.intensity > kSmall;
}

uint32_t bokeh_lut_size(const bokeh_model& m) { return m.shape == 0 ? 0u : 32u; }

bokeh_model compile_bokeh_model(const ages_post_dof_settings& dof)
{
    bokeh_model m = {};
    const int blades = dof.blade_count < 4 ? 4 : (dof.blade_count > 16 ? 16 : dof.blade_count);
    const float fstop = dof.fstop;
    const float min_fstop = dof.min_fstop > 0.0f ? dof.min_fstop : 0.0f;
    m.circumscribed = 1.0f;
    m.incircle = 1.0f;
    if (fstop <= min_fstop) return m; // wide open: a circle

    const float area = kPi;
    float sin_half = 0.0f, cos_half = 1.0f;
    sincos_of(kPi / static_cast<float>(blades), &sin_half, &cos_half);
    m.blade_count = blades;

    if (min_fstop <= fstop / 64.0f) { // ours: nearly 0 would overflow the blade radius below
        const float circle = sqrtf(static_cast<float>(blades) * cos_half * sin_half / area);
        m.shape = 1;
        m.circumscribed = 1.0f / circle;
        m.incircle = m.circumscribed * cos_half;
        return m;
    }

    // Rounded blades: each edge is an arc of radius fstop / min_fstop.
    const float blade_radius = fstop / min_fstop;
    const float visible = asinf(clampf(sin_half / blade_radius, -1.0f, 1.0f));
    float sin_visible = 0.0f, cos_visible = 1.0f;
    sincos_of(visible, &sin_visible, &cos_visible);
    const float offset = blade_radius * cos_visible - cos_half;
    const float segment = kPi * blade_radius * blade_radius * (visible / kPi) -
                          blade_radius * blade_radius * cos_visible * sin_visible;
    const float inscribed = static_cast<float>(blades) * (cos_half * sin_half + segment);
    const float upscale = sqrtf(area / inscribed);
    const float pivot_x = 0.5f * (blade_radius - 1.0f);
    const float pivot_y = sqrtf(blade_radius * blade_radius - pivot_x * pivot_x);

    m.shape = 2;
    m.rotation = atan2f(pivot_x, pivot_y);
    m.blade_radius = upscale * blade_radius;
    m.blade_center_offset = upscale * offset;
    m.circumscribed = upscale;
    m.incircle = upscale * (blade_radius - offset);
    return m;
}

ages_post_f4 lens_flare_ghost(const ages_post_flare_settings& f, uint32_t index)
{
    const float* ghost = &f.ghost_tints[4u * index];
    const float guard_area_inverse = 1.0f / (kLensFlareGuardBandScale * kLensFlareGuardBandScale);
    const float color_scale = f.intensity * guard_area_inverse;
    const float alpha_scale = static_cast<float>(AGES_POST_LENS_FLARE_COUNT - 1u);
    const float scale = (ghost[3] * alpha_scale - alpha_scale * 0.5f) * kLensFlareGuardBandScale;
    return ages_post_f4{f.tint[0] * color_scale * ghost[0], f.tint[1] * color_scale * ghost[1],
                        f.tint[2] * color_scale * ghost[2], scale};
}

} // namespace post_epic
