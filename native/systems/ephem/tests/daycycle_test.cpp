// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// dst_rules, clock, modifiers (DESIGN section 6).
#include "ephem_test.hpp"

using test::Fixture;

namespace {

ages_ephem_dst dst_rules_of(const Fixture& f, int32_t mode, ages_ephem_dst_rule start, ages_ephem_dst_rule end)
{
    ages_ephem_dst d = {};
    d.size = sizeof(d);
    d.version = 1;
    CHECK(f.api->default_dst(f.ctx, &d) == AGES_OK);
    d.mode = mode;
    d.start = start;
    d.end = end;
    return d;
}

int dst_at(const Fixture& f, const ages_ephem_dst& d, double lat_deg, int y, int mo, int day, int h, int mi = 0)
{
    const ages_ephem_date date = Fixture::date(y, mo, day, h, mi);
    int32_t is = -1;
    CHECK(f.api->is_dst(f.ctx, &d, &date, lat_deg * test::kDeg, &is) == AGES_OK);
    return is;
}

void dst_rules(const Fixture& f)
{
    const ages_ephem_dst us = dst_rules_of(f, AGES_EPHEM_DST_AUTOMATIC, { AGES_EPHEM_RULE_NTH_WEEKDAY, 2, 6, 1, 3, 0 },
                                           { AGES_EPHEM_RULE_NTH_WEEKDAY, 1, 6, 1, 11, 0 });
    CHECK(dst_at(f, us, 40, 2026, 3, 8, 1, 59) == 0);
    CHECK(dst_at(f, us, 40, 2026, 3, 8, 2) == 1);
    CHECK(dst_at(f, us, 40, 2026, 11, 1, 1) == 1);
    CHECK(dst_at(f, us, 40, 2026, 11, 1, 3) == 0);
    const ages_ephem_dst eu = dst_rules_of(f, AGES_EPHEM_DST_NORTHERN, { AGES_EPHEM_RULE_LAST_WEEKDAY, 1, 6, 1, 3, 0 },
                                           { AGES_EPHEM_RULE_LAST_WEEKDAY, 1, 6, 1, 10, 0 });
    CHECK(dst_at(f, eu, 50, 2026, 3, 28, 12) == 0);
    CHECK(dst_at(f, eu, 50, 2026, 3, 29, 12) == 1);
    CHECK(dst_at(f, eu, 50, 2026, 10, 24, 12) == 1);
    CHECK(dst_at(f, eu, 50, 2026, 10, 25, 12) == 0);
    const ages_ephem_dst au = dst_rules_of(f, AGES_EPHEM_DST_AUTOMATIC, { AGES_EPHEM_RULE_NTH_WEEKDAY, 1, 6, 1, 10, 0 },
                                           { AGES_EPHEM_RULE_NTH_WEEKDAY, 1, 6, 1, 4, 0 });
    CHECK(dst_at(f, au, -33.9, 2026, 1, 15, 12) == 1);
    CHECK(dst_at(f, au, -33.9, 2026, 7, 1, 12) == 0);
    CHECK(dst_at(f, au, -33.9, 2026, 12, 1, 12) == 1);
}

void clock_rules(const Fixture& f)
{
    const ages_ephem e = f.instance();
    ages_ephem_clock c = f.clock(e);
    c.time_per_cycle_s = 240.0;  // 10 s = 1 h
    c.time_hours = 9.0;
    CHECK(f.api->set_clock(f.ctx, e, &c) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 10.0) == AGES_OK);
    CHECK_NEAR(f.clock(e).time_hours, 10.0, 1e-9);

    c.flags = 0;  // paused
    CHECK(f.api->set_clock(f.ctx, e, &c) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 100.0) == AGES_OK);
    CHECK_NEAR(f.clock(e).time_hours, 9.0, 1e-12);

    const ages_ephem_date last = Fixture::date(2026, 12, 31);
    CHECK(f.api->set_date(f.ctx, e, &last) == AGES_OK);
    c.flags = AGES_EPHEM_CLOCK_RUN | AGES_EPHEM_CLOCK_ADVANCE_DATE;
    c.time_hours = 23.5;
    CHECK(f.api->set_clock(f.ctx, e, &c) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 10.0) == AGES_OK);
    CHECK_NEAR(f.clock(e).time_hours, 0.5, 1e-9);
    ages_ephem_date d = {};
    CHECK(f.api->get_date(f.ctx, e, &d) == AGES_OK);
    CHECK(d.year == 2027 && d.month == 1 && d.day == 1);

    c.time_hours = 1.0;
    CHECK(f.api->set_clock(f.ctx, e, &c) == AGES_OK);
    for (int i = 0; i < 1000; ++i) CHECK(f.api->advance(f.ctx, e, 0.01) == AGES_OK);
    CHECK_NEAR(f.clock(e).time_hours, 2.0, 1e-9);

    CHECK(f.api->advance(f.ctx, e, -1.0) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->advance(f.ctx, e, NAN) == AGES_ERR_INVALID_ARG);
}

void modifier_set(const Fixture& f, ages_ephem e, uint32_t id, int32_t priority, int32_t mode, uint32_t flags,
                  float static_time, const ages_ephem_override* o, uint32_t count)
{
    ages_ephem_modifier_desc m = {};
    m.size = sizeof(m);
    m.version = 1;
    m.id = id;
    m.priority = priority;
    m.mode = mode;
    m.flags = flags;
    m.blend_distance = 2.0f;
    m.static_time_hours = static_time;
    m.overrides.data = o;
    m.overrides.count = count;
    m.overrides.stride = sizeof(ages_ephem_override);
    CHECK(f.api->modifier_set(f.ctx, e, &m) == AGES_OK);
}

float sample(const Fixture& f, ages_ephem e, uint32_t id)
{
    float v = -1.0f;
    uint8_t found = 0;
    CHECK(f.api->sample_channels(f.ctx, e, &id, 1, &v, &found) == AGES_OK);
    CHECK(found == 1);
    return v;
}

void modifiers(const Fixture& f)
{
    const ages_ephem e = f.instance();
    const uint32_t fog = ages_name_id("fog");
    const ages_ephem_key keys[2] = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 12.0f, 0.0f, 0.0f, 0.0f } };
    ages_ephem_channel_desc c = {};
    c.size = sizeof(c);
    c.version = 1;
    c.id = fog;
    c.kind = AGES_EPHEM_CHANNEL_KEYS;
    c.interp = AGES_EPHEM_INTERP_LINEAR;
    c.keys.data = keys;
    c.keys.count = 2;
    c.keys.stride = sizeof(ages_ephem_key);
    CHECK(f.api->channel_set(f.ctx, e, &c) == AGES_OK);

    const ages_ephem_override ten = { fog, 10.0f }, twenty = { fog, 20.0f };
    modifier_set(f, e, 1, 0, AGES_EPHEM_MODIFIER_VOLUME, 0, 0.0f, &ten, 1);
    const ages_ephem_modifier_input half = { 1, 1, -1.0f, 0.0f };
    CHECK(f.api->modifiers_update(f.ctx, e, &half, 1) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 0.0) == AGES_OK);
    const uint32_t id = 1;
    float weight = 0.0f;
    CHECK(f.api->modifier_weights(f.ctx, e, &id, 1, &weight) == AGES_OK);
    CHECK_NEAR(weight, 0.5, 1e-6);
    CHECK_NEAR(sample(f, e, fog), 5.0, 1e-5);

    modifier_set(f, e, 2, 5, AGES_EPHEM_MODIFIER_GLOBAL, 0, 0.0f, &twenty, 1);
    CHECK(f.api->advance(f.ctx, e, 0.0) == AGES_OK);
    CHECK_NEAR(sample(f, e, fog), 20.0, 1e-5);
    CHECK(f.api->modifier_remove(f.ctx, e, 2) == AGES_OK);
    CHECK(f.api->modifier_remove(f.ctx, e, 2) == AGES_ERR_NOT_FOUND);

    // 23:00 towards 01:00 goes through midnight.
    CHECK(f.api->modifier_remove(f.ctx, e, 1) == AGES_OK);
    f.at(e, 2026, 6, 21, 23.0);
    modifier_set(f, e, 3, 0, AGES_EPHEM_MODIFIER_VOLUME, AGES_EPHEM_MODIFIER_STATIC_TIME, 1.0f, nullptr, 0);
    const ages_ephem_modifier_input in = { 3, 1, -1.0f, 0.0f };
    CHECK(f.api->modifiers_update(f.ctx, e, &in, 1) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 0.0) == AGES_OK);
    CHECK_NEAR(test::angle_diff_deg(f.frame(e).time_hours * 15.0, 0.0), 0.0, 0.01);

    const ages_ephem_modifier_input full = { 3, 1, -5.0f, 0.0f };
    CHECK(f.api->modifiers_update(f.ctx, e, &full, 1) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 0.0) == AGES_OK);
    CHECK_NEAR(f.frame(e).time_hours, 1.0, 1e-5);
}

}  // namespace

int main()
{
    {
        Fixture f;
        test::section("dst_rules", [&] { dst_rules(f); });
        test::section("clock", [&] { clock_rules(f); });
        test::section("modifiers", [&] { modifiers(f); });
    }
    CHECK(test::g_live == 0);
    return test::done();
}
