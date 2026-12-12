// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Validation, defaults, pure astronomy, instances and evaluate().
#include "ephem_internal.hpp"

namespace ages {
namespace ephem {
namespace {

constexpr double kAuKm = 149597870.7;

// ---- conversions -------------------------------------------------------------

ephem_epic_datetime to_epic(const ages_ephem_date& d)
{
    ephem_epic_datetime e;
    e.year = d.year;
    e.month = d.month;
    e.day = d.day;
    e.hour = d.hour;
    e.minute = d.minute;
    e.second = d.second;
    return e;
}

ages_ephem_date from_epic(const ephem_epic_datetime& e)
{
    ages_ephem_date d = {};
    d.year = e.year;
    d.month = e.month;
    d.day = e.day;
    d.hour = e.hour;
    d.minute = e.minute;
    d.second = e.second;
    return d;
}

ephem_epic_dst_rule to_epic(const ages_ephem_dst_rule& r)
{
    ephem_epic_dst_rule e = { r.kind, r.nth, r.weekday, r.day_of_month, r.month };
    return e;
}

int32_t dst_at(const ages_ephem_dst& dst, const ephem_epic_datetime& local, double latitude_rad)
{
    const ephem_epic_dst_rule start = to_epic(dst.start), end = to_epic(dst.end);
    return ages_ephem_epic_is_dst(dst.mode, latitude_rad * kRadToDeg, &start, &end, dst.switch_hour, &local);
}

int32_t vsop_body(int32_t body)
{
    static const int32_t map[AGES_EPHEM_BODY_COUNT] = {
        EPHEM_EPIC_VSOP_SUN,   EPHEM_EPIC_VSOP_MOON,    EPHEM_EPIC_VSOP_MERCURY,
        EPHEM_EPIC_VSOP_VENUS, EPHEM_EPIC_VSOP_MARS,    EPHEM_EPIC_VSOP_JUPITER,
        EPHEM_EPIC_VSOP_SATURN, EPHEM_EPIC_VSOP_URANUS, EPHEM_EPIC_VSOP_NEPTUNE,
    };
    return map[body];
}

double radius_km(int32_t body)
{
    static const double radius[AGES_EPHEM_BODY_COUNT] = { 695700.0, 1737.4,  2439.7,  6051.8, 3389.5,
                                                          69911.0,  58232.0, 25362.0, 24622.0 };
    return radius[body];
}

// Saemundsson's formula (Meeus 16.4), tapered to zero below the horizon.
double refraction_rad(double elevation_rad)
{
    const double h = elevation_rad * kRadToDeg;
    if (h > 85.0 || h < -5.0) return 0.0;
    const double used = h < -1.0 ? -1.0 : h;
    double arcmin = 1.02 / tan((used + 10.3 / (used + 5.11)) * kDegToRad);
    if (h < -1.0) arcmin *= (h + 5.0) / 4.0;
    return arcmin / 60.0 * kDegToRad;
}

// ---- host space --------------------------------------------------------------

struct HostFrame {
    double north[3], east[3], up[3];
};

HostFrame host_frame(const ages_space& s, double north_offset)
{
    const double f[3] = { s.forward.x, s.forward.y, s.forward.z };
    const double r[3] = { s.right.x, s.right.y, s.right.z };
    HostFrame h;
    h.up[0] = s.up.x;
    h.up[1] = s.up.y;
    h.up[2] = s.up.z;
    const double c = cos(north_offset), n = sin(north_offset);
    for (int i = 0; i < 3; ++i) {
        h.north[i] = f[i] * c + r[i] * n;
        h.east[i] = r[i] * c - f[i] * n;
    }
    return h;
}

ages_vec3 combine(const HostFrame& h, double north, double east, double up)
{
    ages_vec3 v;
    v.x = float(h.north[0] * north + h.east[0] * east + h.up[0] * up);
    v.y = float(h.north[1] * north + h.east[1] * east + h.up[1] * up);
    v.z = float(h.north[2] * north + h.east[2] * east + h.up[2] * up);
    return v;
}

// ---- bodies -------------------------------------------------------------------

struct Instant {
    double jd_utc;
    double leap;
    double lst_rad;  // local apparent sidereal time
    const ephem_epic_earth_state* earth;
    const ages_ephem_observer* observer;
    HostFrame frame;
    int32_t accuracy_earth, accuracy_planets, sun_solver;
};

// az from north towards east.
void to_horizontal(double lst, double latitude, double ra, double dec, double* azimuth, double* elevation)
{
    const double h = lst - ra;
    const double s = clamp(sin(latitude) * sin(dec) + cos(latitude) * cos(dec) * cos(h), -1.0, 1.0);
    *elevation = asin(s);
    double az = atan2(-sin(h) * cos(dec), sin(dec) * cos(latitude) - cos(dec) * sin(latitude) * cos(h));
    if (az < 0.0) az += kTwoPi;
    *azimuth = az;
}

void finish_body(const Instant& at, double refraction, ages_ephem_body_state* b)
{
    b->elevation_refracted_rad = b->elevation_rad + refraction;
    const double el = b->elevation_refracted_rad, az = b->azimuth_rad;
    b->direction = combine(at.frame, cos(el) * cos(az), cos(el) * sin(az), sin(el));
    const double distance = b->distance_au > 0.0 ? b->distance_au : 1.0;
    b->angular_radius_rad = float(asin(clamp(radius_km(b->body) / (distance * kAuKm), 0.0, 1.0)));
    if (el + b->angular_radius_rad > 0.0) b->flags |= AGES_EPHEM_BODY_ABOVE_HORIZON;
}

void sun_fast(const Instant& at, ages_ephem_body_state* b)
{
    ephem_epic_datetime utc;
    ages_ephem_epic_utc_from_julian(at.jd_utc, &utc);
    ephem_epic_sun_fast s;
    ages_ephem_epic_sun_fast_at(at.observer->latitude_rad * kRadToDeg, at.observer->longitude_rad * kRadToDeg, 0.0, 0,
                                utc.year, utc.month, utc.day, utc.hour * 3600.0 + utc.minute * 60.0 + utc.second, &s);
    memset(b, 0, sizeof(*b));
    b->body = AGES_EPHEM_BODY_SUN;
    b->azimuth_rad = s.azimuth_deg * kDegToRad;
    b->elevation_rad = s.elevation_deg * kDegToRad;
    b->dec_rad = s.declination_deg * kDegToRad;
    const double lat = at.observer->latitude_rad, az = b->azimuth_rad, el = b->elevation_rad;
    const double hour_angle = atan2(-sin(az) * cos(el), sin(el) * cos(lat) - cos(el) * sin(lat) * cos(az));
    b->ra_rad = ages_ephem_epic_mod_positive(at.lst_rad - hour_angle, kTwoPi);
    b->magnitude = -26.74;
    b->illuminated_fraction = 1.0;
    finish_body(at, (s.elevation_refracted_deg - s.elevation_deg) * kDegToRad, b);
}

// moon_override may be null.
void compute_body(const Instant& at, int32_t body, const ages_ephem_moon* moon_override, ages_ephem_body_state* b)
{
    if (body == AGES_EPHEM_BODY_SUN && at.sun_solver == AGES_EPHEM_SOLVER_FAST) {
        sun_fast(at, b);
        return;
    }
    const ages_ephem_observer& o = *at.observer;
    ephem_epic_query q = {};
    q.julian_date_utc = at.jd_utc;
    q.leap_override_s = at.leap;
    q.latitude_deg = o.latitude_rad * kRadToDeg;
    q.longitude_deg = o.longitude_rad * kRadToDeg;
    q.altitude_m = o.altitude_m;
    q.geocentric = (o.flags & AGES_EPHEM_OBSERVER_GEOCENTRIC) != 0;
    q.ignore_light_time = body == AGES_EPHEM_BODY_MOON;
    q.accuracy = body == AGES_EPHEM_BODY_MOON || body == AGES_EPHEM_BODY_SUN ? at.accuracy_earth : at.accuracy_planets;
    ephem_epic_coords c;
    ages_ephem_epic_body_coords(vsop_body(body), &q, at.earth, &c);

    memset(b, 0, sizeof(*b));
    b->body = body;
    b->ra_rad = c.ra_deg * kDegToRad;
    b->dec_rad = c.dec_deg * kDegToRad;
    b->distance_au = body == AGES_EPHEM_BODY_SUN ? c.distance_earth_sun_au : c.distance_earth_au;
    double phase_deg = 0.0;
    b->magnitude = ages_ephem_epic_magnitude(vsop_body(body), c.distance_sun_au, c.distance_earth_au,
                                             c.distance_earth_sun_au, &phase_deg);
    b->phase_angle_rad = phase_deg * kDegToRad;
    b->illuminated_fraction = body == AGES_EPHEM_BODY_SUN ? 1.0 : 0.5 * (1.0 + cos(b->phase_angle_rad));

    if (body == AGES_EPHEM_BODY_MOON) {
        b->age = ages_ephem_epic_moon_age(at.jd_utc);
        if (moon_override && (moon_override->flags & AGES_EPHEM_MOON_MANUAL_AGE)) b->age = moon_override->age;
        b->illuminated_fraction = ages_ephem_epic_illuminated_fraction(b->age);
        if (moon_override && (moon_override->flags & AGES_EPHEM_MOON_MANUAL_OFFSET)) {
            ephem_epic_coords sun;
            ephem_epic_query sq = q;
            sq.ignore_light_time = 0;
            ages_ephem_epic_body_coords(EPHEM_EPIC_VSOP_SUN, &sq, at.earth, &sun);
            b->ra_rad = ages_ephem_epic_mod_positive(sun.ra_geocentric_deg * kDegToRad + moon_override->ra_offset_rad,
                                                     kTwoPi);
            b->dec_rad = ages_ephem_epic_mod_positive(
                             sun.dec_geocentric_deg * kDegToRad + moon_override->dec_offset_rad + kPi, kTwoPi) - kPi;
        }
    }
    to_horizontal(at.lst_rad, o.latitude_rad, b->ra_rad, b->dec_rad, &b->azimuth_rad, &b->elevation_rad);
    finish_body(at, refraction_rad(b->elevation_rad), b);
}

float visibility(const ages_ephem_body_state& b)
{
    const double r = b.angular_radius_rad > 0.0f ? b.angular_radius_rad : 0.0047;
    const double t = clamp((b.elevation_refracted_rad + r) / (2.0 * r), 0.0, 1.0);
    return float(t * t * (3.0 - 2.0 * t));
}

Instant make_instant(const ages_space& space, double jd, double leap, const ages_ephem_observer& o,
                     const ephem_epic_earth_state* earth)
{
    Instant at;
    at.jd_utc = jd;
    at.leap = leap;
    at.lst_rad = ages_ephem_epic_mod_positive(ages_ephem_epic_gast_deg(jd) * kDegToRad + o.longitude_rad, kTwoPi);
    at.earth = earth;
    at.observer = &o;
    at.frame = host_frame(space, o.north_offset_rad);
    at.accuracy_earth = AGES_EPHEM_ACCURACY_FULL;
    at.accuracy_planets = AGES_EPHEM_ACCURACY_MILLI;
    at.sun_solver = AGES_EPHEM_SOLVER_FULL;
    return at;
}

bool valid_jd(double jd) { return finite(jd) && jd > 1721425.0 && jd < 5373485.0; }  // years 1 .. 9999

}  // namespace

// ---- blocks ----------------------------------------------------------------

ages_result write_block(void* out, const void* src, uint32_t bytes)
{
    uint32_t size;
    memcpy(&size, out, sizeof(size));
    if (size < 8) return AGES_ERR_INVALID_ARG;
    const uint32_t n = size < bytes ? size : bytes;
    // Keep the caller's size field.
    memcpy(static_cast<uint8_t*>(out) + 4, static_cast<const uint8_t*>(src) + 4, n - 4);
    return AGES_OK;
}

#define CHECK_HEADER(in, type)                                      \
    do {                                                            \
        if (!(in) || (in)->size < sizeof(type)) return AGES_ERR_INVALID_ARG; \
        if ((in)->version != 1) return AGES_ERR_VERSION;            \
    } while (0)

ages_result accept_desc(const ages_ephem_desc* in, ages_ephem_desc* out)
{
    CHECK_HEADER(in, ages_ephem_desc);
    ages_ephem_desc d = *in;
    if (!finite(d.leap_seconds_override)) return AGES_ERR_INVALID_ARG;
    if (d.sun_solver != AGES_EPHEM_SOLVER_FULL && d.sun_solver != AGES_EPHEM_SOLVER_FAST) return AGES_ERR_INVALID_ARG;
    d.size = sizeof(d);
    d.accuracy_earth = int32_t(clamp(d.accuracy_earth, 0, AGES_EPHEM_ACCURACY_PICO));
    d.accuracy_planets = int32_t(clamp(d.accuracy_planets, 0, AGES_EPHEM_ACCURACY_PICO));
    d.flags = 0;
    d.leap_seconds_override = clamp(d.leap_seconds_override, -1000.0, 1000.0);
    *out = d;
    return AGES_OK;
}

ages_result accept_observer(const ages_ephem_observer* in, ages_ephem_observer* out)
{
    CHECK_HEADER(in, ages_ephem_observer);
    ages_ephem_observer o = *in;
    if (!finite(o.latitude_rad) || !finite(o.longitude_rad) || !finite(o.altitude_m) || !finite(o.utc_offset_hours) ||
        !finite(o.north_offset_rad))
        return AGES_ERR_INVALID_ARG;
    o.size = sizeof(o);
    o.latitude_rad = clamp(o.latitude_rad, -0.5 * kPi, 0.5 * kPi);
    if (o.longitude_rad > kPi || o.longitude_rad < -kPi)
        o.longitude_rad = ages_ephem_epic_mod_positive(o.longitude_rad + kPi, kTwoPi) - kPi;
    o.altitude_m = clamp(o.altitude_m, -1000.0, 100000.0);
    o.utc_offset_hours = clamp(o.utc_offset_hours, -24.0, 24.0);
    o.flags &= AGES_EPHEM_OBSERVER_GEOCENTRIC;
    o._pad0 = 0;
    *out = o;
    return AGES_OK;
}

ages_result accept_clock(const ages_ephem_clock* in, ages_ephem_clock* out)
{
    CHECK_HEADER(in, ages_ephem_clock);
    ages_ephem_clock c = *in;
    if (!finite(c.day_length_hours) || !finite(c.time_per_cycle_s) || !finite(c.initial_time_hours) ||
        !finite(c.time_hours) || !finite(c.static_time_hours))
        return AGES_ERR_INVALID_ARG;
    if (!(c.day_length_hours > 0.0)) return AGES_ERR_INVALID_ARG;
    c.size = sizeof(c);
    c.day_length_hours = clamp(c.day_length_hours, 1.0 / 3600.0, 100000.0);
    c.time_per_cycle_s = clamp(c.time_per_cycle_s, 1.0, 1e12);
    c.initial_time_hours = clamp(c.initial_time_hours, 0.0, c.day_length_hours);
    c.time_hours = ages_ephem_epic_wrap_time(c.time_hours, c.day_length_hours);
    c.static_time_hours = ages_ephem_epic_wrap_time(c.static_time_hours, c.day_length_hours);
    c.flags &= AGES_EPHEM_CLOCK_RUN | AGES_EPHEM_CLOCK_ADVANCE_DATE | AGES_EPHEM_CLOCK_STATIC_TIME;
    c._pad0 = 0;
    *out = c;
    return AGES_OK;
}

static bool rule_ok(const ages_ephem_dst_rule& r)
{
    return r.kind >= 0 && r.kind <= 2 && r.nth >= 1 && r.nth <= 5 && r.weekday >= 0 && r.weekday <= 6 &&
           r.day_of_month >= 1 && r.day_of_month <= 31 && r.month >= 1 && r.month <= 12;
}

ages_result accept_dst(const ages_ephem_dst* in, ages_ephem_dst* out)
{
    CHECK_HEADER(in, ages_ephem_dst);
    ages_ephem_dst d = *in;
    if (d.mode < 0 || d.mode > 3 || d.switch_hour < 0 || d.switch_hour > 23 || !rule_ok(d.start) || !rule_ok(d.end))
        return AGES_ERR_INVALID_ARG;
    d.size = sizeof(d);
    d.start._pad0 = d.end._pad0 = 0;
    *out = d;
    return AGES_OK;
}

ages_result accept_moon(const ages_ephem_moon* in, ages_ephem_moon* out)
{
    CHECK_HEADER(in, ages_ephem_moon);
    ages_ephem_moon m = *in;
    if (!finite(m.age) || !finite(m.ra_offset_rad) || !finite(m.dec_offset_rad)) return AGES_ERR_INVALID_ARG;
    m.size = sizeof(m);
    m.flags &= AGES_EPHEM_MOON_MANUAL_AGE | AGES_EPHEM_MOON_MANUAL_OFFSET;
    m._pad0 = 0;
    m.age = ages_ephem_epic_mod_positive(m.age, 1.0);
    *out = m;
    return AGES_OK;
}

ages_result accept_date(const ages_ephem_date* in, ages_ephem_date* out)
{
    if (!in) return AGES_ERR_INVALID_ARG;
    ages_ephem_date d = *in;
    if (d.year < 1 || d.year > 9999 || d.month < 1 || d.month > 12 || d.day < 1 ||
        d.day > ages_ephem_epic_days_in_month(d.year, d.month) || d.hour < 0 || d.hour > 23 || d.minute < 0 ||
        d.minute > 59 || !(d.second >= 0.0 && d.second < 60.0))
        return AGES_EPHEM_ERR_DATE;
    d._pad0 = 0;
    *out = d;
    return AGES_OK;
}

// ---- defaults ----------------------------------------------------------------

void fill_default_desc(ages_ephem_desc* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = 1;
    out->sun_solver = AGES_EPHEM_SOLVER_FULL;
    out->accuracy_earth = AGES_EPHEM_ACCURACY_FULL;
    out->accuracy_planets = AGES_EPHEM_ACCURACY_MILLI;
}

void fill_default_observer(ages_ephem_observer* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = 1;
}

void fill_default_clock(ages_ephem_clock* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = 1;
    out->day_length_hours = 24.0;
    out->time_per_cycle_s = 1200.0;
    out->initial_time_hours = 9.0;
    out->time_hours = 9.0;
    out->flags = AGES_EPHEM_CLOCK_RUN;
}

void fill_default_dst(ages_ephem_dst* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = 1;
    out->mode = AGES_EPHEM_DST_NONE;
    out->switch_hour = 2;
    // Second Sunday of March to first Sunday of November.
    out->start = { AGES_EPHEM_RULE_NTH_WEEKDAY, 2, 6, 1, 3, 0 };
    out->end = { AGES_EPHEM_RULE_NTH_WEEKDAY, 1, 6, 1, 11, 0 };
}

#define DEFAULT_FN(fn, type, fill)                          \
    ages_result AGES_CALL fn(ages_plugin_ctx* ctx, type* out) \
    {                                                       \
        if (!ctx || !out) return AGES_ERR_INVALID_ARG;      \
        type v;                                             \
        fill(&v);                                           \
        return write_block(out, &v, sizeof(v));             \
    }
DEFAULT_FN(default_desc, ages_ephem_desc, fill_default_desc)
DEFAULT_FN(default_observer, ages_ephem_observer, fill_default_observer)
DEFAULT_FN(default_clock, ages_ephem_clock, fill_default_clock)
DEFAULT_FN(default_dst, ages_ephem_dst, fill_default_dst)
#undef DEFAULT_FN

// ---- pure astronomy ------------------------------------------------------------

ages_result AGES_CALL julian_from_utc(ages_plugin_ctx* ctx, const ages_ephem_date* utc, double* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_ephem_date d;
    const ages_result r = accept_date(utc, &d);
    if (r != AGES_OK) return r;
    const ephem_epic_datetime e = to_epic(d);
    *out = ages_ephem_epic_julian_from_utc(&e);
    return AGES_OK;
}

ages_result AGES_CALL utc_from_julian(ages_plugin_ctx* ctx, double julian_date, ages_ephem_date* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (!valid_jd(julian_date)) return AGES_EPHEM_ERR_DATE;
    ephem_epic_datetime e;
    ages_ephem_epic_utc_from_julian(julian_date, &e);
    *out = from_epic(e);
    return AGES_OK;
}

ages_result AGES_CALL sidereal_time(ages_plugin_ctx* ctx, double julian_date, double* gmst, double* gast)
{
    if (!ctx || !gmst || !gast) return AGES_ERR_INVALID_ARG;
    if (!valid_jd(julian_date)) return AGES_EPHEM_ERR_DATE;
    *gmst = ages_ephem_epic_gmst_deg(julian_date) * kDegToRad;
    *gast = ages_ephem_epic_gast_deg(julian_date) * kDegToRad;
    return AGES_OK;
}

ages_result AGES_CALL bodies_at(ages_plugin_ctx* ctx, double jd, const ages_ephem_observer* observer,
                                const int32_t* bodies, uint32_t count, ages_ephem_body_state* out)
{
    if (!ctx || (count && (!bodies || !out))) return AGES_ERR_INVALID_ARG;
    if (!valid_jd(jd)) return AGES_EPHEM_ERR_DATE;
    ages_ephem_observer o;
    const ages_result r = accept_observer(observer, &o);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < count; ++i)
        if (bodies[i] < 0 || bodies[i] >= AGES_EPHEM_BODY_COUNT) return AGES_ERR_INVALID_ARG;
    ephem_epic_earth_state earth;
    ages_ephem_epic_earth_state_at(jd, 0.0, AGES_EPHEM_ACCURACY_FULL, &earth);
    const Instant at = make_instant(ctx->host.space(), jd, 0.0, o, &earth);
    for (uint32_t i = 0; i < count; ++i) compute_body(at, bodies[i], nullptr, &out[i]);
    return AGES_OK;
}

ages_result AGES_CALL sun_events(ages_plugin_ctx* ctx, const ages_ephem_date* date,
                                 const ages_ephem_observer* observer, const ages_ephem_dst* dst, ages_ephem_events* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_ephem_date d;
    ages_ephem_observer o;
    ages_ephem_dst rules;
    ages_result r = accept_date(date, &d);
    if (r == AGES_OK) r = accept_observer(observer, &o);
    if (r == AGES_OK) r = accept_dst(dst, &rules);
    if (r != AGES_OK) return r;
    ephem_epic_datetime noon = to_epic(d);
    noon.hour = 12;
    noon.minute = 0;
    noon.second = 0.0;
    const int32_t summer = dst_at(rules, noon, o.latitude_rad);
    ephem_epic_sun_fast s;
    ages_ephem_epic_sun_fast_at(o.latitude_rad * kRadToDeg, o.longitude_rad * kRadToDeg, o.utc_offset_hours, summer,
                                d.year, d.month, d.day, 43200.0, &s);
    ages_ephem_events e = {};
    e.size = sizeof(e);
    e.version = 1;
    e.sunrise_hours = s.sunrise_hours;
    e.solar_noon_hours = s.solar_noon_hours;
    e.sunset_hours = s.sunset_hours;
    e.flags = s.polar == 1 ? AGES_EPHEM_EVENTS_ALWAYS_UP : s.polar == 2 ? AGES_EPHEM_EVENTS_ALWAYS_DOWN : 0u;
    return write_block(out, &e, sizeof(e));
}

ages_result AGES_CALL is_dst(ages_plugin_ctx* ctx, const ages_ephem_dst* dst, const ages_ephem_date* date,
                             double latitude_rad, int32_t* out)
{
    if (!ctx || !out || !finite(latitude_rad)) return AGES_ERR_INVALID_ARG;
    ages_ephem_date d;
    ages_ephem_dst rules;
    ages_result r = accept_date(date, &d);
    if (r == AGES_OK) r = accept_dst(dst, &rules);
    if (r != AGES_OK) return r;
    *out = dst_at(rules, to_epic(d), latitude_rad);
    return AGES_OK;
}

ages_result AGES_CALL star_color(ages_plugin_ctx* ctx, float color_bv, float* out_rgb)
{
    if (!ctx || !out_rgb || !finite(color_bv)) return AGES_ERR_INVALID_ARG;
    ages_ephem_epic_bv_color(color_bv, out_rgb);
    return AGES_OK;
}

ages_result AGES_CALL stars_transform(ages_plugin_ctx* ctx, double jd, const ages_ephem_star_in* in,
                                      ages_ephem_star_out* out, uint32_t begin, uint32_t end)
{
    if (!ctx || begin > end || (begin < end && (!in || !out))) return AGES_ERR_INVALID_ARG;
    if (!valid_jd(jd)) return AGES_EPHEM_ERR_DATE;
    const double tt = ages_ephem_epic_julian_tt(jd, 0.0);
    double p[9], n[9];
    ages_ephem_epic_precession_matrix(tt, p);
    ages_ephem_epic_nutation_matrix(tt, n);
    for (uint32_t i = begin; i < end; ++i) {
        const ages_ephem_star_in s = in[i];
        ages_ephem_star_out o = {};
        if (finite(s.ra_rad) && finite(s.dec_rad) && finite(s.magnitude) && finite(s.color_bv)) {
            const double v[3] = { cos(s.dec_rad) * cos(s.ra_rad), cos(s.dec_rad) * sin(s.ra_rad), sin(s.dec_rad) };
            // Inverse of the row-vector transforms: precession, then nutation.
            double a[3], b[3];
            for (int k = 0; k < 3; ++k) a[k] = p[k * 3] * v[0] + p[k * 3 + 1] * v[1] + p[k * 3 + 2] * v[2];
            for (int k = 0; k < 3; ++k) b[k] = n[k * 3] * a[0] + n[k * 3 + 1] * a[1] + n[k * 3 + 2] * a[2];
            o.dir.x = float(b[0]);
            o.dir.y = float(b[1]);
            o.dir.z = float(b[2]);
            o.magnitude = s.magnitude;
            float rgb[3];
            star_color(ctx, s.color_bv, rgb);
            o.r = rgb[0];
            o.g = rgb[1];
            o.b = rgb[2];
            o.brightness = float(pow(10.0, -0.4 * clamp(s.magnitude, -30.0, 30.0)));
        }
        out[i] = o;
    }
    return AGES_OK;
}

// ---- instances ---------------------------------------------------------------

ages_result AGES_CALL create(ages_plugin_ctx* ctx, const ages_ephem_desc* desc, ages_ephem* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    ages_ephem_desc d;
    if (desc) {
        const ages_result r = accept_desc(desc, &d);
        if (r != AGES_OK) return r;
    } else {
        fill_default_desc(&d);
    }
    if (ctx->pool.size() >= AGES_EPHEM_MAX_INSTANCES) return AGES_ERR_STATE;
    const uint64_t id = ctx->pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Instance* inst = nullptr;
    if (index < ctx->instances.size() || ctx->instances.resize(index + 1))
        inst = ctx->host.create<Instance>(ctx->host);
    if (!inst) {
        ctx->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->instances[index] = inst;
    inst->desc = d;
    fill_default_observer(&inst->observer);
    fill_default_clock(&inst->clock);
    fill_default_dst(&inst->dst);
    inst->date = {};
    inst->date.year = 2026;
    inst->date.month = 6;
    inst->date.day = 21;
    inst->moon = {};
    inst->moon.size = sizeof(inst->moon);
    inst->moon.version = 1;
    inst->time_used = inst->clock.time_hours;
    inst->blend = {};
    inst->curve_interp = AGES_EPHEM_INTERP_LINEAR;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL destroy(ages_plugin_ctx* ctx, ages_ephem ephem)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->get(ephem)) return AGES_ERR_INVALID_HANDLE;
    ctx->destroy_instance(HandlePool::index(ephem.id));
    ctx->pool.free(ephem.id);
    return AGES_OK;
}

#define SET_FN(fn, type, member, accept, after)                                   \
    ages_result AGES_CALL fn(ages_plugin_ctx* ctx, ages_ephem ephem, const type* in) \
    {                                                                             \
        if (!ctx) return AGES_ERR_INVALID_ARG;                                    \
        Instance* inst = ctx->get(ephem);                                         \
        if (!inst) return AGES_ERR_INVALID_HANDLE;                                \
        const ages_result r = accept(in, &inst->member);                          \
        if (r == AGES_OK) { after; }                                              \
        return r;                                                                 \
    }
SET_FN(set_desc, ages_ephem_desc, desc, accept_desc, inst->cache_jd = -1.0)
SET_FN(set_observer, ages_ephem_observer, observer, accept_observer, (void)0)
SET_FN(set_date, ages_ephem_date, date, accept_date, (void)0)
SET_FN(set_clock, ages_ephem_clock, clock, accept_clock,
       inst->time_used = (inst->clock.flags & AGES_EPHEM_CLOCK_STATIC_TIME) ? inst->clock.static_time_hours
                                                                          : inst->clock.time_hours;
       inst->blend = {})
SET_FN(set_dst, ages_ephem_dst, dst, accept_dst, (void)0)
SET_FN(set_moon, ages_ephem_moon, moon, accept_moon, (void)0)
#undef SET_FN

ages_result AGES_CALL get_observer(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_observer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    return write_block(out, &inst->observer, sizeof(inst->observer));
}

ages_result AGES_CALL get_date(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_date* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    *out = inst->date;
    return AGES_OK;
}

ages_result AGES_CALL get_clock(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_clock* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    return write_block(out, &inst->clock, sizeof(inst->clock));
}

ages_result AGES_CALL evaluate(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_frame* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const double day = inst->clock.day_length_hours;
    double apparent = inst->time_used;
    if (!inst->curve.empty())
        apparent = ages_ephem_epic_wrap_time(
            evaluate_keys(inst->curve.data(), inst->curve.size(), inst->curve_interp, float(apparent), float(day)), day);

    ages_ephem_frame f = {};
    f.size = sizeof(f);
    f.version = 1;
    f.time_hours = inst->time_used;
    f.apparent_time_hours = apparent;

    // Game hours to civil hours on a 24 h day.
    const double civil = apparent / day * 24.0;
    ephem_epic_datetime local = to_epic(inst->date);
    local.hour = int32_t(clamp(floor(civil), 0.0, 23.0));
    local.minute = int32_t(clamp(floor((civil - local.hour) * 60.0), 0.0, 59.0));
    local.second = clamp((civil - local.hour) * 3600.0 - local.minute * 60.0, 0.0, 59.999);
    f.local_date = from_epic(local);
    f.is_dst = dst_at(inst->dst, local, inst->observer.latitude_rad);

    ephem_epic_datetime midnight = local;
    midnight.hour = midnight.minute = 0;
    midnight.second = 0.0;
    const double jd = ages_ephem_epic_julian_from_utc(&midnight) +
                      (civil - inst->observer.utc_offset_hours - (f.is_dst ? 1.0 : 0.0)) / 24.0;
    const double leap = inst->desc.leap_seconds_override;
    f.julian_date_utc = jd;
    f.julian_date_tt = ages_ephem_epic_julian_tt(jd, leap);
    f.gmst_rad = ages_ephem_epic_gmst_deg(jd) * kDegToRad;
    f.gast_rad = ages_ephem_epic_gast_deg(jd) * kDegToRad;

    if (inst->cache_jd != jd) {
        ages_ephem_epic_earth_state_at(jd, leap, inst->desc.accuracy_earth, &inst->cache_earth);
        inst->cache_jd = jd;
    }
    Instant at = make_instant(ctx->host.space(), jd, leap, inst->observer, &inst->cache_earth);
    at.accuracy_earth = inst->desc.accuracy_earth;
    at.accuracy_planets = inst->desc.accuracy_planets;
    at.sun_solver = inst->desc.sun_solver;
    compute_body(at, AGES_EPHEM_BODY_SUN, nullptr, &f.sun);
    compute_body(at, AGES_EPHEM_BODY_MOON, &inst->moon, &f.moon);

    // Images of the equatorial axes (see to_horizontal, linear in the star vector).
    const double lat = inst->observer.latitude_rad, l = at.lst_rad;
    f.star_x = combine(at.frame, -sin(lat) * cos(l), -sin(l), cos(lat) * cos(l));
    f.star_y = combine(at.frame, -sin(lat) * sin(l), cos(l), cos(lat) * sin(l));
    f.star_z = combine(at.frame, cos(lat), 0.0, sin(lat));

    f.sun_visibility = visibility(f.sun);
    f.moon_visibility = visibility(f.moon);
    f.moon_light_scale = float(f.moon.illuminated_fraction) * f.moon_visibility;
    return write_block(out, &f, sizeof(f));
}

}  // namespace ephem
}  // namespace ages
