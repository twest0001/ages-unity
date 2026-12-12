// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Private/CelestialMaths.cpp,
//           .../Private/CelestialVaultDaySequenceActor.cpp (solver options per body)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Positions of solar-system bodies as seen from the Earth. Matrices keep the
// original's row-vector convention (ages_ephem_epic.h).

#include <math.h>

#include "ages/epic/ages_ephem_epic.h"

#define EPHEM_PI 3.14159265358979323846
#define AU_METERS 149597870700.0
#define SPEED_OF_LIGHT_M_S 299792458.0
#define NEW_MOON_REFERENCE_JD 2460705.025196759 // 2025-01-29 12:36:17 UTC
#define SYNODIC_MONTH_DAYS 29.530588853
#define WGS84_A 6378137.0
#define WGS84_FLATTENING (1.0 / 298.257223563)

static double deg2rad(double d) { return d * (EPHEM_PI / 180.0); }
static double rad2deg(double r) { return r * (180.0 / EPHEM_PI); }
static double arcsec2rad(double a) { return a / 3600.0 * EPHEM_PI / 180.0; }
static double length3(const double v[3]) { return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// ---- 3x3 matrices, row-major, v * M ---------------------------------------
static void rotation_x(double angle, double m[9])
{
    const double c = cos(angle), s = sin(angle);
    const double r[9] = { 1, 0, 0, 0, c, s, 0, -s, c };
    for (int i = 0; i < 9; ++i) m[i] = r[i];
}

static void rotation_z(double angle, double m[9])
{
    const double c = cos(angle), s = sin(angle);
    const double r[9] = { c, s, 0, -s, c, 0, 0, 0, 1 };
    for (int i = 0; i < 9; ++i) m[i] = r[i];
}

static void multiply(const double a[9], const double b[9], double out[9])
{
    double r[9];
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            r[row * 3 + col] = a[row * 3] * b[col] + a[row * 3 + 1] * b[3 + col] + a[row * 3 + 2] * b[6 + col];
        }
    }
    for (int i = 0; i < 9; ++i) out[i] = r[i];
}

static void transform(const double v[3], const double m[9], double out[3])
{
    const double x = v[0], y = v[1], z = v[2];
    out[0] = x * m[0] + y * m[3] + z * m[6];
    out[1] = x * m[1] + y * m[4] + z * m[7];
    out[2] = x * m[2] + y * m[5] + z * m[8];
}

static void inverse_transform(const double v[3], const double m[9], double out[3])
{
    const double x = v[0], y = v[1], z = v[2];
    out[0] = x * m[0] + y * m[1] + z * m[2];
    out[1] = x * m[3] + y * m[4] + z * m[5];
    out[2] = x * m[6] + y * m[7] + z * m[8];
}

void ages_ephem_epic_ecliptic_to_fk5(const double in[3], double out[3])
{
    // VSOP87.doc: dynamical ecliptic J2000 to FK5 J2000. Column-vector form, as
    // printed there (the original stores the transpose for its row vectors).
    const double x = in[0], y = in[1], z = in[2];
    out[0] = x + 0.000000440360 * y - 0.000000190919 * z;
    out[1] = -0.000000479966 * x + 0.917482137087 * y - 0.397776982902 * z;
    out[2] = 0.397776982902 * y + 0.917482137087 * z;
}

// ---- nutation, precession ---------------------------------------------------
void ages_ephem_epic_nutation_2000b(double jc, double* out_dpsi_deg, double* out_deps_deg)
{
    // IAU 2000B truncated to 6 terms (Kaplan, USNO Circular 179).
    const double jc2 = jc * jc, jc3 = jc * jc2, jc4 = jc * jc3;
    const double lp = arcsec2rad(1287104.79305 + 129596581.0481 * jc - 0.5532 * jc2 + 0.000136 * jc3 - 0.00001149 * jc4);
    const double f = arcsec2rad(335779.526232 + 1739527262.8478 * jc - 12.7512 * jc2 - 0.001037 * jc3 + 0.00000417 * jc4);
    const double d = arcsec2rad(1072260.70369 + 1602961601.209 * jc - 6.3706 * jc2 + 0.006593 * jc3 - 0.00003169 * jc4);
    const double om = arcsec2rad(450160.398036 - 6962890.5431 * jc + 7.4722 * jc2 + 0.007702 * jc3 - 0.00005939 * jc4);

    double psi = 0.0, eps = 0.0;
    double a = lp + 2.0 * (f - d + om);
    psi += (-516821.0 + 1226.0 * jc) * sin(a) + -524.0 * cos(a);
    eps += (224386.0 + -677.0 * jc) * cos(a) + -174.0 * sin(a);

    psi += (1475877.0 + -3633.0 * jc) * sin(lp) + 11817.0 * cos(lp);
    eps += (73871.0 + -184.0 * jc) * cos(lp) + -1924.0 * sin(lp);

    a = 2.0 * om;
    psi += (2074554.0 + 207.0 * jc) * sin(a) + -698.0 * cos(a);
    eps += (-897492.0 + 470.0 * jc) * cos(a) + -291.0 * sin(a);

    a = 2.0 * (f + om);
    psi += (-2276413.0 + -234.0 * jc) * sin(a) + 2796.0 * cos(a);
    eps += (978459.0 + -485.0 * jc) * cos(a) + 1374.0 * sin(a);

    a = 2.0 * (f - d + om);
    psi += (-13170906.0 + -1675.0 * jc) * sin(a) + -13696.0 * cos(a);
    eps += (5730336.0 + -3015.0 * jc) * cos(a) + -4587.0 * sin(a);

    psi += (-172064161.0 + -174666.0 * jc) * sin(om) + 33386.0 * cos(om);
    eps += (92052331.0 + 9086.0 * jc) * cos(om) + 15377.0 * sin(om);

    *out_dpsi_deg = psi / 10000000.0 / 3600.0;
    *out_deps_deg = eps / 10000000.0 / 3600.0;
}

static double mean_obliquity_arcsec(double t)
{
    return 84381.406 - 46.836769 * t - 0.0001831 * t * t + 0.0020034 * t * t * t - 0.000000576 * t * t * t * t
           - 0.0000000434 * t * t * t * t * t;
}

double ages_ephem_epic_equation_of_equinoxes_deg(double julian_date)
{
    const double t = ages_ephem_epic_julian_centuries(julian_date);
    // The original's fifth-order term here uses t^6; the effect is below 1e-12
    // degrees, so one obliquity polynomial serves both callers.
    const double obliquity = mean_obliquity_arcsec(t) / 3600.0;
    double dpsi, deps;
    ages_ephem_epic_nutation_2000b(t, &dpsi, &deps);
    return dpsi * cos(deg2rad(obliquity + deps));
}

void ages_ephem_epic_precession_matrix(double julian_date_tt, double out_m[9])
{
    // Fukushima-Williams, IAU 2006.
    const double t = (julian_date_tt - 2451545.5) / 36525.0;
    const double gamma = arcsec2rad(-0.052928 + 10.556378 * t + 0.4932044 * t * t - 0.00031238 * t * t * t
                                    - 0.000002788 * t * t * t * t + 0.000000026 * t * t * t * t * t);
    const double phi = arcsec2rad(84381.412819 - 46.811016 * t + 0.0511268 * t * t + 0.00053289 * t * t * t
                                  - 0.00000044 * t * t * t * t - 0.0000000176 * t * t * t * t * t);
    const double psi = arcsec2rad(-0.041775 + 5038.481484 * t + 1.5584175 * t * t - 0.00018522 * t * t * t
                                  - 0.000026452 * t * t * t * t - 0.0000000148 * t * t * t * t * t);
    const double eps = arcsec2rad(mean_obliquity_arcsec(t));

    double a[9], m[9];
    rotation_z(gamma, a);
    rotation_x(phi, m);
    multiply(m, a, out_m);
    rotation_z(-psi, m);
    multiply(m, out_m, out_m);
    rotation_x(-eps, m);
    multiply(m, out_m, out_m);
}

void ages_ephem_epic_nutation_matrix(double julian_date_tt, double out_m[9])
{
    const double t = (julian_date_tt - 2451545.5) / 36525.0;
    double dpsi, deps;
    ages_ephem_epic_nutation_2000b(t, &dpsi, &deps);
    const double eps = arcsec2rad(mean_obliquity_arcsec(t));

    double a[9], m[9];
    rotation_x(eps, a);
    rotation_z(-deg2rad(dpsi), m);
    multiply(m, a, out_m);
    rotation_x(-(eps + deg2rad(deps)), m);
    multiply(m, out_m, out_m);
}

void ages_ephem_epic_aberration(const double target_au[3], const double earth_velocity[3], double out_au[3])
{
    // Kaplan et al. 1989, eq. 16 and 17.
    const double c = 173.1446326846693; // AU per day
    const double distance = length3(target_au);
    const double speed = length3(earth_velocity);
    if (distance <= 0.0 || speed <= 0.0) {
        for (int i = 0; i < 3; ++i) out_au[i] = target_au[i];
        return;
    }
    const double t = distance / c;
    const double b = speed / c;
    const double cos_d = (target_au[0] * earth_velocity[0] + target_au[1] * earth_velocity[1]
                          + target_au[2] * earth_velocity[2]) / (distance * speed);
    const double y = sqrt(1.0 - b * b);
    const double f1 = b * cos_d;
    const double f2 = (1.0 + f1 / (1.0 + y)) * t;
    for (int i = 0; i < 3; ++i) {
        out_au[i] = (y * target_au[i] + f2 * earth_velocity[i]) / (1.0 + f1);
    }
}

void ages_ephem_epic_geodetic_to_ecef_au(double latitude_deg, double longitude_deg, double altitude_m, double out_au[3])
{
    const double lat = deg2rad(latitude_deg), lon = deg2rad(longitude_deg);
    const double a = WGS84_A / AU_METERS;
    const double k = (1.0 - WGS84_FLATTENING) * (1.0 - WGS84_FLATTENING);
    const double c = 1.0 / sqrt(cos(lat) * cos(lat) + k * (sin(lat) * sin(lat)));
    const double s = k * c;
    const double h = altitude_m / AU_METERS;
    out_au[0] = (a * c + h) * cos(lat) * cos(lon);
    out_au[1] = (a * c + h) * cos(lat) * sin(lon);
    out_au[2] = (a * s + h) * sin(lat);
}

void ages_ephem_epic_xyz_to_radec(const double xyz[3], double* out_ra_deg, double* out_dec_deg, double* out_radius)
{
    const double radius = length3(xyz);
    if (!(radius > 1e-12)) {
        *out_ra_deg = 0.0;
        *out_dec_deg = 0.0;
        *out_radius = 0.0;
        return;
    }
    double ra = atan2(xyz[1], xyz[0]);
    if (ra < 0.0) ra += 2.0 * EPHEM_PI;
    double ratio = xyz[2] / radius;
    if (ratio > 1.0) ratio = 1.0;
    if (ratio < -1.0) ratio = -1.0;
    *out_ra_deg = rad2deg(ra);
    *out_dec_deg = rad2deg(0.5 * EPHEM_PI - acos(ratio));
    *out_radius = radius;
}

// ---- bodies -----------------------------------------------------------------
void ages_ephem_epic_earth_state_at(double julian_date_utc, double leap_override_s, int32_t accuracy,
                                    ephem_epic_earth_state* out)
{
    const double t = ages_ephem_epic_vsop_time(julian_date_utc, leap_override_s);
    double velocity[3];
    ages_ephem_epic_vsop87(EPHEM_EPIC_VSOP_EARTH, t, accuracy, out->location_vsop, velocity);
    ages_ephem_epic_ecliptic_to_fk5(out->location_vsop, out->location_fk5);
    ages_ephem_epic_ecliptic_to_fk5(velocity, out->velocity_fk5);
}

void ages_ephem_epic_body_coords(int32_t vsop_body, const ephem_epic_query* q, const ephem_epic_earth_state* earth,
                                 ephem_epic_coords* out)
{
    const double jd = q->julian_date_utc;
    const double jd_tt = ages_ephem_epic_julian_tt(jd, q->leap_override_s);
    double precession[9], nutation[9];
    ages_ephem_epic_precession_matrix(jd_tt, precession);
    ages_ephem_epic_nutation_matrix(jd_tt, nutation);

    // Body position, corrected for light travel time (3 iterations) unless told not to.
    double body_vsop[3] = { 0.0, 0.0, 0.0 };
    double date = jd;
    const int iterations = q->ignore_light_time ? 1 : 3;
    for (int i = 0; i < iterations; ++i) {
        ages_ephem_epic_vsop87(vsop_body, ages_ephem_epic_vsop_time(date, q->leap_override_s), q->accuracy, body_vsop, 0);
        const double d[3] = { body_vsop[0] - earth->location_vsop[0], body_vsop[1] - earth->location_vsop[1],
                              body_vsop[2] - earth->location_vsop[2] };
        date = jd - (length3(d) * AU_METERS / SPEED_OF_LIGHT_M_S) / 86400.0;
    }

    double heliocentric[3], geocentric[3], observer[3] = { 0.0, 0.0, 0.0 };
    ages_ephem_epic_ecliptic_to_fk5(body_vsop, heliocentric);
    for (int i = 0; i < 3; ++i) geocentric[i] = heliocentric[i] - earth->location_fk5[i];

    if (!q->geocentric) {
        double ecef[3], rotation[9];
        ages_ephem_epic_geodetic_to_ecef_au(q->latitude_deg, q->longitude_deg, q->altitude_m, ecef);
        rotation_z(-deg2rad(ages_ephem_epic_gast_deg(jd)), rotation);
        inverse_transform(ecef, rotation, observer);
        transform(observer, nutation, observer);
        transform(observer, precession, observer);
    }

    double topocentric[3], aberrated[3], precessed[3], of_date[3], radius;
    for (int i = 0; i < 3; ++i) topocentric[i] = geocentric[i] - observer[i];
    ages_ephem_epic_xyz_to_radec(topocentric, &out->ra_j2000_deg, &out->dec_j2000_deg, &radius);

    ages_ephem_epic_aberration(topocentric, earth->velocity_fk5, aberrated);
    inverse_transform(aberrated, precession, precessed);
    inverse_transform(precessed, nutation, of_date);
    ages_ephem_epic_xyz_to_radec(of_date, &out->ra_deg, &out->dec_deg, &radius);

    ages_ephem_epic_aberration(geocentric, earth->velocity_fk5, aberrated);
    inverse_transform(aberrated, precession, precessed);
    inverse_transform(precessed, nutation, of_date);
    ages_ephem_epic_xyz_to_radec(of_date, &out->ra_geocentric_deg, &out->dec_geocentric_deg, &radius);

    out->distance_earth_au = length3(geocentric);
    out->distance_sun_au = length3(heliocentric);
    out->distance_earth_sun_au = length3(earth->location_fk5);
}

double ages_ephem_epic_magnitude(int32_t body, double sun, double earth, double earth_sun, double* out_phase_angle_deg)
{
    // Hilton, "Computing Apparent Planetary Magnitudes for The Astronomical Almanac".
    *out_phase_angle_deg = 0.0;
    if (body == EPHEM_EPIC_VSOP_SUN) {
        return -26.74;
    }
    if (sun <= 0.0 || earth <= 0.0) {
        return 0.0;
    }
    double distance_factor = 5.0 * log10(fabs(earth * sun));
    if (body == EPHEM_EPIC_VSOP_MOON) {
        distance_factor = 5.0 * log10(fabs(earth) / (384400.0 * 1000.0 / AU_METERS)); // Schaefer 1998
    }
    double input = (sun * sun + earth * earth - earth_sun * earth_sun) / (2.0 * sun * earth);
    if (input > 1.0) input = 1.0;
    if (input < -1.0) input = -1.0;
    const double a = rad2deg(acos(input));
    *out_phase_angle_deg = a;
    const double a2 = a * a, a3 = a2 * a, a4 = a3 * a, a5 = a4 * a, a6 = a5 * a;
    const double k = a / 180.0;

    double magnitude = 0.0, phase = 0.0;
    switch (body) {
    case EPHEM_EPIC_VSOP_MERCURY:
        magnitude = -0.613;
        phase = 6.3280E-02 * a - 1.6336E-03 * a2 + 3.3644E-05 * a3 - 3.4265E-07 * a4 + 1.6893E-09 * a5 - 3.0334E-12 * a6;
        break;
    case EPHEM_EPIC_VSOP_VENUS:
        if (a < 163.7) {
            magnitude = -4.384;
            phase = -1.044E-03 * a + 3.687E-04 * a2 - 2.814E-06 * a3 + 8.938E-09 * a4;
        } else {
            magnitude = 236.05828;
            phase = -2.81914 * a + 8.39034E-03 * a2;
        }
        break;
    case EPHEM_EPIC_VSOP_EARTH:
        magnitude = -3.99;
        phase = -1.060E-3 * a + 2.054E-4 * a2;
        break;
    case EPHEM_EPIC_VSOP_MARS:
        if (a < 50.0) {
            magnitude = -1.601;
            phase = 0.02267 * a - 0.0001302 * a2;
        } else {
            magnitude = -0.367;
            phase = -0.02573 * a + 0.0003445 * a2;
        }
        break;
    case EPHEM_EPIC_VSOP_JUPITER:
        if (a < 12.0) {
            magnitude = -9.395;
            phase = -3.7E-04 * a - 6.16E-04 * a2;
        } else {
            magnitude = -9.428;
            phase = -2.5 * log10(1.0 - 1.507 * k - 0.363 * k * k - 0.062 * k * k * k + 2.809 * k * k * k * k
                                 - 1.876 * k * k * k * k * k);
        }
        break;
    case EPHEM_EPIC_VSOP_SATURN: // rings ignored
        if (a < 6.0) {
            magnitude = -8.95;
            phase = -3.7E-04 * a + 6.16E-04 * a2;
        } else {
            magnitude = -8.94;
            phase = 2.446E-4 * a + 2.672E-4 * a2 - 1.505E-6 * a3 + 4.767E-9 * a4;
        }
        break;
    case EPHEM_EPIC_VSOP_URANUS:
        magnitude = -7.19;
        phase = -8.4E-04 * 82.0;
        break;
    case EPHEM_EPIC_VSOP_NEPTUNE:
        magnitude = -7.00;
        phase = 7.944E-3 * a + 9.617E-5 * a2;
        break;
    case EPHEM_EPIC_VSOP_MOON:
        magnitude = -12.73;
        phase = 0.026 * a + 4E-9 * a4;
        break;
    default:
        break;
    }
    return distance_factor + magnitude + phase;
}

double ages_ephem_epic_moon_age(double julian_date_utc)
{
    // Mean synodic month from a known new moon.
    return ages_ephem_epic_mod_positive(julian_date_utc - NEW_MOON_REFERENCE_JD, SYNODIC_MONTH_DAYS) / SYNODIC_MONTH_DAYS;
}

double ages_ephem_epic_illuminated_fraction(double age)
{
    return 0.5 * (1.0 - cos(2.0 * EPHEM_PI * age));
}
