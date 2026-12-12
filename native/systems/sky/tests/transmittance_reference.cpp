// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// light_transmittance against an independent double-precision integration of
// the Earth atmosphere. The library uses a 15-point quadrature (samples at the
// start of each segment), so the reference for the 0.5% bound is that same
// quadrature in double; the converged integral is printed for information.
#include "sky_test.hpp"

namespace {

const double kBottom = 6360.0, kTop = 6420.0;

void density(double h, double* mie, double* ray, double* ozone)
{
    *mie = exp(-h / 1.2);
    *ray = exp(-h / 8.0);
    const double o = h < 25.0 ? h / 15.0 - 10.0 / 15.0 : -h / 15.0 + 40.0 / 15.0;
    *ozone = o < 0 ? 0 : (o > 1 ? 1 : o);
}

// Optical depth from 500 m above the ground at the given elevation.
void integrate(double elevation, int samples, double offset, double out[3])
{
    const double rayleigh[3] = {0.005802, 0.013558, 0.033100};
    const double mie = 0.003996 + 0.000444;
    const double ozone[3] = {0.000650, 0.001881, 0.000085};
    const double r = kBottom + 0.5, mu = sin(elevation);
    const double b = 2 * r * mu, c = r * r - kTop * kTop;
    const double length = (-b + sqrt(b * b - 4 * c)) / 2;
    out[0] = out[1] = out[2] = 0;
    for (int i = 0; i < samples; ++i) {
        const double t = length * (i + offset) / samples;
        const double h = sqrt(r * r + t * t + 2 * r * mu * t) - kBottom;
        double m, ra, o;
        density(h, &m, &ra, &o);
        for (int k = 0; k < 3; ++k) out[k] += length / samples * (ra * rayleigh[k] + m * mie + o * ozone[k]);
    }
}

} // namespace

int main()
{
    test::section("light_transmittance vs double-precision reference", [] {
        test::Fixture fx;
        const double elevations[] = {90, 60, 45, 30, 20, 10, 5, 2, 0, -2};
        double worst = 0, worst_converged = 0;
        for (double e : elevations) {
            const ages_sky_light l = fx.sun(e);
            ages_sky_rgb t;
            CHECK(fx.api->light_transmittance(fx.ctx, fx.sky, &l.direction_to_light, &t, 1) == AGES_OK);
            const float got[3] = {t.r, t.g, t.b};
            double ref[3], full[3];
            // The library's loop accumulates 1/15 in float and takes 15 samples.
            integrate(e * M_PI / 180.0, 15, 0.0, ref);
            integrate(e * M_PI / 180.0, 4096, 0.5, full);
            for (int k = 0; k < 3; ++k) {
                const double expect = exp(-ref[k]);
                // Relative 0.5%, with an absolute floor where nearly nothing gets through.
                CHECK_NEAR(got[k], expect, 0.005 * expect + 1e-6);
                if (expect > 1e-3) worst = fmax(worst, fabs(got[k] - expect) / expect);
                if (e >= 45) worst_converged = fmax(worst_converged, fabs(got[k] - exp(-full[k])) / exp(-full[k]));
            }
        }
        printf("  worst error vs 15-point reference %.4f%%; vs converged integral above 45 degrees %.1f%%\n",
               100 * worst, 100 * worst_converged);
    });
    test::section("light_transmittance clamps the elevation and rejects bad directions", [] {
        test::Fixture fx;
        ages_sky_atmosphere a = fx.atmosphere();
        a.transmittance_min_light_elevation_rad = 0.0f;
        CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &a) == AGES_OK);
        const ages_vec3 d[2] = {fx.sun(0).direction_to_light, fx.sun(-40).direction_to_light};
        ages_sky_rgb t[2];
        CHECK(fx.api->light_transmittance(fx.ctx, fx.sky, d, t, 2) == AGES_OK);
        CHECK_NEAR(t[0].r, t[1].r, 1e-6);
        CHECK_NEAR(t[0].b, t[1].b, 1e-6);
        const ages_vec3 zero = {0, 0, 0};
        CHECK(fx.api->light_transmittance(fx.ctx, fx.sky, &zero, t, 1) == AGES_ERR_INVALID_ARG);
    });
    test::section("lights_evaluate matches light_transmittance and the disc solid angle", [] {
        test::Fixture fx;
        fx.set_sun(20);
        ages_sky_light_result r[2];
        CHECK(fx.api->lights_evaluate(fx.ctx, fx.sky, r, 2) == AGES_OK);
        const ages_vec3 d = fx.sun(20).direction_to_light;
        ages_sky_rgb t;
        CHECK(fx.api->light_transmittance(fx.ctx, fx.sky, &d, &t, 1) == AGES_OK);
        CHECK_NEAR(r[0].transmittance.b, t.b, 1e-6);
        CHECK_NEAR(r[0].ground_illuminance_lux.b, 10.0 * t.b, 1e-4);
        const double half = 0.5 * 0.5357 * M_PI / 180.0;
        const double expected = 10.0 / (2.0 * M_PI * (1.0 - double(cosf(float(half)))));
        CHECK_NEAR(r[0].disc_luminance_scalar / expected, 1.0, 1e-5);
        CHECK(r[1].flags == 0);
    });
    return test::done();
}
