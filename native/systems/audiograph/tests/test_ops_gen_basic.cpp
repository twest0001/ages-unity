// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Generator and control ops through OpHarness: oscillators, ADSR, maths, mixer,
// trigger repeat and random. Expected values are worked out here.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
constexpr double kTwoPiD = 6.283185307179586;

typedef std::vector<int32_t> Frames;
typedef std::vector<uint64_t> Times;

bool close(double a, double b, double tolerance) { return fabs(a - b) <= tolerance; }

// ---- oscillators -------------------------------------------------------------------
void test_sine()
{
    // Types: 0 2D rotation, 1 pure math, 2 Bhaskara, 3 wavetable (the default).
    const double tolerance[4] = {2e-3, 1e-3, 3e-3, 2e-3};
    for (int type = 0; type < 4; ++type) {
        OpHarness h("ages.osc.sine.audio");
        h.set_enum("Type", type);
        CHECK(h.create());
        const std::vector<float> out = h.run_audio("Audio", 10);
        const double sign = type == 2 ? -1.0 : 1.0; // 5.9's Bhaskara is inverted
        for (size_t i = 0; i < out.size(); ++i)
            CHECK(close(out[i], sign * sin(kTwoPiD * 440.0 * (double)i / 48000.0), tolerance[type]));
    }
}

// Phase carries over blocks and through save/load; reset restores the new state.
void test_osc_state(const char* name)
{
    OpHarness h(name);
    h.set_float("Frequency", 1234.5f);
    CHECK(h.create());
    const std::vector<uint8_t> initial = h.save_state();
    const std::vector<float> first = h.run_audio("Audio", 3);
    const std::vector<uint8_t> middle = h.save_state();
    const std::vector<float> rest = h.run_audio("Audio", 3);
    h.load_state(middle);
    CHECK(h.run_audio("Audio", 3) == rest);
    h.reset();
    CHECK(h.save_state() == initial);
    CHECK(h.run_audio("Audio", 3) == first);
    for (float v : first) CHECK(v >= -1.05f && v <= 1.05f);
}

void test_sync_and_enable()
{
    OpHarness h("ages.osc.sine.audio");
    h.set_enum("Type", 1);
    CHECK(h.create());
    h.run();
    h.trigger("Sync", 100);
    h.run();
    const float* out = h.audio_out("Audio");
    CHECK(close(out[99], sin(kTwoPiD * 440.0 * (480 + 99) / 48000.0), 1e-3));
    CHECK(out[100] == 0.0f);
    CHECK(close(out[101], sin(kTwoPiD * 440.0 / 48000.0), 2e-5));
    h.set_bool("Enabled", false);
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Audio")[i] == 0.0f);
}

void test_saw_square()
{
    OpHarness saw("ages.osc.saw.audio");
    saw.set_enum("Type", 1); // trivial
    saw.set_float("Frequency", 100.0f);
    saw.set_bool("Bi Polar", false);
    CHECK(saw.create());
    saw.run();
    for (int i = 0; i < kBlock; ++i) CHECK(close(saw.audio_out("Audio")[i], i / 480.0, 1e-4));

    OpHarness square("ages.osc.square.audio");
    square.set_enum("Type", 1);
    square.set_float("Frequency", 100.0f);
    square.set_float("Pulse Width", 0.25f);
    CHECK(square.create());
    square.run();
    CHECK(square.audio_out("Audio")[0] == -1.0f);
    CHECK(square.audio_out("Audio")[118] == -1.0f);
    CHECK(square.audio_out("Audio")[122] == 1.0f);
    CHECK(square.audio_out("Audio")[479] == 1.0f);
}

void test_lfo()
{
    OpHarness h("ages.osc.lfo");
    h.set_float("Frequency", 25.0f); // a quarter cycle per block
    h.set_float("Min Value", 10.0f);
    h.set_float("Max Value", 20.0f);
    CHECK(h.create());
    const double expected[5] = {15.0, 20.0, 15.0, 10.0, 15.0};
    for (double value : expected) {
        h.run();
        CHECK(close(h.float_out("Out"), value, 0.01));
    }
}

// ---- ADSR ------------------------------------------------------------------------------
struct Ease { // FExponentialEase, factor 0.1
    float current = 0.0f, target = 0.0f;
    void set(float v, bool init = false)
    {
        target = v;
        if (init) current = v;
    }
    bool done() const { return fabsf(target - current) < 1e-4f; }
    float next()
    {
        if (!done()) current = current + (target - current) * 0.1f;
        return current;
    }
};

void configure_adsr(OpHarness& h)
{
    h.set_time("Attack Time", 0.001);  // 48 frames
    h.set_time("Decay Time", 0.002);   // 96
    h.set_time("Release Time", 0.001); // 48
}

void test_adsr_audio()
{
    OpHarness h("ages.env.adsr.audio");
    configure_adsr(h);
    CHECK(h.create());
    h.trigger("Trigger Attack", 0);
    h.trigger("Trigger Release", 300);
    h.run();

    float expected[kBlock] = {};
    Ease ease;
    for (int i = 0; i < 48; ++i) expected[i] = (float)(i + 1) / 48.0f;
    ease.set(1.0f, true);
    for (int i = 48; i < 144; ++i) {
        ease.set(1.0f - 0.5f * ((float)(i - 48) / 96.0f));
        expected[i] = ease.next();
    }
    for (int i = 144; i < 300; ++i) {
        ease.set(0.5f);
        expected[i] = ease.next();
    }
    const float at_release = ease.current;
    for (int i = 300; i < 348; ++i) {
        ease.set((float)(at_release * (1.0 - (float)(i - 300) / 48.0f)));
        expected[i] = ease.next();
    }
    ease.set(0.0f);
    int done_at = -1;
    for (int i = 348; i < kBlock; ++i) {
        expected[i] = ease.next();
        if (ease.done()) {
            done_at = i;
            break;
        }
    }
    CHECK(done_at > 348);

    for (int i = 0; i < kBlock; ++i) CHECK(close(h.audio_out("Out Envelope")[i], expected[i], 1e-6));
    CHECK(h.fired("On Attack Triggered") == Frames{0});
    CHECK(h.fired("On Decay Triggered") == Frames{48});
    CHECK(h.fired("On Sustain Triggered") == Frames{144});
    CHECK(h.fired("On Release Triggered") == Frames{300});
    CHECK(h.fired("On Done") == Frames{done_at});

    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out Envelope")[i] == 0.0f);

    {
        OpHarness again("ages.env.adsr.audio");
        configure_adsr(again);
        CHECK(again.create());
        const std::vector<uint8_t> fresh = again.save_state();
        again.trigger("Trigger Attack", 0);
        again.run();
        again.reset();
        CHECK(again.save_state() == fresh);
    }
    h.reset();

    // 5.9: after a trigger away from frame 0 the decay loop overshoots and On
    // Sustain is not fired.
    h.trigger("Trigger Attack", 10);
    h.run();
    CHECK(h.fired("On Decay Triggered") == Frames{58});
    CHECK(h.fired("On Sustain Triggered").empty());
    CHECK(h.audio_out("Out Envelope")[9] == 0.0f);
    CHECK(h.audio_out("Out Envelope")[57] == 1.0f);
    h.run();
    CHECK(h.fired("On Sustain Triggered").empty());
    CHECK(close(h.audio_out("Out Envelope")[479], 0.5, 2e-3));
}

void test_adsr_float()
{
    OpHarness h("ages.env.adsr.float"); // block rate 100 Hz
    h.set_time("Attack Time", 0.04);    // 4 blocks
    h.set_time("Decay Time", 0.02);     // 2
    h.set_time("Release Time", 0.02);   // 2
    CHECK(h.create());
    h.trigger("Trigger Attack", 0);
    for (int block = 0; block < 4; ++block) {
        h.run();
        CHECK(close(h.float_out("Out Envelope"), (block + 1) / 4.0, 1e-6));
        CHECK(h.fired("On Decay Triggered") == (block == 3 ? Frames{0} : Frames{}));
    }
    Ease ease;
    ease.set(1.0f, true);
    ease.set(1.0f);
    h.run();
    CHECK(h.float_out("Out Envelope") == ease.next());
    CHECK(h.fired("On Sustain Triggered").empty());
    ease.set(0.75f);
    h.run();
    CHECK(close(h.float_out("Out Envelope"), ease.next(), 1e-6));
    CHECK(h.fired("On Sustain Triggered") == Frames{0});

    h.trigger("Trigger Release", 0);
    h.run();
    h.run();
    h.run();
    CHECK(h.float_out("Out Envelope") == 0.0f);
    CHECK(h.fired("On Done").empty());
    h.run();
    CHECK(h.fired("On Done") == Frames{0});
}

// ---- maths -----------------------------------------------------------------------------
float float_math(const char* name, float a, float b)
{
    OpHarness h(name);
    h.set_float("PrimaryOperand", a);
    h.set_float("AdditionalOperands", b);
    CHECK(h.create());
    h.run();
    return h.float_out("Out");
}

int32_t int_math(const char* name, int32_t a, int32_t b)
{
    OpHarness h(name);
    h.set_int("PrimaryOperand", a);
    h.set_int("AdditionalOperands", b);
    CHECK(h.create());
    h.run();
    return h.int_out("Out");
}

void test_math()
{
    CHECK(float_math("ages.math.add.float", 2.0f, 3.5f) == 5.5f);
    CHECK(float_math("ages.math.sub.float", 2.0f, 3.5f) == -1.5f);
    CHECK(float_math("ages.math.mul.float", 2.0f, 3.5f) == 7.0f);
    CHECK(float_math("ages.math.div.float", 7.0f, 2.0f) == 3.5f);
    CHECK(float_math("ages.math.div.float", 7.0f, 0.0f) == 7.0f);
    CHECK(float_math("ages.math.pow.float", 2.0f, 10.0f) == 1024.0f);
    CHECK(close(float_math("ages.math.log.float", 2.0f, 8.0f), 3.0, 1e-6));
    CHECK(int_math("ages.math.add.int32", INT32_MAX, 1) == INT32_MIN);
    CHECK(int_math("ages.math.sub.int32", 5, 9) == -4);
    CHECK(int_math("ages.math.mul.int32", 65536, 65536) == 0);
    CHECK(int_math("ages.math.div.int32", 7, 0) == 7);
    CHECK(int_math("ages.math.div.int32", INT32_MIN, -1) == INT32_MIN);
    CHECK(int_math("ages.math.mod.int32", 7, 4) == 3);
    CHECK(int_math("ages.math.mod.int32", INT32_MIN, -1) == 0);
    CHECK(int_math("ages.math.mod.int32", 7, 0) == 7);

    OpHarness time("ages.math.div.time_float");
    time.set_time("PrimaryOperand", 3.0);
    time.set_float("AdditionalOperands", 4.0f);
    CHECK(time.create());
    CHECK(time.time_out("Out") == 0.75); // computed when built, as in 5.9
    time.set_float("AdditionalOperands", 0.0f);
    time.run();
    CHECK(time.time_out("Out") == 3.0);

    const char* audio_ops[3] = {"ages.math.add.audio", "ages.math.sub.audio", "ages.math.mul.audio"};
    for (int op = 0; op < 3; ++op) {
        OpHarness h(audio_ops[op]);
        CHECK(h.create());
        for (int i = 0; i < kBlock; ++i) {
            h.audio_in("PrimaryOperand")[i] = (float)i / 1000.0f;
            h.audio_in("AdditionalOperands")[i] = 0.5f;
        }
        h.run();
        for (int i = 0; i < kBlock; ++i) {
            const float a = (float)i / 1000.0f;
            CHECK(h.audio_out("Out")[i] == (op == 0 ? a + 0.5f : op == 1 ? a - 0.5f : a * 0.5f));
        }
    }
}

// The gain op of the first system: constant, then a one-block ramp on change.
void test_gain()
{
    OpHarness h("ages.math.mul.audio_float");
    h.set_float("AdditionalOperands", 0.5f);
    CHECK(h.create());
    const std::vector<uint8_t> initial = h.save_state();
    for (int i = 0; i < kBlock; ++i) h.audio_in("PrimaryOperand")[i] = 1.0f;
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out")[i] == 0.5f);
    h.set_float("AdditionalOperands", 1.5f);
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(close(h.audio_out("Out")[i], 0.5 + i / 480.0, 1e-4));
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out")[i] == 1.5f);
    h.set_float("AdditionalOperands", 0.5f);
    memset(h.audio_in("PrimaryOperand"), 0, sizeof(float) * kBlock);
    h.reset();
    CHECK(h.save_state() == initial);
}

// ---- mixer ---------------------------------------------------------------------------------
void test_mixer()
{
    OpHarness h("ages.mix.mixer.stereo.2");
    h.set_float("Gain 0", 0.5f);
    h.set_float("Gain 1", 2.0f);
    CHECK(h.create());
    for (int i = 0; i < kBlock; ++i) {
        h.audio_in("In 0 L")[i] = 1.0f;
        h.audio_in("In 0 R")[i] = 2.0f;
        h.audio_in("In 1 L")[i] = 0.25f;
        h.audio_in("In 1 R")[i] = 0.125f;
    }
    h.run();
    for (int i = 0; i < kBlock; ++i) {
        CHECK(h.audio_out("Out L")[i] == 1.0f);
        CHECK(h.audio_out("Out R")[i] == 1.25f);
    }
    h.set_float("Gain 1", 0.0f);
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(close(h.audio_out("Out L")[i], 0.5 + 0.5 * (1.0 - i / 480.0), 1e-4));

    OpHarness mono("ages.mix.mixer.mono.8");
    CHECK(mono.create());
    for (int input = 0; input < 8; ++input) {
        char name[8];
        snprintf(name, sizeof name, "In %d", input);
        for (int i = 0; i < kBlock; ++i) mono.audio_in(name)[i] = (float)(input + 1);
    }
    mono.run();
    for (int i = 0; i < kBlock; ++i) CHECK(mono.audio_out("Out")[i] == 36.0f);
}

// ---- trigger repeat ------------------------------------------------------------------------
void test_repeat()
{
    OpHarness h("ages.trigger.repeat");
    h.set_time("Period", 160.0 / 48000.0);
    h.set_int("Num Repeats", 5);
    CHECK(h.create());
    const std::vector<uint8_t> initial = h.save_state();
    CHECK(h.run_triggers("RepeatOut", 2).empty());
    h.trigger("Start", 0);
    CHECK(h.run_triggers("RepeatOut", 4) == (Times{960, 1120, 1280, 1440, 1600}));
    h.reset();
    CHECK(h.save_state() == initial);
    // The count starts at the top of the block Start arrives in (5.9).
    h.trigger("Start", 100);
    CHECK(h.run_triggers("RepeatOut", 4) == (Times{2880, 3040, 3200, 3360, 3520}));

    h.set_int("Num Repeats", 0);
    h.set_time("Period", 0.2);
    h.trigger("Start", 0);
    const Times start = h.run_triggers("RepeatOut", 41);
    CHECK(start.size() == 3);
    CHECK(start[1] - start[0] == 9600 && start[2] - start[1] == 9600);
    h.trigger("Stop", 0);
    CHECK(h.run_triggers("RepeatOut", 40).empty());
}

// ---- random -------------------------------------------------------------------------------
std::vector<float> draw_floats(OpHarness& h, int count)
{
    std::vector<float> values;
    for (int i = 0; i < count; ++i) {
        h.trigger("Next", 5);
        h.run();
        CHECK(h.fired("On Next") == Frames{5});
        values.push_back(h.float_out("Value"));
    }
    return values;
}

void test_random()
{
    OpHarness a("ages.random.get.float"), b("ages.random.get.float"), c("ages.random.get.float");
    c.node_uid = 2;
    CHECK(a.create() && b.create() && c.create());
    const std::vector<uint8_t> initial = a.save_state();
    const float first = a.float_out("Value");
    const std::vector<float> values = draw_floats(a, 8);
    CHECK(draw_floats(b, 8) == values);
    CHECK(draw_floats(c, 8) != values);

    a.trigger("Reset", 7);
    a.run();
    CHECK(a.fired("On Reset") == Frames{7});
    CHECK(a.float_out("Value") == first);
    CHECK(draw_floats(a, 8) == values);

    {
        OpHarness again("ages.random.get.float");
        CHECK(again.create());
        CHECK(again.save_state() == initial);
        again.trigger("Next", 0);
        again.trigger("Reset", 0);
        again.run();
        again.reset();
        CHECK(again.save_state() == initial);
    }

    // A seed of its own does not depend on the node.
    OpHarness d("ages.random.get.int32"), e("ages.random.get.int32");
    e.node_uid = 99;
    e.seed = 1234;
    d.set_int("Seed", 42);
    e.set_int("Seed", 42);
    d.set_int("Min", -3);
    e.set_int("Min", -3);
    d.set_int("Max", 3);
    e.set_int("Max", 3);
    CHECK(d.create() && e.create());
    bool seen[7] = {};
    for (int i = 0; i < 300; ++i) {
        d.trigger("Next", 0);
        e.trigger("Next", 0);
        d.run();
        e.run();
        const int32_t v = d.int_out("Value");
        CHECK(v == e.int_out("Value"));
        CHECK(v >= -3 && v <= 3);
        seen[v + 3] = true;
    }
    for (bool s : seen) CHECK(s);

    OpHarness flag("ages.random.get.bool"), time("ages.random.get.time");
    time.set_time("Min", 2.0);
    time.set_time("Max", 3.0);
    CHECK(flag.create() && time.create());
    int trues = 0;
    for (int i = 0; i < 200; ++i) {
        flag.trigger("Next", 0);
        time.trigger("Next", 0);
        flag.run();
        time.run();
        trues += flag.bool_out("Value") ? 1 : 0;
        CHECK(time.time_out("Value") >= 2.0 && time.time_out("Value") <= 3.0);
    }
    CHECK(trues > 50 && trues < 150);
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_sine();
    test_osc_state("ages.osc.sine.audio");
    test_osc_state("ages.osc.saw.audio");
    test_osc_state("ages.osc.square.audio");
    test_osc_state("ages.osc.triangle.audio");
    test_sync_and_enable();
    test_saw_square();
    test_lfo();
    test_adsr_audio();
    test_adsr_float();
    test_math();
    test_gain();
    test_mixer();
    test_repeat();
    test_random();
    printf("AGES-PASS ops gen basic\n");
    return 0;
}
