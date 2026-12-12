// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the ephem tests: a leak-counting host in a chosen space, checks and
// a plugin fixture.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stddef.h>

#include <vector>

#include "ages/ages_ephem.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);   \
            ++test::g_failures;                                                                   \
        }                                                                                         \
    } while (0)

#define CHECK_NEAR(actual_, expected_, tolerance_)                                                \
    do {                                                                                          \
        const double va = (actual_), vb = (expected_);                                            \
        if (!(fabs(va - vb) <= (tolerance_))) {                                                   \
            if (test::g_failures < 30)                                                            \
                printf("  %s:%d: failed: %s = %.9g, expected %.9g\n", __FILE__, __LINE__,         \
                       #actual_, va, vb);                                                         \
            ++test::g_failures;                                                                   \
        }                                                                                         \
    } while (0)

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s ephem %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done() { return g_failures ? 1 : 0; }

inline double angle_diff_deg(double a, double b) { return remainder(a - b, 360.0); }

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 32)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    auto* v = static_cast<std::vector<unsigned char>*>(user);
    const unsigned char* p = static_cast<const unsigned char*>(data);
    v->insert(v->end(), p, p + size);
    return AGES_OK;
}

enum SpaceKind { kZUpRight, kYUpLeft };

// A loaded plugin. instance() creates one ephem.
struct Fixture {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_ephem_api* api = nullptr;

    explicit Fixture(SpaceKind kind = kYUpLeft)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.meters_per_unit = 1.0f;
        if (kind == kZUpRight) {
            space.up = { 0, 0, 1 };
            space.forward = { 1, 0, 0 };
            space.right = { 0, -1, 0 };
            space.handedness = AGES_HANDED_RIGHT;
        } else {
            space.up = { 0, 1, 0 };
            space.forward = { 0, 0, 1 };
            space.right = { 1, 0, 0 };
            space.handedness = AGES_HANDED_LEFT;
        }
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_ephem_api*>(desc->api);
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    ages_ephem instance(int32_t solver = AGES_EPHEM_SOLVER_FULL) const
    {
        ages_ephem_desc d = {};
        d.size = sizeof(d);
        d.version = 1;
        CHECK(api->default_desc(ctx, &d) == AGES_OK);
        d.sun_solver = solver;
        ages_ephem e = {};
        CHECK(api->create(ctx, &d, &e) == AGES_OK);
        return e;
    }
    ages_ephem_observer observer(double lat_deg, double lon_deg, double utc_offset = 0.0) const
    {
        ages_ephem_observer o = {};
        o.size = sizeof(o);
        o.version = 1;
        o.latitude_rad = lat_deg * kDeg;
        o.longitude_rad = lon_deg * kDeg;
        o.utc_offset_hours = utc_offset;
        return o;
    }
    // Sets the local date and the time of day, clock stopped.
    void at(ages_ephem e, int year, int month, int day, double hours) const
    {
        const ages_ephem_date d = date(year, month, day);
        CHECK(api->set_date(ctx, e, &d) == AGES_OK);
        ages_ephem_clock c = clock(e);
        c.time_hours = hours;
        c.flags = 0;
        CHECK(api->set_clock(ctx, e, &c) == AGES_OK);
    }
    ages_ephem_clock clock(ages_ephem e) const
    {
        ages_ephem_clock c = {};
        c.size = sizeof(c);
        c.version = 1;
        CHECK(api->get_clock(ctx, e, &c) == AGES_OK);
        return c;
    }
    ages_ephem_frame frame(ages_ephem e) const
    {
        ages_ephem_frame f = {};
        f.size = sizeof(f);
        f.version = 1;
        CHECK(api->evaluate(ctx, e, &f) == AGES_OK);
        return f;
    }
    static ages_ephem_date date(int year, int month, int day, int hour = 0, int minute = 0, double second = 0.0)
    {
        ages_ephem_date d = {};
        d.year = year;
        d.month = month;
        d.day = day;
        d.hour = hour;
        d.minute = minute;
        d.second = second;
        return d;
    }
    std::vector<unsigned char> save() const
    {
        std::vector<unsigned char> blob;
        ages_writer w = { &blob, write_bytes };
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return blob;
    }
};

}  // namespace test
