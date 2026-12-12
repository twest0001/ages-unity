// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// time_roundtrip, sidereal, vsop_ranges, moon_phase (DESIGN section 6) and
// star_precession.
#include "ephem_test.hpp"

using test::Fixture;
using test::kDeg;
using test::kPi;

namespace {

double julian(const Fixture& f, const ages_ephem_date& d)
{
    double jd = 0.0;
    CHECK(f.api->julian_from_utc(f.ctx, &d, &jd) == AGES_OK);
    return jd;
}

void time_roundtrip(const Fixture& f)
{
    CHECK_NEAR(julian(f, Fixture::date(2000, 1, 1, 12)), 2451545.0, 1e-9);
    for (int year = 1500; year <= 2200; ++year) {
        for (int month = 1; month <= 12; ++month) {
            for (int day : { 1, 28 }) {
                const ages_ephem_date d = Fixture::date(year, month, day, 12, 34, 56.0);
                if (year == 1582 && month == 10 && day >= 5 && day < 15) continue;  // the calendar gap
                ages_ephem_date back = {};
                CHECK(f.api->utc_from_julian(f.ctx, julian(f, d), &back) == AGES_OK);
                CHECK(back.year == year && back.month == month && back.day == day);
                CHECK(back.hour == 12 && back.minute == 34);
                CHECK_NEAR(back.second, 56.0, 0.002);
            }
        }
    }
    CHECK_NEAR(julian(f, Fixture::date(1582, 10, 15)) - julian(f, Fixture::date(1582, 10, 4)), 1.0, 1e-9);
    CHECK_NEAR(julian(f, Fixture::date(2027, 1, 1)) - julian(f, Fixture::date(2026, 12, 31)), 1.0, 1e-9);
    const ages_ephem_date bad = Fixture::date(2026, 2, 30);
    double jd = 0.0;
    CHECK(f.api->julian_from_utc(f.ctx, &bad, &jd) == AGES_EPHEM_ERR_DATE);
}

void sidereal(const Fixture& f)
{
    double gmst = 0.0, gast = 0.0;
    CHECK(f.api->sidereal_time(f.ctx, 2451545.0, &gmst, &gast) == AGES_OK);
    CHECK_NEAR(gmst / kDeg, 280.4606, 0.01);
    CHECK(fabs(gast - gmst) / kDeg < 0.006);
}

void vsop_ranges(const Fixture& f)
{
    // Geocentric distance limits in AU, Sun .. Neptune (Moon: 356 000 .. 407 000 km).
    const double lo[AGES_EPHEM_BODY_COUNT] = { 0.983, 356000 / 149597870.7, 0.5, 0.25, 0.36, 3.9, 7.9, 17.2, 28.7 };
    const double hi[AGES_EPHEM_BODY_COUNT] = { 1.017, 407000 / 149597870.7, 1.48, 1.75, 2.7, 6.5, 11.2, 21.2, 31.4 };
    int32_t bodies[AGES_EPHEM_BODY_COUNT];
    for (int i = 0; i < AGES_EPHEM_BODY_COUNT; ++i) bodies[i] = i;
    const ages_ephem_observer o = f.observer(45.0, 0.0);
    for (int step = 0; step < 400; ++step) {
        const double jd = 2433282.5 + step * 91.3;  // 1950 .. 2050
        ages_ephem_body_state s[AGES_EPHEM_BODY_COUNT] = {};
        CHECK(f.api->bodies_at(f.ctx, jd, &o, bodies, AGES_EPHEM_BODY_COUNT, s) == AGES_OK);
        for (int i = 0; i < AGES_EPHEM_BODY_COUNT; ++i) {
            CHECK(s[i].body == i);
            CHECK(s[i].distance_au >= lo[i] && s[i].distance_au <= hi[i]);
            CHECK(s[i].ra_rad >= 0.0 && s[i].ra_rad <= 2.0 * kPi);
            CHECK(fabs(s[i].dec_rad) <= 0.5 * kPi);
            const ages_vec3 v = s[i].direction;
            CHECK_NEAR(v.x * v.x + v.y * v.y + v.z * v.z, 1.0, 1e-5);
        }
    }
}

void moon_phase(const Fixture& f)
{
    const double new_moon = 2460705.025196759, month = 29.530588853;
    const ages_ephem_observer o = f.observer(0.0, 0.0);
    const int32_t moon = AGES_EPHEM_BODY_MOON;
    ages_ephem_body_state s = {};
    CHECK(f.api->bodies_at(f.ctx, new_moon + 1e-6, &o, &moon, 1, &s) == AGES_OK);
    CHECK_NEAR(s.age, 0.0, 1e-5);
    CHECK_NEAR(s.illuminated_fraction, 0.0, 1e-5);
    CHECK(f.api->bodies_at(f.ctx, new_moon + 0.25 * month, &o, &moon, 1, &s) == AGES_OK);
    CHECK_NEAR(s.illuminated_fraction, 0.5, 1e-6);
    CHECK(f.api->bodies_at(f.ctx, new_moon + 0.5 * month, &o, &moon, 1, &s) == AGES_OK);
    CHECK_NEAR(s.illuminated_fraction, 1.0, 1e-9);
}

// A star at RA 0, Dec 0 in J2000, fifty years later. Annual precession there is
// 3.075 s of time in RA and 20.04" in Dec; nutation stays under 0.006 deg.
void star_precession(const Fixture& f)
{
    const ages_ephem_star_in in = { 0.0f, 0.0f, 0.0f, 0.6f };
    ages_ephem_star_out out = {};
    CHECK(f.api->stars_transform(f.ctx, 2451545.0 + 50.0 * 365.25, &in, &out, 0, 1) == AGES_OK);
    CHECK_NEAR(atan2(double(out.dir.y), double(out.dir.x)) / kDeg, 0.6405, 0.01);
    CHECK_NEAR(asin(double(out.dir.z)) / kDeg, 0.2784, 0.01);
    CHECK_NEAR(out.brightness, 1.0, 1e-6);
    CHECK(out.r > 0.0f && out.g > 0.0f && out.b > 0.0f);
}

}  // namespace

int main()
{
    {
        Fixture f;
        test::section("time_roundtrip", [&] { time_roundtrip(f); });
        test::section("sidereal", [&] { sidereal(f); });
        test::section("vsop_ranges", [&] { vsop_ranges(f); });
        test::section("moon_phase", [&] { moon_phase(f); });
        test::section("star_precession", [&] { star_precession(f); });
    }
    CHECK(test::g_live == 0);
    return test::done();
}
