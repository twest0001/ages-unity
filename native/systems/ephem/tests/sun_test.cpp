// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// sun_fast_table, sun_full_vs_fast and the noon smoke check.
#include "ephem_test.hpp"

#include "ages/epic/ages_ephem_epic.h"
#include "epic/testdata/ephem_sun_table.h"

using test::Fixture;
using test::kDeg;

namespace {

void sun_fast_table()
{
    for (const ephem_sun_row& r : EPHEM_SUN_ROWS) {
        ephem_epic_sun_fast s = {};
        ages_ephem_epic_sun_fast_at(r.latitude_deg, r.longitude_deg, r.utc_offset_hours, 0, r.year, r.month, r.day,
                                    r.hour * 3600.0 + r.minute * 60.0, &s);
        CHECK_NEAR(test::angle_diff_deg(s.azimuth_deg, r.azimuth_deg), 0.0, 0.02);
        CHECK_NEAR(s.elevation_deg, r.elevation_deg, 0.02);
        CHECK_NEAR(s.elevation_refracted_deg, r.refracted_deg, 0.02);
    }
}

void sun_full_vs_fast(const Fixture& f)
{
    const ages_ephem full = f.instance(AGES_EPHEM_SOLVER_FULL);
    const ages_ephem fast = f.instance(AGES_EPHEM_SOLVER_FAST);
    const ages_ephem_observer o = f.observer(45.0, 10.0, 1.0);
    CHECK(f.api->set_observer(f.ctx, full, &o) == AGES_OK);
    CHECK(f.api->set_observer(f.ctx, fast, &o) == AGES_OK);
    for (int year = 1950; year <= 2050; year += 5) {
        for (int month = 1; month <= 12; month += 2) {
            for (double hours : { 9.0, 12.0, 15.0 }) {
                f.at(full, year, month, 15, hours);
                f.at(fast, year, month, 15, hours);
                const ages_ephem_body_state a = f.frame(full).sun, b = f.frame(fast).sun;
                CHECK_NEAR(a.elevation_rad / kDeg, b.elevation_rad / kDeg, 0.05);
                CHECK_NEAR(test::angle_diff_deg(a.azimuth_rad / kDeg, b.azimuth_rad / kDeg), 0.0, 0.1);
            }
        }
    }
}

void sun_noon(const Fixture& f)
{
    const ages_ephem e = f.instance();
    const ages_ephem_observer o = f.observer(45.0, 0.0);
    CHECK(f.api->set_observer(f.ctx, e, &o) == AGES_OK);
    f.at(e, 2026, 6, 21, 12.0);
    ages_ephem_frame fr = f.frame(e);
    CHECK_NEAR(fr.sun.elevation_rad / kDeg, 68.4, 1.0);
    CHECK_NEAR(fr.sun.azimuth_rad / kDeg, 180.0, 5.0);
    CHECK(fr.sun_visibility == 1.0f);
    f.at(e, 2026, 6, 21, 0.0);
    fr = f.frame(e);
    CHECK(fr.sun.elevation_rad < 0.0);
    CHECK(fr.sun_visibility == 0.0f);
}

}  // namespace

int main()
{
    {
        Fixture f;
        test::section("sun_fast_table", [] { sun_fast_table(); });
        test::section("sun_full_vs_fast", [&] { sun_full_vs_fast(f); });
        test::section("sun_noon", [&] { sun_noon(f); });
    }
    CHECK(test::g_live == 0);
    return test::done();
}
