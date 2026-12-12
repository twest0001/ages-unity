// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same scene in Z-up centimetres, Y-up metres and Y-up right-handed asks
// for the same pages and writes the same page tables.
#include "vt_test.hpp"

using namespace test;

struct Space {
    ages_vec3 u, v, up;
    double scale;   // host units per metre
};

struct Trace {
    std::vector<uint32_t> pages;
    std::vector<ages_vt_table_write> writes;
};

static void host_point(const Space& s, double u, double v, double h, double out[3])
{
    out[0] = (u * s.u.x + v * s.v.x + h * s.up.x) * s.scale;
    out[1] = (u * s.u.y + v * s.v.y + h * s.up.y) * s.scale;
    out[2] = (u * s.u.z + v * s.v.z + h * s.up.z) * s.scale;
}

static void record(Trace& t, const Output& out)
{
    t.pages.push_back(out.o.page_count);
    for (uint32_t i = 0; i < out.o.page_count; ++i) {
        const ages_vt_page& p = out.pages[i];
        uint32_t uv[4];
        memcpy(uv, p.uv_min, 8);
        memcpy(uv + 2, p.uv_size, 8);
        const uint32_t fields[5] = { p.level, p.dest_x, p.dest_y, p.flags, p.table_id };
        t.pages.insert(t.pages.end(), fields, fields + 5);
        t.pages.insert(t.pages.end(), uv, uv + 4);
    }
    t.writes.insert(t.writes.end(), out.writes.begin(), out.writes.begin() + out.o.write_count);
}

static Trace play(const Space& s)
{
    Fixture f;
    f.generous();
    ages_vt_volume v = volume(160 * s.scale, 160 * s.scale);
    v.axis_u = s.u;
    v.axis_v = s.v;
    v.axis_up = s.up;
    v.size_up = float(10 * s.scale);
    const ages_vt_texture t = f.texture(f.pool(8), 16, 16, v);
    const uint32_t id = f.info(t).table_id;
    Trace trace;
    Output out;
    OK(f.update(out, 1));
    record(trace, out);
    f.submit({ word(id, 0, 0, 0), word(id, 7, 2, 0), word(id, 3, 3, 2) }, 1);
    OK(f.update(out, 2));
    record(trace, out);

    double a[3], b[3], lo[3], hi[3];
    host_point(s, 2, 2, 0, a);
    host_point(s, 7, 7, 1, b);
    for (int i = 0; i < 3; ++i) {
        lo[i] = a[i] < b[i] ? a[i] : b[i];
        hi[i] = a[i] < b[i] ? b[i] : a[i];
    }
    OK(f.api->invalidate(f.ctx, f.vt, t, lo, hi, AGES_VT_INVALIDATE_NORMAL));
    OK(f.update(out, 3));
    record(trace, out);
    // Preload by box.
    OK(f.api->request_region(f.ctx, f.vt, t, lo, hi, 0));
    OK(f.update(out, 4));
    record(trace, out);
    return trace;
}

static void run()
{
    const Space z_up_cm = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, 100.0 };
    const Space y_up_m = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.0 };
    const Space y_up_rh = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 }, 1.0 };
    const Trace a = play(z_up_cm), b = play(y_up_m), c = play(y_up_rh);
    CHECK(a.pages.size() > 20);
    CHECK(a.pages == b.pages && a.pages == c.pages);
    CHECK(a.writes.size() == b.writes.size() && a.writes.size() == c.writes.size());
    if (a.writes.size() == b.writes.size() && a.writes.size() == c.writes.size()) {
        const size_t bytes = a.writes.size() * sizeof(a.writes[0]);
        CHECK(memcmp(a.writes.data(), b.writes.data(), bytes) == 0);
        CHECK(memcmp(a.writes.data(), c.writes.data(), bytes) == 0);
    }
}

int main()
{
    run();
    return done("space_invariance");
}
