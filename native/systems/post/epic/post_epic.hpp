// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: see post_exposure.cpp, post_lens.cpp and post_bloom.cpp.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Declarations of the ported functions, for core/ only.
#pragma once

#include "ages/ages_post.h"

namespace post_epic {

// The linear exposure of a manual camera: 2^bias / 2^EV100, where EV100 is the
// physical camera's or 0.
float manual_exposure(const ages_post_exposure_settings& e, const ages_post_dof_settings& camera);

// Fills the exposure block of the constants. `camera_cut` forces the target.
void exposure_constants(const ages_post_exposure_settings& e, const ages_post_dof_settings& camera,
                        bool camera_cut, ages_post_gpu_exposure* out);

// log2 of the local-exposure gain of a pixel of log2 luminance `log_lum` whose
// neighbourhood has `base_log_lum` (both after global exposure).
float log_local_exposure(const ages_post_local_exposure_settings& l, float log_lum, float base_log_lum,
                         float log_middle_grey);

// Circle of confusion. Radii are fractions of the view width, signed:
// negative in front of the focal plane.
struct coc_model {
    float focus_mm;
    float infinity_radius; // background radius at infinity
    float max_depth_blur;
    float depth_blur_exponent; // per mm
    float vertical_focal_length_mm;
};
coc_model compile_coc_model(const ages_post_dof_settings& dof, float tan_half_horizontal_fov, float view_width,
                            float view_height);
float coc_radius(const coc_model& m, float depth_mm);

// Aperture shape. The ratios turn a CoC radius into the shape's radii at equal area.
struct bokeh_model {
    int32_t shape;       // 0 circle, 1 straight blades, 2 rounded blades
    int32_t blade_count; // 0 for a circle
    float rotation;
    float circumscribed, incircle;
    float blade_radius, blade_center_offset; // rounded blades
};
bokeh_model compile_bokeh_model(const ages_post_dof_settings& dof);

// Whether the settings ask for any blur: a focal plane or an aerial depth blur.
bool depth_of_field_enabled(const ages_post_dof_settings& dof);

// Whether the flares would add anything to the image.
bool lens_flares_enabled(const ages_post_flare_settings& f);

// Texels per side of the aperture lookup table; 0 for a circle, which needs none.
uint32_t bokeh_lut_size(const bokeh_model& m);

// rgb: the ghost's colour times tint and intensity; w: its scale about the centre.
ages_post_f4 lens_flare_ghost(const ages_post_flare_settings& f, uint32_t index);

// Size of the convolution's frequency-domain image.
void bloom_fft_size(uint32_t view_width, uint32_t view_height, uint32_t divisor, float size, float buffer_scale,
                    uint32_t max_size, uint32_t* out_width, uint32_t* out_height);

} // namespace post_epic
