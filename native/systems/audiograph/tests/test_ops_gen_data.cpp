// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Range maths, converters, MIDI scale and array ops through OpHarness.
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
typedef std::vector<int32_t> Ints;
typedef std::vector<float> Floats;

bool close(double a, double b, double tolerance = 1e-4) { return fabs(a - b) <= tolerance; }

template <class T>
std::vector<T> items(OpHarness& h, const char* name)
{
    const ArrayHeader& a = h.array_out(name);
    return std::vector<T>(a.data<T>(), a.data<T>() + a.count);
}

void test_range()
{
    OpHarness clamp("ages.math.clamp.float"), low("ages.math.min.int32"), high("ages.math.max.float");
    clamp.set_float("In", 5.0f);
    clamp.set_float("Max", 1.0f);
    low.set_int("A", 3);
    low.set_int("B", -4);
    high.set_float("A", 3.0f);
    high.set_float("B", -4.0f);
    CHECK(clamp.create() && low.create() && high.create());
    CHECK(clamp.float_out("Value") == 1.0f && low.int_out("Value") == -4 && high.float_out("Value") == 3.0f);
    clamp.set_float("In", -2.0f);
    clamp.run();
    CHECK(clamp.float_out("Value") == 0.0f);

    OpHarness audio("ages.math.clamp.audio");
    CHECK(audio.create());
    for (int i = 0; i < kBlock; ++i) {
        audio.audio_in("In")[i] = (float)i;
        audio.audio_in("Min")[i] = 10.0f;
        audio.audio_in("Max")[i] = 20.0f;
    }
    audio.run();
    CHECK(audio.audio_out("Value")[0] == 10.0f && audio.audio_out("Value")[15] == 15.0f);
    CHECK(audio.audio_out("Value")[400] == 20.0f);

    OpHarness smallest("ages.math.abs.int32"), time("ages.math.abs.time");
    smallest.set_int("Input", INT32_MIN);
    time.set_time("Input", -2.5);
    CHECK(smallest.create() && time.create());
    CHECK(smallest.int_out("Value") == INT32_MIN && time.time_out("Value") == 2.5);

    OpHarness map("ages.math.map_range.float");
    map.set_float("In", 2.0f);
    map.set_float("Out Range A", 10.0f);
    map.set_float("Out Range B", 20.0f);
    CHECK(map.create());
    CHECK(map.float_out("Out Value") == 20.0f);
    map.set_bool("Clamped", false);
    map.run();
    CHECK(map.float_out("Out Value") == 30.0f);

    OpHarness whole("ages.math.map_range.int32");
    whole.set_int("In", 55);
    whole.set_int("Out Range B", 10);
    CHECK(whole.create());
    CHECK(whole.int_out("Out Value") == 5);

    // The audio form clamps whatever Clamped says.
    OpHarness wave("ages.math.map_range.audio");
    wave.set_bool("Clamped", false);
    wave.set_float("Out Range A", 0.0f);
    CHECK(wave.create());
    wave.audio_in("In")[0] = 3.0f;
    wave.audio_in("In")[1] = 0.0f;
    wave.run();
    CHECK(wave.audio_out("Out Value")[0] == 1.0f && wave.audio_out("Out Value")[1] == 0.5f);
}

float convert_float(const char* op, const char* in, float value, const char* out)
{
    OpHarness h(op);
    h.set_float(in, value);
    CHECK(h.create());
    h.run();
    return h.float_out(out);
}

void test_convert()
{
    CHECK(close(convert_float("ages.convert.db_to_linear", "Decibels", 0.0f, "Linear Gain"), 1.0));
    CHECK(close(convert_float("ages.convert.db_to_linear", "Decibels", -6.0206f, "Linear Gain"), 0.5));
    CHECK(close(convert_float("ages.convert.linear_to_db", "Linear Gain", 10.0f, "Decibels"), 20.0));
    CHECK(convert_float("ages.convert.linear_to_db", "Linear Gain", 0.0f, "Decibels") == -240.0f);
    CHECK(close(convert_float("ages.convert.freq_to_midi", "Frequency In", 880.0f, "Out MIDI"), 81.0));
    CHECK(close(convert_float("ages.convert.midi_to_freq.float", "MIDI In", 81.0f, "Out Frequency"), 880.0, 1e-2));
    CHECK(close(convert_float("ages.convert.semitones_to_multiplier", "Semitones", 12.0f, "Frequency Multiplier"),
                2.0));
    CHECK(close(convert_float("ages.convert.multiplier_to_semitones", "Frequency Multiplier", 2.0f, "Semitones"),
                12.0));
    CHECK(close(convert_float("ages.convert.q_to_bandwidth", "Q", 1.0f, "Bandwidth"),
                2.0 * log2(0.5 * (1.0 + sqrt(5.0)))));

    OpHarness midi("ages.convert.midi_to_freq.int32");
    CHECK(midi.create());
    CHECK(midi.float_out("Out Frequency") == 261.0f); // note 60, truncated (5.9)

    OpHarness bpm("ages.convert.bpm_to_seconds");
    bpm.set_float("BPM", 120.0f);
    CHECK(bpm.create());
    CHECK(close(bpm.time_out("Seconds"), 0.5));

    OpHarness log("ages.convert.linear_to_log_frequency");
    log.set_float("Value", 0.5f);
    CHECK(log.create());
    CHECK(close(log.float_out("Frequency"), sqrt(20.0 * 20000.0), 0.1));
    const float before = log.float_out("Frequency");
    log.set_float("Max Range", 200.0f);
    log.run();
    CHECK(log.float_out("Frequency") == before); // only Value recomputes (5.9)
    log.set_float("Value", 1.0f);
    log.run();
    CHECK(log.float_out("Frequency") == 200.0f);

    OpHarness time("ages.convert.float_to_time"), back("ages.convert.time_to_int32");
    time.set_float("In", 1.5f);
    back.set_time("In", 2.9);
    CHECK(time.create() && back.create());
    CHECK(time.time_out("Out") == 1.5 && back.int_out("Out") == 2);

    OpHarness spread("ages.convert.float_to_audio"), mean("ages.convert.audio_to_float");
    spread.set_float("In", 0.25f);
    CHECK(spread.create() && mean.create());
    spread.run();
    CHECK(spread.audio_out("Out")[0] == 0.25f && spread.audio_out("Out")[kBlock - 1] == 0.25f);
    for (int i = 0; i < kBlock; ++i) mean.audio_in("In")[i] = (float)i;
    mean.run();
    CHECK(close(mean.float_out("Out"), 239.5));
}

void test_music()
{
    OpHarness scale("ages.music.scale_to_notes");
    CHECK(scale.create());
    CHECK(items<float>(scale, "Scale Array Out") == (Floats{0, 2, 4, 5, 7, 9, 11}));
    scale.set_bool("Chord Tones Only", true);
    scale.run();
    CHECK(items<float>(scale, "Scale Array Out") == (Floats{0, 4, 7, 11}));

    OpHarness quantize("ages.music.note_quantize");
    quantize.set_array<float>("Scale Degrees", {7.0f, 0.0f}); // sorted by the op
    quantize.set_float("Note In", 63.0f);
    CHECK(quantize.create());
    CHECK(quantize.float_out("Note Out") == 60.0f);
    quantize.set_float("Note In", 65.0f);
    quantize.run();
    CHECK(quantize.float_out("Note Out") == 67.0f);
    quantize.set_float("Root Note", 2.0f);
    quantize.set_float("Note In", 63.0f);
    quantize.run();
    CHECK(quantize.float_out("Note Out") == 62.0f);

    OpHarness open("ages.music.note_quantize");
    open.set_float("Note In", 61.25f);
    CHECK(open.create());
    CHECK(open.float_out("Note Out") == 61.25f);
}

void test_array_basics()
{
    OpHarness num("ages.array.num.float"), last("ages.array.last_index.int32");
    num.set_array<float>("Array", {1, 2, 3});
    CHECK(num.create() && last.create());
    CHECK(num.int_out("Num") == 3 && last.int_out("Last Index") == -1);

    OpHarness get("ages.array.get.float");
    get.set_array<float>("Array", {10, 20, 30});
    get.set_int("Index", 1);
    CHECK(get.create());
    CHECK(get.float_out("Element") == 20.0f);
    get.set_int("Index", 2);
    get.run();
    CHECK(get.float_out("Element") == 20.0f); // not before a trigger
    get.trigger("Trigger", 9);
    get.run();
    CHECK(get.float_out("Element") == 30.0f);
    get.set_int("Index", 3);
    get.trigger("Trigger", 0);
    get.run();
    CHECK(get.float_out("Element") == 30.0f); // out of range keeps it
    get.reset();
    CHECK(get.float_out("Element") == 0.0f);

    OpHarness set("ages.array.set.int32");
    set.set_array<int32_t>("Array", {1, 2, 3});
    set.set_int("Index", 1);
    set.set_int("Value", 9);
    CHECK(set.create());
    CHECK(items<int32_t>(set, "Array") == (Ints{1, 2, 3}));
    set.trigger("Trigger", 0);
    set.run();
    CHECK(items<int32_t>(set, "Array") == (Ints{1, 9, 3}));
    set.set_int("Index", -1);
    set.trigger("Trigger", 0);
    set.run();
    CHECK(items<int32_t>(set, "Array") == (Ints{1, 9, 3}));
    set.reset();
    CHECK(items<int32_t>(set, "Array") == (Ints{1, 2, 3}));

    OpHarness join("ages.array.concatenate.int32");
    join.set_array<int32_t>("Left Array", {1, 2});
    join.set_array<int32_t>("Right Array", {3});
    CHECK(join.create());
    const std::vector<uint8_t> initial = join.save_state();
    CHECK(join.array_out("Array").count == 0);
    join.trigger("Trigger", 0);
    join.run();
    CHECK(items<int32_t>(join, "Array") == (Ints{1, 2, 3}));
    join.reset();
    CHECK(join.save_state() == initial);

    OpHarness part("ages.array.subset.int32");
    part.set_array<int32_t>("Array", {1, 2, 3, 4});
    CHECK(part.create());
    const int32_t cases[4][2] = {{1, 2}, {-3, 100}, {3, 1}, {3, INT32_MAX}};
    const Ints expected[4] = {{2, 3}, {1, 2, 3, 4}, {}, {4}};
    for (int i = 0; i < 4; ++i) {
        part.set_int("Start Index", cases[i][0]);
        part.set_int("End Index", cases[i][1]);
        part.trigger("Trigger", 0);
        part.run();
        CHECK(items<int32_t>(part, "Array") == expected[i]);
    }

    // The 8 byte and bool element types.
    OpHarness time("ages.array.get.time"), buffer("ages.array.get.buffer"), flag("ages.array.get.bool");
    time.set_array<double>("Array", {0.5, 0.75});
    buffer.set_array<uint64_t>("Array", {7, 0x100000002ull});
    flag.set_array<int32_t>("Array", {0, 1});
    time.set_int("Index", 1);
    buffer.set_int("Index", 1);
    flag.set_int("Index", 1);
    CHECK(time.create() && buffer.create() && flag.create());
    CHECK(time.time_out("Element") == 0.75 && buffer.buffer_out("Element") == 0x100000002ull);
    CHECK(flag.bool_out("Element"));
}

Ints draw(OpHarness& h, const char* trigger, int count)
{
    Ints values;
    for (int i = 0; i < count; ++i) {
        h.trigger(trigger, 0);
        h.run();
        values.push_back(h.int_out("Value"));
    }
    return values;
}

void test_random_get()
{
    const Ints values = {10, 20, 30, 40, 50, 60};
    OpHarness a("ages.array.random_get.int32"), b("ages.array.random_get.int32"), c("ages.array.random_get.int32");
    for (OpHarness* h : {&a, &b, &c}) {
        h->set_array<int32_t>("In Array", values);
        h->set_int("No Repeats", 3);
    }
    c.node_uid = 2;
    CHECK(a.create() && b.create() && c.create());
    const std::vector<uint8_t> initial = a.save_state();
    CHECK(a.int_out("Value") == 0 && a.int_out("Index") == -1);

    const Ints first = draw(a, "Next", 200);
    CHECK(a.fired("On Next") == Ints{0});
    int seen[6] = {};
    for (size_t i = 0; i < first.size(); ++i) {
        ++seen[first[i] / 10 - 1];
        for (size_t back = 1; back <= 3 && back <= i; ++back) CHECK(first[i] != first[i - back]);
    }
    for (int s : seen) CHECK(s > 10);
    CHECK(draw(b, "Next", 200) == first);
    CHECK(draw(c, "Next", 200) != first);

    a.reset();
    CHECK(a.save_state() == initial);
    CHECK(draw(a, "Next", 200) == first);
    a.trigger("Reset", 5);
    a.run();
    CHECK(a.fired("On Reset") == Ints{5});

    // Weights repeat over the array: only even indices can come up.
    OpHarness w("ages.array.random_get.int32");
    w.set_array<int32_t>("In Array", values);
    w.set_array<float>("Weights", {1.0f, 0.0f});
    w.set_int("No Repeats", 0);
    CHECK(w.create());
    for (int32_t v : draw(w, "Next", 100)) CHECK(v == 10 || v == 30 || v == 50);

    OpHarness empty("ages.array.random_get.float");
    CHECK(empty.create());
    empty.trigger("Next", 3);
    empty.trigger("Reset", 4);
    empty.run();
    CHECK(empty.fired("On Next") == Ints{3} && empty.fired("On Reset") == Ints{4});
    CHECK(empty.int_out("Index") == -1);
}

void test_shuffle()
{
    const Ints values = {1, 2, 3, 4, 5, 6, 7, 8};
    OpHarness h("ages.array.shuffle.int32");
    h.set_array<int32_t>("In Array", values);
    CHECK(h.create());
    const std::vector<uint8_t> initial = h.save_state();
    Ints all;
    for (int i = 0; i < 40; ++i) {
        h.trigger("Next", 0);
        h.run();
        all.push_back(h.int_out("Value"));
        CHECK(h.fired("On Next") == Ints{0});
        CHECK(h.fired("On Shuffle") == (i && i % 8 == 0 ? Ints{0} : Ints{}));
    }
    for (int round = 0; round < 5; ++round) {
        int mask = 0;
        for (int i = 0; i < 8; ++i) mask |= 1 << (all[round * 8 + i] - 1);
        CHECK(mask == 0xff);
    }
    for (size_t i = 1; i < all.size(); ++i) CHECK(all[i] != all[i - 1]);
    h.reset();
    CHECK(h.save_state() == initial);
    CHECK(draw(h, "Next", 40) == all);

    h.reset();
    h.set_bool("Auto Shuffle", false);
    const Ints once = draw(h, "Next", 8);
    CHECK(draw(h, "Next", 8) == once);
    h.trigger("Shuffle", 4);
    h.trigger("Reset Seed", 6);
    h.run();
    CHECK(h.fired("On Shuffle") == Ints{4} && h.fired("On Reset Seed") == Ints{6});
    CHECK(draw(h, "Next", 8) != once);

    OpHarness empty("ages.array.shuffle.float");
    CHECK(empty.create());
    empty.trigger("Next", 3);
    empty.run();
    CHECK(empty.fired("On Next") == Ints{3} && empty.float_out("Value") == 0.0f);
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_range();
    test_convert();
    test_music();
    test_array_basics();
    test_random_get();
    test_shuffle();
    printf("AGES-PASS ops gen data\n");
    return 0;
}
