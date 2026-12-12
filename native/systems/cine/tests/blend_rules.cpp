// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// How sections of one property combine, section easing, and the time seen by
// animation clips and nested sequences.
#include "cine_test.hpp"

using test::key;
using test::Seq;

namespace {

struct Part {
    double value;
    int32_t blend;
    double weight;
};

// The property "x" at `tick`, starting from `initial`, with sections over the whole range.
double blend(const std::vector<Part>& parts, double initial, int32_t tick = 500, int32_t ease_in = 0,
             int32_t curve = AGES_CINE_EASE_LINEAR, int32_t type = AGES_CINE_TRACK_FLOAT)
{
    test::Fixture fx;
    Seq s;
    s.track(type, s.binding("a"), "x");
    for (size_t i = 0; i < parts.size(); ++i) {
        const uint32_t value = s.constant(parts[i].value);
        const uint32_t weight = s.constant(parts[i].weight);
        ages_cine_section_desc& sec = s.add(0, 1000, value, 1);
        sec.blend = parts[i].blend;
        sec.order = int32_t(i);
        sec.row = int32_t(i);
        sec.weight_channel = int32_t(weight);
        sec.ease_in_ticks = ease_in;
        sec.ease_in_curve = curve;
    }
    fx.load(1, fx.cook(s));
    const ages_cine_player p = fx.create(1);
    fx.jump(p, tick);
    fx.advance(0.0, initial);
    return fx.value(p, "x");
}

} // namespace

int main()
{
    test::section("blend types", [] {
        const int32_t abs = AGES_CINE_BLEND_ABSOLUTE;
        CHECK_NEAR(blend({{10, abs, 1}, {20, abs, 1}}, 0), 15.0, 1e-6);
        CHECK_NEAR(blend({{3, AGES_CINE_BLEND_RELATIVE, 1}}, 2), 5.0, 1e-6);
        CHECK_NEAR(blend({{10, abs, 1}, {1, AGES_CINE_BLEND_ADDITIVE, 1}}, 0), 11.0, 1e-6);
        CHECK_NEAR(blend({{1, AGES_CINE_BLEND_ADDITIVE, 1}}, 2), 3.0, 1e-6);
        CHECK_NEAR(blend({{10, abs, 1}, {20, AGES_CINE_BLEND_OVERRIDE, 0.25}}, 0), 12.5, 1e-6);
        CHECK_NEAR(blend({{10, abs, 0.5}}, 2), 6.0, 1e-6); // a partial weight ramps from the initial value
        CHECK_NEAR(blend({{10, AGES_CINE_BLEND_ADDITIVE_FROM_BASE, 1}}, 2), 2.0, 1e-6);
    });

    test::section("bool, integer, byte and enum blending", [] {
        const int32_t abs = AGES_CINE_BLEND_ABSOLUTE;
        auto of = [](int32_t type, const std::vector<Part>& parts, double initial = 0.0, int32_t ease = 0,
                     int32_t tick = 500) {
            return blend(parts, initial, tick, ease, AGES_CINE_EASE_LINEAR, type);
        };
        // Bool: any true contributor wins, whatever the order or weight.
        CHECK(of(AGES_CINE_TRACK_BOOL, {{1, abs, 1}, {0, abs, 1}}) == 1.0);
        CHECK(of(AGES_CINE_TRACK_BOOL, {{0, abs, 1}, {1, abs, 0.1}}) == 1.0);
        CHECK(of(AGES_CINE_TRACK_BOOL, {{0, abs, 1}, {0, abs, 1}}) == 0.0);
        // Integer: weighted average truncated, additive on top, relative from the initial value.
        CHECK(of(AGES_CINE_TRACK_INTEGER, {{10, abs, 1}, {21, abs, 1}}) == 15.0);
        CHECK(of(AGES_CINE_TRACK_INTEGER, {{10, abs, 1}, {3, AGES_CINE_BLEND_ADDITIVE, 1}}) == 13.0);
        CHECK(of(AGES_CINE_TRACK_INTEGER, {{3, AGES_CINE_BLEND_RELATIVE, 1}}, 4) == 7.0);
        CHECK(of(AGES_CINE_TRACK_INTEGER, {{9, abs, 0.5}}, 1) == 4.0); // trunc(1 * 0.5 + trunc(9 * 0.5)) / 1
        // Byte and enum step: the highest order wins, a section at zero weight is skipped.
        CHECK(of(AGES_CINE_TRACK_BYTE, {{2, abs, 1}, {7, abs, 1}}) == 7.0);
        CHECK(of(AGES_CINE_TRACK_BYTE, {{2, abs, 1}, {7, abs, 0.0}}) == 2.0);
        CHECK(of(AGES_CINE_TRACK_BYTE, {{2, abs, 1}, {7, abs, 1}}, 0.0, 200, 100) == 7.0);
    });

    test::section("easing", [] {
        const int32_t abs = AGES_CINE_BLEND_ABSOLUTE;
        CHECK_NEAR(blend({{16, abs, 1}}, 0, 100, 200), 8.0, 1e-5);
        CHECK_NEAR(blend({{16, abs, 1}}, 0, 50, 200, AGES_CINE_EASE_CUBIC + AGES_CINE_EASE_INOUT), 1.0, 1e-5);
        CHECK_NEAR(blend({{16, abs, 1}}, 0, 100, 200, AGES_CINE_EASE_QUAD + AGES_CINE_EASE_IN), 4.0, 1e-5);
        CHECK_NEAR(blend({{16, abs, 1}}, 0, 100, 200, AGES_CINE_EASE_QUAD + AGES_CINE_EASE_OUT), 12.0, 1e-5);
    });

    test::section("animation clip time", [] {
        for (uint32_t flags : {uint32_t(AGES_CINE_CLIP_LOOP), uint32_t(AGES_CINE_CLIP_LOOP | AGES_CINE_CLIP_REVERSE)}) {
            test::Fixture fx;
            Seq s;
            ages_cine_clip_desc clip = {};
            clip.clip_id = 9;
            clip.flags = flags;
            clip.play_rate = 1.0f;
            clip.duration_seconds = 1.0f;
            s.clips.push_back(clip);
            s.track(AGES_CINE_TRACK_ANIMATION, s.binding("a"));
            s.add(100, 2000).payload = 0;
            s.end = 2000;
            fx.load(1, fx.cook(s));
            const ages_cine_player p = fx.create(1);
            fx.jump(p, 1100); // 1000 ticks = 1.25 s into a 1 s clip
            fx.advance(0.0);
            const test::Frame f = fx.evaluate(p);
            CHECK(f.sample_counts[0] == 1);
            CHECK_NEAR(f.samples[0].time_seconds, (flags & AGES_CINE_CLIP_REVERSE) ? 0.75 : 0.25, 1e-5);
        }
    });

    test::section("nested time with rate and offsets", [] {
        test::Fixture fx;
        Seq inner;
        inner.end = 400;
        inner.track(AGES_CINE_TRACK_FLOAT, inner.binding("b"), "y");
        inner.add(0, 400, inner.curve({key(0, 0.0), key(399, 399.0)}), 1);
        const std::vector<uint8_t> blob = fx.cook(inner);
        fx.load(1, blob);
        Seq outer;
        ages_cine_sub_desc sub = {};
        sub.content_hash = test::Fixture::hash_of(blob);
        sub.play_rate = 2.0f;
        sub.start_offset_ticks = 50;
        outer.subs.push_back(sub);
        outer.track(AGES_CINE_TRACK_SEQUENCE);
        outer.add(100, 1000).payload = 0;
        fx.load(2, fx.cook(outer));
        const ages_cine_player p = fx.create(2);
        fx.jump(p, 200);
        fx.advance(0.0);
        CHECK_NEAR(fx.value(p, "y"), 250.0, 1e-5); // 50 + (200 - 100) * 2
        fx.jump(p, 300); // 450 is past the inner range: nothing there
        fx.advance(0.0);
        CHECK(fx.player(p).active_sections == 0);
    });

    CHECK(test::g_live == 0);
    return test::done();
}
