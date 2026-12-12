// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every default the API hands out against the value in Unreal Engine 5.9.0
// (tag 5.9.0-release), converted to the API's units. Comments give the UE file
// and line of each value. Files are under Engine/Source/Runtime:
//   Comp/  = Engine/Private/Components/
//   Class/ = Engine/Classes/Components/
//   Rend/  = Renderer/Private/
// Fog densities and falloffs are UI values divided by 1000 per centimetre in
// UE, so per metre they are the UI value x 0.1; centimetres become metres.
#include "sky_test.hpp"

namespace {

// Relative tolerance: the values are exact up to float conversion.
#define IS(actual_, expected_) CHECK_NEAR(actual_, expected_, 1e-6 * fabs(double(expected_)))
#define EQ(actual_, expected_) CHECK((actual_) == (expected_))
#define RGB(c, r_, g_, b_) \
    do {                   \
        IS((c).r, r_);     \
        IS((c).g, g_);     \
        IS((c).b, b_);     \
    } while (0)

const double kGroundGrey = 0.40197778; // FColor(170) converted from sRGB to linear

void atmosphere(const test::Fixture& fx)
{
    ages_sky_atmosphere a = {};
    a.size = sizeof(a);
    a.version = AGES_SKY_ATMOSPHERE_VERSION;
    CHECK(fx.api->default_atmosphere(fx.ctx, &a) == AGES_OK);
    EQ(a.enabled, 1u);
    EQ(a.flags, AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN);                      // Comp/SkyAtmosphereComponent.cpp:146-147
    EQ(a.placement, AGES_SKY_PLANET_TOP_AT_ORIGIN);                       // :110
    IS(a.ground_radius_km, 6360.0f);                                      // :104, :111
    IS(a.atmosphere_height_km, 60.0f);                                    // :105, :112
    RGB(a.ground_albedo, kGroundGrey, kGroundGrey, kGroundGrey);          // :113
    RGB(a.rayleigh_scattering, 0.005802f / 0.033100f, 0.013558f / 0.033100f, 1.0f); // :116-117
    IS(a.rayleigh_scattering_scale_per_km, 0.033100f);                    // :118
    IS(a.rayleigh_exponential_distribution_km, 8.0f);                     // :106, :119
    RGB(a.mie_scattering, 1.0f, 1.0f, 1.0f);                              // :121
    IS(a.mie_scattering_scale_per_km, 0.003996f);                         // :122
    RGB(a.mie_absorption, 1.0f, 1.0f, 1.0f);                              // :123
    IS(a.mie_absorption_scale_per_km, 0.000444f);                         // :124
    IS(a.mie_anisotropy, 0.8f);                                           // :125
    IS(a.mie_exponential_distribution_km, 1.2f);                          // :107, :126
    IS(a.absorption_scale_per_km, 0.001881f);                             // :129-130
    RGB(a.absorption, 0.000650f / 0.001881f, 1.0f, 0.000085f / 0.001881f); // :129-131
    IS(a.absorption_tip_altitude_km, 25.0f);                              // :132
    IS(a.absorption_tip_value, 1.0f);                                     // :133
    IS(a.absorption_width_km, 15.0f);                                     // :134
    RGB(a.sky_luminance_factor, 1.0f, 1.0f, 1.0f);                        // :136
    RGB(a.sky_and_ap_luminance_factor, 1.0f, 1.0f, 1.0f);                 // :137
    IS(a.multi_scattering_factor, 1.0f);                                  // :138
    IS(a.aerial_perspective_view_distance_scale, 1.0f);                   // :139
    IS(a.height_fog_contribution, 1.0f);                                  // :140
    IS(a.transmittance_min_light_elevation_rad, -M_PI / 2.0);             // :141 (-90 degrees)
    IS(a.aerial_perspective_start_depth_km, 0.1f);                        // :142
    IS(a.trace_sample_count_scale, 1.0f);                                 // :144
}

void height_fog(const test::Fixture& fx)
{
    ages_sky_height_fog f = {};
    f.size = sizeof(f);
    f.version = AGES_SKY_HEIGHT_FOG_VERSION;
    CHECK(fx.api->default_height_fog(fx.ctx, &f) == AGES_OK);
    EQ(f.enabled, 1u);
    // Comp/ExponentialHeightFogComponent.cpp:105-108: not a holdout, visible everywhere.
    EQ(f.flags, uint32_t(AGES_SKY_FOG_RENDER_IN_MAIN | AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS |
                         AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE));
    IS(f.density_per_m, 0.02f * 0.1f);                        // Comp/ExponentialHeightFogComponent.cpp:93
    IS(f.height_falloff_per_m, 0.2f * 0.1f);                  // :94
    EQ(f.second_density_per_m, 0.0f);                         // :96
    IS(f.second_height_falloff_per_m, 0.2f * 0.1f);           // Engine/Public/Rendering/ExponentialHeightFogData.h:26
    EQ(f.second_height_offset_m, 0.0f);                       // ExponentialHeightFogData.h:30
    RGB(f.inscattering_luminance, 0.0f, 0.0f, 0.0f);          // :77
    RGB(f.sky_atmosphere_ambient_contribution_color_scale, 1.0f, 1.0f, 1.0f); // :79
    IS(f.directional_inscattering_exponent, 4.0f);            // :81
    IS(f.directional_inscattering_start_distance_m, 100.0f);  // :82 (10000 cm)
    RGB(f.directional_inscattering_luminance, 0.0f, 0.0f, 0.0f); // :84
    RGB(f.inscattering_texture_tint, 1.0f, 1.0f, 1.0f);       // :86
    IS(f.fully_directional_inscattering_distance_m, 1000.0f); // :87 (100000 cm)
    IS(f.non_directional_inscattering_distance_m, 10.0f);     // :88 (1000 cm)
    IS(f.sky_light_affects_fog_roughness, 0.15f);             // :90
    EQ(f.sky_light_affects_fog_strength, 0.0f);               // :91
    IS(f.max_opacity, 1.0f);                                  // :98
    EQ(f.start_distance_m, 0.0f);                             // :99
    EQ(f.end_distance_m, 0.0f);                               // :100
    EQ(f.cutoff_distance_m, 0.0f);                            // :103
    IS(f.volumetric_scattering_distribution, 0.2f);           // :110
    RGB(f.volumetric_albedo, 1.0f, 1.0f, 1.0f);               // :111
    IS(f.volumetric_extinction_scale, 1.0f);                  // :112
    IS(f.volumetric_distance_m, 60.0f);                       // :113 (6000 cm)
    IS(f.volumetric_static_lighting_scattering_intensity, 1.0f); // :114
    // Members the constructor leaves at zero.
    RGB(f.volumetric_emissive, 0.0f, 0.0f, 0.0f);             // Class/ExponentialHeightFogComponent.h:160
    EQ(f.volumetric_start_distance_m, 0.0f);                  // :176
    EQ(f.volumetric_near_fade_in_distance_m, 0.0f);           // :182
    EQ(f.inscattering_texture_angle_rad, 0.0f);               // :67
}

void clouds(const test::Fixture& fx)
{
    ages_sky_clouds c = {};
    c.size = sizeof(c);
    c.version = AGES_SKY_CLOUDS_VERSION;
    CHECK(fx.api->default_clouds(fx.ctx, &c) == AGES_OK);
    EQ(c.enabled, 1u);
    EQ(c.flags, uint32_t(AGES_SKY_CLOUDS_RENDER_IN_MAIN | AGES_SKY_CLOUDS_VISIBLE_IN_SKY_CAPTURE)); // :66-68
    IS(c.layer_bottom_altitude_km, 5.0f);                      // Comp/VolumetricCloudComponent.cpp:41
    IS(c.layer_height_km, 10.0f);                              // :42
    IS(c.tracing_start_max_distance_km, 350.0f);               // :43
    EQ(c.tracing_start_distance_from_camera_km, 0.0f);         // :44
    EQ(c.tracing_max_distance_mode, AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY); // :45
    IS(c.tracing_max_distance_km, 50.0f);                      // :46
    IS(c.planet_radius_km, 6360.0f);                           // :47
    RGB(c.ground_albedo, kGroundGrey, kGroundGrey, kGroundGrey); // :48
    IS(c.sky_light_cloud_bottom_occlusion, 0.5f);              // :51
    IS(c.view_sample_count_scale, 1.0f);                       // :52
    IS(c.reflection_view_sample_count_scale, 1.0f);            // :53
    IS(c.shadow_view_sample_count_scale, 1.0f);                // :56
    IS(c.shadow_reflection_view_sample_count_scale, 1.0f);     // :57
    IS(c.shadow_tracing_distance_km, 15.0f);                   // :60
    IS(c.stop_tracing_transmittance_threshold, 0.005f);        // :61
    EQ(c.ap_rayleigh_start_distance_km, 0.0f);                 // :62
    EQ(c.ap_rayleigh_fade_distance_km, 0.0f);                  // :63
    EQ(c.ap_mie_start_distance_km, 0.0f);                      // :64
    EQ(c.ap_mie_fade_distance_km, 0.0f);                       // :65
    // c.model is our own cloud density model: it has no UE value.
}

void light(const test::Fixture& fx)
{
    ages_sky_light l = {};
    CHECK(fx.api->default_light(fx.ctx, &l) == AGES_OK);
    IS(l.illuminance_lux, 10.0f);                              // Comp/DirectionalLightComponent.cpp:304
    RGB(l.color, 1.0f, 1.0f, 1.0f);                            // light component colour: white
    IS(l.disc_half_apex_angle_rad, 0.5 * 0.5357f * M_PI / 180.0); // :324 and :242 (half the source angle)
    RGB(l.disc_color_scale, 1.0f, 1.0f, 1.0f);                 // :343
    IS(l.cloud_shadow_extent_km, 150.0f);                      // :348
    IS(l.cloud_shadow_map_resolution_scale, 1.0f);             // :349
    IS(l.cloud_shadow_ray_sample_count_scale, 1.0f);           // :350
    IS(l.cloud_shadow_strength, 1.0f);                         // :351
    IS(l.cloud_shadow_on_atmosphere_strength, 1.0f);           // :352
    IS(l.cloud_shadow_on_surface_strength, 1.0f);              // :353
    EQ(l.cloud_shadow_depth_bias, 0.0f);                       // :354
    RGB(l.cloud_scattered_luminance_scale, 1.0f, 1.0f, 1.0f);  // :355
    // :341 atmosphere sun on; :345, :347, :356 shadows on clouds, cloud shadows
    // and per-pixel transmittance off.
    EQ(l.flags, uint32_t(AGES_SKY_LIGHT_ENABLED | AGES_SKY_LIGHT_FOG_SUN));
    // Unit direction; UE has no default direction in the light itself.
    const ages_vec3 up = fx.host.space.up, d = l.direction_to_light;
    CHECK(memcmp(&up, &d, sizeof(up)) == 0);
}

void fog_volume(const test::Fixture& fx)
{
    ages_sky_fog_volume_desc d = {};
    CHECK(fx.api->default_fog_volume(fx.ctx, &d) == AGES_OK);
    IS(d.radial_density, 1.0f);       // Class/LocalFogVolumeComponent.h:22
    IS(d.height_density, 1.0f);       // :26
    IS(d.height_falloff, 1000.0f);    // :30
    EQ(d.height_offset, 0.0f);        // :34
    IS(d.phase_g, 0.2f);              // :38
    RGB(d.albedo, 1.0f, 1.0f, 1.0f);  // :42
    RGB(d.emissive, 0.0f, 0.0f, 0.0f); // :46
    EQ(d.start_distance_m, 0.0f);     // :50
    EQ(d.sort_priority, 0);           // :54
    EQ(d.enabled, 1u);
}

void quality(const test::Fixture& fx)
{
    ages_sky_quality q = {};
    q.size = sizeof(q);
    q.version = AGES_SKY_QUALITY_VERSION;
    CHECK(fx.api->quality_preset(fx.ctx, AGES_SKY_PRESET_DESKTOP, &q) == AGES_OK);
    EQ(q.features, uint32_t(AGES_SKY_FEATURE_ALL));

    // Rend/SkyAtmosphereRendering.cpp console variables.
    IS(q.sample_count_min, 2.0f);                          // :114
    IS(q.sample_count_max, 32.0f);                         // :120
    IS(q.distance_to_sample_count_max_km, 150.0f);         // :126
    IS(q.fast_sky_sample_count_min, 4.0f);                 // :145
    IS(q.fast_sky_sample_count_max, 32.0f);                // :151
    IS(q.fast_sky_distance_to_sample_count_max_km, 150.0f); // :158
    EQ(q.sky_view_lut_width, 192u);                        // :163
    EQ(q.sky_view_lut_height, 104u);                       // :168
    EQ(q.ap_volume_depth_slices, 16u);                     // :182
    IS(q.ap_volume_depth_km, 96.0f);                       // :187
    IS(q.ap_sample_count_max_per_slice, 2.0f);             // :192
    EQ(q.ap_volume_width, 32u);                            // :198
    IS(q.transmittance_lut_sample_count, 10.0f);           // :218
    EQ(q.transmittance_lut_width, 256u);                   // :228
    EQ(q.transmittance_lut_height, 64u);                   // :233
    IS(q.multi_scattering_lut_sample_count, 15.0f);        // :240
    EQ(q.multi_scattering_lut_width, 32u);                 // :250
    EQ(q.multi_scattering_lut_height, 32u);                // :255
    IS(q.distant_sky_light_altitude_km, 6.0f);             // :267
    // :131 shadow map on, :138 fast sky, :175 depth test, :203 fast apply,
    // :262 distant sky light on; :223, :245, :274 small format, high quality
    // multi-scattering and 32-bit LUTs off.
    CHECK((q.atmosphere_flags & AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW) != 0);
    CHECK((q.atmosphere_flags & AGES_SKY_ATMO_FAST_SKY_LUT) != 0);
    CHECK((q.atmosphere_flags & AGES_SKY_ATMO_AP_DEPTH_TEST) != 0);
    CHECK((q.atmosphere_flags & AGES_SKY_ATMO_FAST_AP_ON_OPAQUE) != 0);
    CHECK((q.atmosphere_flags & AGES_SKY_ATMO_DISTANT_SKY_LIGHT) != 0);
    CHECK((q.atmosphere_flags &
           (AGES_SKY_ATMO_TRANSMITTANCE_SMALL | AGES_SKY_ATMO_MS_HIGH_QUALITY | AGES_SKY_ATMO_LUT32)) == 0);

    // Rend/VolumetricFog.cpp console variables.
    IS(q.fog_depth_distribution_scale, 32.0f);                     // :112
    EQ(q.fog_grid_pixel_size, 16u);                                // :120
    EQ(q.fog_grid_size_z, 64u);                                    // :128
    IS(q.fog_history_weight, 0.9f);                                // :152
    EQ(q.fog_history_miss_supersample_count, 4u);                  // :160
    IS(q.fog_inverse_squared_light_distance_bias_scale, 1.0f);     // :169
    EQ(q.fog_light_soft_fading, 0.0f);                             // :221
    IS(q.fog_grid_center_offset_from_depth_buffer, 0.5f);          // :227
    IS(q.fog_offset_threshold_to_accept_depth_buffer_offset, 1.0f); // :234
    // :136 reprojection, :144 jitter, :177 emissive, :193 conservative depth.
    CHECK((q.fog_flags & AGES_SKY_VFOG_TEMPORAL_REPROJECTION) != 0);
    CHECK((q.fog_flags & AGES_SKY_VFOG_JITTER) != 0);
    CHECK((q.fog_flags & AGES_SKY_VFOG_EMISSIVE) != 0);
    CHECK((q.fog_flags & AGES_SKY_VFOG_CONSERVATIVE_DEPTH) != 0);

    // Rend/VolumetricCloudRendering.cpp console variables.
    IS(q.cloud_distance_to_sample_max_count_km, 15.0f);            // :54
    EQ(q.cloud_sample_min_count, 2u);                              // :59
    EQ(q.cloud_sample_clamp_count, 2147483647u);                   // :64
    IS(q.cloud_view_ray_sample_max_count, 768.0f);                 // :69
    IS(q.cloud_reflection_ray_sample_max_count, 80.0f);            // :74
    EQ(q.cloud_step_size_on_zero_conservative_density, 1u);        // :79
    IS(q.cloud_shadow_view_ray_sample_max_count, 80.0f);           // :116
    IS(q.cloud_shadow_reflection_ray_sample_max_count, 24.0f);     // :121
    IS(q.cloud_sky_ao_snap_length_km, 20.0f);                      // :150
    EQ(q.cloud_sky_ao_max_resolution, 2048u);                      // :155
    EQ(q.cloud_sky_ao_trace_sample_count, 10u);                    // :160
    IS(q.cloud_shadow_map_snap_length_km, 20.0f);                  // :182
    IS(q.cloud_shadow_map_ray_sample_max_count, 128.0f);           // :192
    EQ(q.cloud_shadow_map_light_distance_override_km, 0.0f);       // :197
    IS(q.cloud_shadow_map_ray_sample_horizon_multiplier, 2.0f);    // :202
    EQ(q.cloud_shadow_map_max_resolution, 2048u);                  // :207
    EQ(q.cloud_shadow_map_spatial_filtering, 1u);                  // :212
    IS(q.cloud_shadow_temporal_new_frame_weight, 1.0f);            // :217
    IS(q.cloud_shadow_temporal_cut_history_rad, 10.0 * M_PI / 180.0); // :222 (degrees)
    IS(q.cloud_local_lights_shadow_sample_count, 12.0f);           // :249
    // :104 fog late, :165 AO filtering, :187 snap to pixel, :229-239 aerial
    // perspective, distant sky light and atmospheric light sampling on.
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_APPLY_FOG_LATE) != 0);
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_SKY_AO_FILTERING) != 0);
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_SHADOW_SNAP_TO_PIXEL) != 0);
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_AERIAL_PERSPECTIVE) != 0);
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_DISTANT_SKY_LIGHT) != 0);
    CHECK((q.cloud_flags & AGES_SKY_CLOUD_ATMOSPHERIC_LIGHTS) != 0);

    // Rend/VolumetricRenderTarget.cpp console variables.
    IS(q.cloud_uv_noise_sample_acceptance_weight, 20.0f);          // :29
    EQ(q.cloud_rt_mode, 0u);                                       // :34
    EQ(q.cloud_upsampling_mode, 4u);                               // :39
    EQ(q.cloud_min_distance_km_to_enable_reprojection, 0.0f);      // :64
    IS(q.cloud_min_distance_km_to_disable_disocclusion, 5.0f);     // :69

    // Rend/LocalFogVolumeRendering.cpp console variables.
    CHECK((q.local_fog_flags & AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG) != 0); // :33
    IS(q.local_fog_max_density_into_volumetric_fog, 0.01f);        // :38
    EQ(q.local_fog_tile_pixel_size, 128u);                         // :48
    EQ(q.local_fog_tile_max_instance_count, 32u);                  // :53
    IS(q.local_fog_global_start_distance_m, 10.0f);                // :68 (1000 cm)
}

} // namespace

int main()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture fx{test::SpaceKind(kind)};
        test::section("defaults atmosphere", [&] { atmosphere(fx); });
        test::section("defaults height fog", [&] { height_fog(fx); });
        test::section("defaults clouds", [&] { clouds(fx); });
        test::section("defaults light", [&] { light(fx); });
        test::section("defaults fog volume", [&] { fog_volume(fx); });
        test::section("defaults quality", [&] { quality(fx); });
        // A fresh sky starts from the same blocks.
        test::section("defaults on a new sky", [&] {
            ages_sky_atmosphere a = {};
            a.size = sizeof(a);
            a.version = AGES_SKY_ATMOSPHERE_VERSION;
            CHECK(fx.api->default_atmosphere(fx.ctx, &a) == AGES_OK);
            const ages_sky_atmosphere stored = fx.atmosphere();
            CHECK(memcmp(&a, &stored, sizeof(a)) == 0);
        });
    }
    CHECK(test::g_live == 0);
    return test::done();
}
