// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the ephem plugin. Everything but the Array members is plain
// data with explicit padding, so the state blob writes it as it is.
#ifndef AGES_EPHEM_INTERNAL_HPP
#define AGES_EPHEM_INTERNAL_HPP

#include <math.h>
#include <string.h>

#include "ages/ages_ephem.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_ephem_epic.h"

namespace ages {
namespace ephem {

using ::ages::Array;
using ::ages::HandlePool;
using ::ages::Host;

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kRadToDeg = 180.0 / kPi;

struct Channel {
    uint32_t id;
    int32_t kind, interp;
    float amplitude, frequency, phase_shift, vertical_shift;
    uint32_t key_count;
    ages_ephem_key* keys;  // host memory, owned; null when key_count is 0
};

// Plain 4-byte fields only: saved as one block.
struct Modifier {
    uint32_t id;
    int32_t priority, mode;
    uint32_t flags;
    float blend_distance, blend_time_s, static_time_hours;
    uint32_t override_count;
    ages_ephem_override overrides[AGES_EPHEM_MAX_OVERRIDES];
    uint32_t enabled;
    float signed_distance;
    ephem_epic_ramp ramp;
};

struct Instance {
    ages_ephem_desc desc;
    ages_ephem_observer observer;
    ages_ephem_date date;   // local; the time-of-day fields are unused
    ages_ephem_clock clock;
    ages_ephem_dst dst;
    ages_ephem_moon moon;
    double time_used;       // clock time after static time, set by advance and set_clock
    ephem_epic_time_blend blend;
    int32_t curve_interp;
    Array<ages_ephem_key> curve;
    Array<Channel> channels;
    Array<Modifier> modifiers;  // highest priority first

    // Cache of the Earth's state; not saved.
    double cache_jd;
    ephem_epic_earth_state cache_earth;

    explicit Instance(Host host) : cache_jd(-1.0)
    {
        curve.init(host);
        channels.init(host);
        modifiers.init(host);
    }
};

inline bool finite(double v) { return __builtin_isfinite(v); }
inline double clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Copies a block into a caller's size/version struct (never more than out->size).
ages_result write_block(void* out, const void* src, uint32_t bytes);

// Validate and clamp. `out` may alias `in`.
ages_result accept_desc(const ages_ephem_desc* in, ages_ephem_desc* out);
ages_result accept_observer(const ages_ephem_observer* in, ages_ephem_observer* out);
ages_result accept_clock(const ages_ephem_clock* in, ages_ephem_clock* out);
ages_result accept_dst(const ages_ephem_dst* in, ages_ephem_dst* out);
ages_result accept_moon(const ages_ephem_moon* in, ages_ephem_moon* out);
ages_result accept_date(const ages_ephem_date* in, ages_ephem_date* out);

void fill_default_desc(ages_ephem_desc* out);
void fill_default_observer(ages_ephem_observer* out);
void fill_default_clock(ages_ephem_clock* out);
void fill_default_dst(ages_ephem_dst* out);

void free_channels(const Host& host, Instance* instance);
float evaluate_keys(const ages_ephem_key* keys, uint32_t count, int32_t interp, float time, float day_length);

// The function table's entries, by file.
#define AGES_EPHEM_FN(name, ...) ages_result AGES_CALL name(ages_plugin_ctx* ctx, __VA_ARGS__)
// ephem_api.cpp
AGES_EPHEM_FN(default_desc, ages_ephem_desc* out);
AGES_EPHEM_FN(default_observer, ages_ephem_observer* out);
AGES_EPHEM_FN(default_clock, ages_ephem_clock* out);
AGES_EPHEM_FN(default_dst, ages_ephem_dst* out);
AGES_EPHEM_FN(julian_from_utc, const ages_ephem_date* utc, double* out);
AGES_EPHEM_FN(utc_from_julian, double julian_date, ages_ephem_date* out);
AGES_EPHEM_FN(sidereal_time, double julian_date, double* gmst, double* gast);
AGES_EPHEM_FN(bodies_at, double jd, const ages_ephem_observer* observer, const int32_t* bodies, uint32_t count,
              ages_ephem_body_state* out);
AGES_EPHEM_FN(sun_events, const ages_ephem_date* date, const ages_ephem_observer* observer, const ages_ephem_dst* dst,
              ages_ephem_events* out);
AGES_EPHEM_FN(is_dst, const ages_ephem_dst* dst, const ages_ephem_date* date, double latitude_rad, int32_t* out);
AGES_EPHEM_FN(star_color, float color_bv, float* out_rgb);
AGES_EPHEM_FN(stars_transform, double jd, const ages_ephem_star_in* in, ages_ephem_star_out* out, uint32_t begin,
              uint32_t end);
AGES_EPHEM_FN(create, const ages_ephem_desc* desc, ages_ephem* out);
AGES_EPHEM_FN(destroy, ages_ephem ephem);
AGES_EPHEM_FN(set_desc, ages_ephem ephem, const ages_ephem_desc* desc);
AGES_EPHEM_FN(set_observer, ages_ephem ephem, const ages_ephem_observer* observer);
AGES_EPHEM_FN(set_date, ages_ephem ephem, const ages_ephem_date* date);
AGES_EPHEM_FN(set_clock, ages_ephem ephem, const ages_ephem_clock* clock);
AGES_EPHEM_FN(set_dst, ages_ephem ephem, const ages_ephem_dst* dst);
AGES_EPHEM_FN(set_moon, ages_ephem ephem, const ages_ephem_moon* moon);
AGES_EPHEM_FN(get_observer, ages_ephem ephem, ages_ephem_observer* out);
AGES_EPHEM_FN(get_date, ages_ephem ephem, ages_ephem_date* out);
AGES_EPHEM_FN(get_clock, ages_ephem ephem, ages_ephem_clock* out);
AGES_EPHEM_FN(evaluate, ages_ephem ephem, ages_ephem_frame* out);
// ephem_daycycle_api.cpp
AGES_EPHEM_FN(set_time_curve, ages_ephem ephem, const ages_ephem_key* keys, uint32_t count, int32_t interp);
AGES_EPHEM_FN(channel_set, ages_ephem ephem, const ages_ephem_channel_desc* desc);
AGES_EPHEM_FN(channel_remove, ages_ephem ephem, uint32_t channel_id);
AGES_EPHEM_FN(modifier_set, ages_ephem ephem, const ages_ephem_modifier_desc* desc);
AGES_EPHEM_FN(modifier_remove, ages_ephem ephem, uint32_t modifier_id);
AGES_EPHEM_FN(modifiers_update, ages_ephem ephem, const ages_ephem_modifier_input* inputs, uint32_t count);
AGES_EPHEM_FN(advance, ages_ephem ephem, double dt_s);
AGES_EPHEM_FN(sample_channels, ages_ephem ephem, const uint32_t* ids, uint32_t count, float* values, uint8_t* found);
AGES_EPHEM_FN(modifier_weights, ages_ephem ephem, const uint32_t* ids, uint32_t count, float* weights);
#undef AGES_EPHEM_FN
// ephem_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace ephem
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool pool;
    ::ages::Array<::ages::ephem::Instance*> instances;  // indexed by HandlePool::index

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        pool.init(h, AGES_EPHEM_MAX_INSTANCES);
        instances.init(h);
    }
    ~ages_plugin_ctx() { clear_state(); }
    ::ages::ephem::Instance* get(ages_ephem e)
    {
        return pool.valid(e.id) ? instances[::ages::HandlePool::index(e.id)] : nullptr;
    }
    void destroy_instance(uint32_t index)
    {
        ::ages::ephem::Instance* inst = instances[index];
        if (!inst) return;
        ::ages::ephem::free_channels(host, inst);
        host.destroy(inst);
        instances[index] = nullptr;
    }
    void clear_state()
    {
        for (uint32_t i = 0; i < instances.size(); ++i) destroy_instance(i);
        instances.clear();
        pool.clear();
    }
};

#endif
