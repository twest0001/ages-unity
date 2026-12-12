// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The LUT version follows the transmittance / multi-scattering inputs only, and
// the dirty bits follow it per view.
#include <stddef.h>

#include "sky_test.hpp"

namespace {

uint32_t info_version(const test::Fixture& fx)
{
    ages_sky_info info = {};
    info.size = sizeof(info);
    info.version = AGES_SKY_INFO_VERSION;
    CHECK(fx.api->sky_info(fx.ctx, fx.sky, &info) == AGES_OK);
    return info.lut_version;
}

constexpr uint32_t kLutDirty = AGES_SKY_DIRTY_TRANSMITTANCE_LUT | AGES_SKY_DIRTY_MULTI_SCATTERING;

} // namespace

int main()
{
    test::section("LUT inputs change the version, art direction does not", [] {
        test::Fixture fx;
        const ages_sky_atmosphere base = fx.atmosphere();
        const uint32_t v0 = info_version(fx);
        struct Change {
            size_t offset;
            float factor;
            bool lut;
        };
#define FIELD(f) offsetof(ages_sky_atmosphere, f)
        const Change changes[] = {
            {FIELD(ground_radius_km), 1.1f, true},
            {FIELD(atmosphere_height_km), 1.5f, true},
            {FIELD(multi_scattering_factor), 0.5f, true},
            {FIELD(ground_albedo.g), 0.5f, true},
            {FIELD(rayleigh_scattering.r), 2.0f, true},
            {FIELD(rayleigh_scattering_scale_per_km), 2.0f, true},
            {FIELD(rayleigh_exponential_distribution_km), 2.0f, true},
            {FIELD(mie_scattering_scale_per_km), 2.0f, true},
            {FIELD(mie_absorption_scale_per_km), 2.0f, true},
            {FIELD(mie_anisotropy), 0.9f, true},
            {FIELD(mie_exponential_distribution_km), 2.0f, true},
            {FIELD(absorption_scale_per_km), 2.0f, true},
            {FIELD(absorption_tip_altitude_km), 1.2f, true},
            {FIELD(absorption_width_km), 1.2f, true},
            {FIELD(trace_sample_count_scale), 2.0f, false},
            {FIELD(sky_luminance_factor.r), 2.0f, false},
            {FIELD(sky_and_ap_luminance_factor.b), 2.0f, false},
            {FIELD(aerial_perspective_view_distance_scale), 2.0f, false},
            {FIELD(height_fog_contribution), 0.5f, false},
            {FIELD(aerial_perspective_start_depth_km), 3.0f, false},
        };
#undef FIELD
        test::Frame frame;
        const ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK((frame.out.dirty & kLutDirty) == kLutDirty);
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_DISTANT_SKY_LIGHT);
        CHECK(frame.out.lut_version == v0);
        for (const Change& c : changes) {
            ages_sky_atmosphere a = base;
            float value;
            memcpy(&value, reinterpret_cast<const char*>(&a) + c.offset, sizeof(value));
            value *= c.factor;
            memcpy(reinterpret_cast<char*>(&a) + c.offset, &value, sizeof(value));
            CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &base) == AGES_OK);
            CHECK(frame.build(fx, in) == AGES_OK);
            CHECK((frame.out.dirty & kLutDirty) == 0);
            CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &a) == AGES_OK);
            CHECK((info_version(fx) != v0) == c.lut);
            CHECK(frame.build(fx, in) == AGES_OK);
            CHECK(((frame.out.dirty & kLutDirty) != 0) == c.lut);
            CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &base) == AGES_OK);
            CHECK(info_version(fx) == v0);
            CHECK(frame.build(fx, in) == AGES_OK);
        }
    });
    test::section("fog, clouds and lights leave the LUTs alone", [] {
        test::Fixture fx;
        test::Frame frame;
        const ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        const uint32_t v0 = info_version(fx);
        CHECK(frame.build(fx, in) == AGES_OK);
        ages_sky_height_fog f = fx.fog();
        f.density_per_m = 0.05f;
        CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
        ages_sky_clouds c = fx.clouds();
        c.layer_height_km = 4.0f;
        CHECK(fx.api->set_clouds(fx.ctx, fx.sky, &c) == AGES_OK);
        fx.set_sun(3);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(info_version(fx) == v0);
        CHECK((frame.out.dirty & kLutDirty) == 0);
        // The sun moved: the distant sky light and ambient follow.
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_DISTANT_SKY_LIGHT);
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_AMBIENT);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.dirty == 0);
    });
    return test::done();
}
