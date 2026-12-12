// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// AD envelope, control, noise, super oscillator and additive synth ops through OpHarness.
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include <vector>

#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
constexpr double kTwoPi = 6.283185307179586;
typedef std::vector<int32_t> Ints;
typedef std::vector<float> Floats;

bool close(double a, double b, double tolerance = 1e-4) { return fabs(a - b) <= tolerance; }

bool within(const Floats& v, float lo, float hi)
{
    for (float x : v)
        if (!(x >= lo && x <= hi)) return false;
    return true;
}

float peak(const Floats& v)
{
    float p = 0.0f;
    for (float x : v) p = fabsf(x) > p ? fabsf(x) : p;
    return p;
}

void test_ad_audio()
{
    OpHarness h("ages.env.ad.audio");
    h.set_time("Attack Time", 0.001); // 48 samples
    h.set_time("Decay Time", 0.002);  // 96 samples
    CHECK(h.create());
    h.trigger("Trigger", 10);

    // Targets are the two straight segments; the output closes 1 % of the gap to
    // the target per sample, and the envelope is done once it has reached the last.
    float value = 0.0f;
    float target = 0.0f;
    int sample = 0;
    int done_at = -1;
    float highest = 0.0f;
    for (int block = 0; block < 6; ++block) {
        h.run();
        CHECK(h.fired("On Trigger") == (block == 0 ? Ints{10} : Ints{}));
        Ints done;
        for (int i = 0; i < kBlock; ++i, ++sample) {
            float expected = 0.0f;
            if (sample >= 10 && done_at < 0) {
                const int index = sample - 10;
                if (index < 48) target = (float)index / 48.0f;
                else if (index < 144) target = 1.0f - (float)(index - 48) / 96.0f;
                if (fabsf(target - value) >= 1e-4f) value += (target - value) * 0.01f;
                expected = value;
                if (index >= 144 && fabsf(target - value) < 1e-4f) {
                    done_at = sample;
                    done.push_back(i);
                }
            }
            highest = value > highest ? value : highest;
            CHECK(close(h.audio_out("Out Envelope")[i], expected, 1e-5));
        }
        CHECK(h.fired("On Done") == done);
    }
    CHECK(done_at > 154 && highest > 0.2f);
}

void test_ad_float()
{
    OpHarness h("ages.env.ad.float"); // 100 blocks a second
    h.set_time("Attack Time", 0.02);
    h.set_time("Decay Time", 0.04);
    CHECK(h.create());
    h.trigger("Trigger", 0);
    const float expected[] = {0.0f, 0.5f, 1.0f, 0.75f, 0.5f, 0.25f, 0.0f};
    int done = 0;
    for (float value : expected) {
        h.run();
        CHECK(close(h.float_out("Out Envelope"), value));
        done += (int)h.fired("On Done").size();
    }
    h.run();
    done += (int)h.fired("On Done").size();
    CHECK(done == 1);
}

void test_crossfade()
{
    OpHarness h("ages.mix.crossfade.float.3");
    h.set_float("Crossfade Value", 1.5f);
    h.set_float("In 0", 1.0f);
    h.set_float("In 1", 10.0f);
    h.set_float("In 2", 20.0f);
    CHECK(h.create());
    h.run();
    CHECK(close(h.float_out("Out"), 15.0f));
    h.set_float("Crossfade Value", 5.0f);
    h.run();
    CHECK(close(h.float_out("Out"), 20.0f));
    h.set_float("Crossfade Value", -1.0f);
    h.run();
    CHECK(close(h.float_out("Out"), 1.0f));

    OpHarness a("ages.mix.crossfade.audio.2");
    CHECK(a.create());
    for (int i = 0; i < kBlock; ++i) {
        a.audio_in("In 0")[i] = 1.0f;
        a.audio_in("In 1")[i] = -1.0f;
    }
    a.run();
    CHECK(a.audio_out("Out")[0] == 1.0f && a.audio_out("Out")[kBlock - 1] == 1.0f);
    a.set_float("Crossfade Value", 1.0f);
    a.run(); // ramps over one block
    CHECK(close(a.audio_out("Out")[0], 1.0f, 1e-2) && close(a.audio_out("Out")[kBlock / 2], 0.0f, 1e-2));
    a.run();
    CHECK(a.audio_out("Out")[0] == -1.0f && a.audio_out("Out")[kBlock - 1] == -1.0f);
}

void test_switch_ramp()
{
    OpHarness h("ages.mix.switch_ramp");
    h.set_time("Smooth Time", 0.001); // 48 samples
    CHECK(h.create());
    for (int i = 0; i < kBlock; ++i) h.audio_in("In Audio")[i] = 0.5f;
    h.run();
    CHECK(h.audio_out("Out Audio")[kBlock - 1] == 0.5f);
    for (int i = 100; i < kBlock; ++i) h.audio_in("In Audio")[i] = -0.5f;
    h.trigger("Trigger", 100);
    h.run();
    const float* out = h.audio_out("Out Audio");
    CHECK(out[99] == 0.5f && close(out[100], 0.5f) && close(out[124], 0.0f) && out[148] == -0.5f);
}

void test_interp_to()
{
    OpHarness h("ages.mix.interp_to");
    h.set_time("Interp Time", 0.05); // 5 blocks; 5.9 counts the block before stepping, so it lands in 4
    h.set_float("Target", 0.0f);
    CHECK(h.create());
    h.run();
    CHECK(h.float_out("Value") == 0.0f);
    h.set_float("Target", 1.0f);
    h.run();
    CHECK(close(h.float_out("Value"), 0.25f, 1e-3));
    h.run(3);
    CHECK(close(h.float_out("Value"), 1.0f, 1e-3));
    h.run();
    CHECK(close(h.float_out("Value"), 1.0f, 1e-3));
}

void test_sample_hold()
{
    OpHarness h("ages.mix.sample_hold");
    CHECK(h.create());
    for (int i = 0; i < kBlock; ++i) h.audio_in("In")[i] = (float)(i + 1);
    h.trigger("Sample And Hold", 100);
    h.run();
    CHECK(h.fired("On Sample And Hold") == Ints{100});
    CHECK(h.audio_out("Out")[99] == 0.0f && h.audio_out("Out")[100] == 101.0f);
    CHECK(h.audio_out("Out")[kBlock - 1] == 101.0f);
    h.run();
    CHECK(h.fired("On Sample And Hold").empty() && h.audio_out("Out")[0] == 101.0f);
}

void test_value()
{
    OpHarness h("ages.value.float");
    h.set_float("Init Value", 2.0f);
    h.set_float("Target Value", 5.0f);
    CHECK(h.create());
    h.run();
    CHECK(h.float_out("Output Value") == 2.0f);
    h.trigger("Set", 7);
    h.run();
    CHECK(h.float_out("Output Value") == 5.0f && h.fired("On Set") == Ints{7});
    h.trigger("Reset", 9);
    h.run();
    CHECK(h.float_out("Output Value") == 2.0f && h.fired("On Reset") == Ints{9} && h.fired("On Set").empty());
    h.trigger("Set", 1);
    h.trigger("Reset", 300);
    h.run();
    CHECK(h.float_out("Output Value") == 5.0f); // Set wins within a block
}

Floats noise_run(int32_t seed, int32_t type, uint64_t uid, int blocks = 2)
{
    OpHarness h("ages.noise.noise");
    h.node_uid = uid;
    h.set_int("Seed", seed);
    h.set_enum("Type", type);
    CHECK(h.create());
    return h.run_audio("Audio", blocks);
}

void test_noise()
{
    for (int32_t type = 0; type < 2; ++type) {
        const Floats a = noise_run(42, type, 1);
        CHECK(a == noise_run(42, type, 2));
        CHECK(a != noise_run(43, type, 1));
        CHECK(noise_run(-1, type, 1) == noise_run(-1, type, 1));
        CHECK(noise_run(-1, type, 1) != noise_run(-1, type, 2));
        CHECK(peak(a) > 0.01f && peak(a) <= 2.0f);
    }
    CHECK(noise_run(42, 0, 1) != noise_run(42, 1, 1));

    OpHarness h("ages.noise.noise");
    CHECK(h.create());
    const Floats first = h.run_audio("Audio", 2);
    h.reset();
    CHECK(h.run_audio("Audio", 2) == first);
}

Floats lf_run(int32_t seed, int32_t interpolation, int blocks)
{
    OpHarness h("ages.noise.lf_noise");
    h.set_int("Seed", seed);
    h.set_enum("Interpolation", interpolation);
    h.set_float("Rate", 50.0f); // half a cycle a block
    h.set_float("Min Value", 2.0f);
    h.set_float("Max Value", 4.0f);
    CHECK(h.create());
    Floats values;
    for (int i = 0; i < blocks; ++i) {
        h.run();
        // Cubic can overshoot; only the scaled output is clamped.
        const float unit = fminf(fmaxf(h.float_out("Normalized"), 0.0f), 1.0f);
        CHECK(close(h.float_out("Out"), 2.0f + 2.0f * unit, 1e-5));
        values.push_back(h.float_out("Out"));
    }
    return values;
}

void test_lf_noise()
{
    const Floats held = lf_run(7, 0, 30);
    CHECK(held == lf_run(7, 0, 30) && held != lf_run(8, 0, 30));
    CHECK(within(held, 2.0f, 4.0f));
    int changes = 0;
    for (size_t i = 1; i < held.size(); ++i) changes += held[i] != held[i - 1];
    CHECK(changes >= 7 && changes <= 15);
    CHECK(within(lf_run(7, 1, 30), 2.0f, 4.0f));
    CHECK(within(lf_run(7, 2, 30), 2.0f, 4.0f));
}

void test_perlin()
{
    OpHarness a("ages.noise.perlin.audio"), b("ages.noise.perlin.audio");
    a.set_float("Seed", 0.25f);
    b.set_float("Seed", 0.25f);
    a.set_int("Layers", 3);
    b.set_int("Layers", 3);
    CHECK(a.create() && b.create());
    const Floats x = a.run_audio("Normalized", 4);
    CHECK(x == b.run_audio("Normalized", 4));
    CHECK(within(x, -1.0f, 1.0f) && peak(x) > 0.0f);
    for (size_t i = 1; i < x.size(); ++i) CHECK(fabsf(x[i] - x[i - 1]) < 0.01f); // the clock runs on
    a.reset();
    CHECK(a.run_audio("Normalized", 4) == x);

    OpHarness f("ages.noise.perlin.float"), g("ages.noise.perlin.float");
    g.node_uid = 2;
    f.connect("X");
    g.connect("X");
    f.set_float("X", 0.7f);
    g.set_float("X", 0.7f);
    f.set_float("Min Value", 0.0f);
    f.set_float("Max Value", 10.0f);
    CHECK(f.create() && g.create());
    f.run();
    g.run();
    const float first = f.float_out("Normalized");
    CHECK(close(f.float_out("Output"), 5.0f + 5.0f * first));
    CHECK(first != g.float_out("Normalized")); // seed -1 differs by node
    f.run();
    CHECK(f.float_out("Normalized") == first); // a connected X is the only clock
}

void test_super()
{
    OpHarness one("ages.osc.super.mono");
    one.set_int("Voices", 1);
    one.set_bool("Limit Output", false);
    CHECK(one.create());
    const Floats x = one.run_audio("Audio", 3);
    for (int i = 0; i < 3 * kBlock; ++i) CHECK(close(x[i], 0.707 * sin(kTwoPi * 440.0 * i / 48000.0), 5e-3));

    for (int shape = 0; shape < 4; ++shape) {
        OpHarness h("ages.osc.super.mono"), fm("ages.osc.super.mono");
        h.set_enum("Type", shape);
        fm.set_enum("Type", shape);
        fm.connect("Modulation");
        CHECK(h.create() && fm.create());
        const std::vector<uint8_t> built = h.save_state();
        const Floats first = h.run_audio("Audio", 3);
        CHECK(within(first, -4.0f, 4.0f) && peak(first) > 0.1f);
        const Floats modulated = fm.run_audio("Audio", 3); // a silent modulator
        for (size_t i = 0; i < first.size(); ++i) CHECK(close(first[i], modulated[i], 1e-3));
        h.reset();
        CHECK(h.save_state() == built);
        CHECK(h.run_audio("Audio", 3) == first);
    }

    OpHarness a("ages.osc.super.mono"), b("ages.osc.super.mono");
    b.node_uid = 2;
    a.set_float("Entropy", 1.0f);
    b.set_float("Entropy", 1.0f);
    CHECK(a.create() && b.create());
    CHECK(a.run_audio("Audio", 2) != b.run_audio("Audio", 2));

    OpHarness narrow("ages.osc.super.stereo"), wide("ages.osc.super.stereo");
    narrow.set_float("Width", 0.0f);
    wide.set_float("Width", 1.0f);
    CHECK(narrow.create() && wide.create());
    narrow.run(2);
    wide.run(2);
    bool same = true, differs = false;
    for (int i = 0; i < kBlock; ++i) {
        same = same && close(narrow.audio_out("Left")[i], narrow.audio_out("Right")[i], 1e-3);
        differs = differs || !close(wide.audio_out("Left")[i], wide.audio_out("Right")[i], 1e-2);
    }
    CHECK(same && differs);

    OpHarness off("ages.osc.super.stereo");
    off.set_bool("Enabled", false);
    CHECK(off.create());
    CHECK(peak(off.run_audio("Left", 2)) == 0.0f);
}

void test_additive()
{
    OpHarness silent("ages.osc.additive");
    CHECK(silent.create());
    CHECK(peak(silent.run_audio("Out Left Audio", 2)) == 0.0f);

    OpHarness h("ages.osc.additive");
    h.set_capacity("HarmonicMultipliers", 4);
    h.set_capacity("Phases", 4);
    h.set_array<float>("HarmonicMultipliers", {1.0f});
    h.set_array<float>("Amplitudes", {0.5f});
    h.set_array<float>("Pan Amounts", {-1.0f});
    CHECK(h.create());
    const std::vector<uint8_t> built = h.save_state();
    const Floats left = h.run_audio("Out Left Audio", 3);
    for (int i = 0; i < 3 * kBlock; ++i) CHECK(close(left[i], 0.5 * sin(kTwoPi * 440.0 * i / 48000.0), 5e-3));
    CHECK(peak(Floats(h.audio_out("Out Right Audio"), h.audio_out("Out Right Audio") + kBlock)) < 1e-6f);
    h.reset();
    CHECK(h.save_state() == built);
    CHECK(h.run_audio("Out Left Audio", 3) == left);

    h.set_array<float>("HarmonicMultipliers", {1.0f, 2.0f}); // rebuilt for the new count
    h.set_array<float>("Amplitudes", {1.0f});
    h.set_array<float>("Pan Amounts", {});
    h.run();
    for (int i = 0; i < kBlock; ++i) {
        const double t = kTwoPi * 440.0 * i / 48000.0;
        CHECK(close(h.audio_out("Out Left Audio")[i], sin(t) + sin(2.0 * t), 1e-2));
    }

    OpHarness quarter("ages.osc.additive");
    quarter.set_array<float>("HarmonicMultipliers", {1.0f});
    quarter.set_array<float>("Phases", {90.0f});
    quarter.set_float("Base Frequency", 100.0f);
    CHECK(quarter.create());
    quarter.run();
    CHECK(close(quarter.audio_out("Out Left Audio")[0], 1.0f, 5e-3));

    OpHarness still("ages.osc.additive");
    still.set_array<float>("HarmonicMultipliers", {3.0f});
    still.set_float("Base Frequency", 0.0f);
    CHECK(still.create());
    CHECK(peak(still.run_audio("Out Left Audio", 2)) == 0.0f);
}

} // namespace

int main()
{
    test_ad_audio();
    test_ad_float();
    test_crossfade();
    test_switch_ramp();
    test_interp_to();
    test_sample_hold();
    test_value();
    test_noise();
    test_lf_noise();
    test_perlin();
    test_super();
    test_additive();
    printf("AGES-PASS ops gen control\n");
    return 0;
}
