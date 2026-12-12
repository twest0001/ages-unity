// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The M1 effect ops (biquad, delay, plate reverb) through OpHarness: reference
// values worked out here, silence in/out, reset back to the post-init bytes, and
// a save/load in the middle of a render.
#include <math.h>
#include <string.h>

#include <functional>
#include <vector>

#include "epic/dsp/late_reflections_fast.hpp"
#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
constexpr double kPiD = 3.141592653589793;

// A repeatable test signal.
float signal_at(int n) { return 0.4f * (float)sin(0.031 * n) + 0.3f * (float)sin(0.47 * n + 1.0) + (n == 0 ? 0.5f : 0.0f); }

void feed(OpHarness& h, const char* name, uint64_t block)
{
    float* in = h.audio_in(name);
    for (int i = 0; i < kBlock; ++i) in[i] = signal_at((int)block * kBlock + i);
}

void silence(OpHarness& h, const char* name) { memset(h.audio_in(name), 0, sizeof(float) * kBlock); }

bool all_zero(const std::vector<float>& x)
{
    for (float v : x)
        if (v != 0.0f) return false;
    return true;
}

void append(std::vector<float>& to, const float* from) { to.insert(to.end(), from, from + kBlock); }

// ---- the checks every op gets ------------------------------------------------------
struct Case {
    const char* op;
    std::vector<const char*> audio_inputs;
    std::vector<const char*> outputs;
    std::function<void(OpHarness&)> configure; // before create()
};

void configure_and_create(OpHarness& h, const Case& c)
{
    if (c.configure) c.configure(h);
    CHECK(h.create());
}

std::vector<float> render(OpHarness& h, const Case& c, int first_block, int blocks)
{
    std::vector<float> all;
    for (int b = 0; b < blocks; ++b) {
        for (const char* name : c.audio_inputs) feed(h, name, (uint64_t)(first_block + b));
        h.run();
        for (const char* name : c.outputs) append(all, h.audio_out(name));
    }
    return all;
}

void check_common(const Case& c)
{
    // Defaults: silence in, silence out.
    {
        OpHarness h(c.op);
        CHECK(h.create());
        for (int b = 0; b < 150; ++b) {
            h.run();
            for (const char* name : c.outputs)
                for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out(name)[i] == 0.0f);
        }
    }
    // Reset returns the whole arena to its post-init bytes.
    {
        OpHarness h(c.op);
        configure_and_create(h, c);
        const std::vector<uint8_t> initial = h.save_state();
        const std::vector<float> first = render(h, c, 0, 8);
        CHECK(!all_zero(first));
        for (const char* name : c.audio_inputs) silence(h, name);
        h.reset();
        CHECK(h.save_state() == initial);
        CHECK(render(h, c, 0, 8) == first);
    }
    // A save and load in mid render (to another address) changes nothing.
    {
        OpHarness whole(c.op);
        configure_and_create(whole, c);
        const std::vector<float> expected = render(whole, c, 0, 12);

        OpHarness h(c.op);
        configure_and_create(h, c);
        std::vector<float> got = render(h, c, 0, 5);
        const std::vector<uint8_t> saved = h.save_state();
        render(h, c, 100, 7); // wander off
        h.load_state(saved);
        const std::vector<float> rest = render(h, c, 5, 7);
        got.insert(got.end(), rest.begin(), rest.end());
        CHECK(got == expected);
    }
}

// ---- biquad ------------------------------------------------------------------------
struct Reference {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double a0 = 1, a1 = 0, a2 = 0, b1 = 0, b2 = 0;

    void design(int type, double hz, double bandwidth)
    {
        const double omega = 2.0 * kPiD * hz / 48000.0;
        const double sn = sin(omega), cs = cos(omega);
        const double al = sn * sinh(0.5 * log(2.0) * bandwidth * omega / sn);
        const double d0 = 1 + al;
        if (type == 0) a0 = (1 - cs) / 2, a1 = 1 - cs, a2 = (1 - cs) / 2;
        else a0 = (1 + cs) / 2, a1 = -(1 + cs), a2 = (1 + cs) / 2;
        a0 /= d0, a1 /= d0, a2 /= d0, b1 = -2 * cs / d0, b2 = (1 - al) / d0;
    }
    double tick(double x)
    {
        const double y = a0 * x + a1 * x1 + a2 * x2 - b1 * y1 - b2 * y2;
        x2 = x1, x1 = x, y2 = y1, y1 = y;
        return y;
    }
};

void test_biquad()
{
    OpHarness h("ages.filter.biquad");
    CHECK(h.create());
    Reference ref;
    const double bandwidth = 1.89997;
    // Default cutoff 20000 Hz (under the 0.45 fs clamp), low pass.
    ref.design(0, 20000.0, bandwidth);
    for (int b = 0; b < 12; ++b) {
        if (b == 3) {
            h.set_float("Cutoff Frequency", 1000.0f);
            ref.design(0, 1000.0, bandwidth);
        }
        if (b == 6) {
            h.set_enum("Type", 1); // high pass; the history carries over
            ref.design(1, 1000.0, bandwidth);
        }
        if (b == 9) {
            h.set_float("Cutoff Frequency", 1.0e9f); // clamped to fs/2, then to 0.45 fs
            ref.design(1, 21600.0, bandwidth);
        }
        feed(h, "In", (uint64_t)b);
        h.run();
        for (int i = 0; i < kBlock; ++i) {
            const double want = ref.tick(signal_at(b * kBlock + i));
            CHECK(fabs((double)h.audio_out("Out")[i] - want) < 2.0e-4);
        }
    }

    check_common({"ages.filter.biquad", {"In"}, {"Out"}, [](OpHarness& o) {
                      o.set_float("Cutoff Frequency", 700.0f);
                      o.set_enum("Type", 4);
                      o.set_float("Gain", 9.0f);
                  }});
}

// ---- delay -------------------------------------------------------------------------
// 6.25 ms at 48 kHz is exactly 300 samples in 5.9's float arithmetic
// (milliseconds * rate * 0.001f); most delays leave a small fraction, which the
// line reads by linear interpolation.
constexpr double kDelaySeconds = 0.00625;
constexpr int kDelaySamples = 300;

std::vector<float> delay_impulse(OpHarness& h, int blocks)
{
    std::vector<float> all;
    for (int b = 0; b < blocks; ++b) {
        silence(h, "In");
        if (b == 0) h.audio_in("In")[0] = 1.0f;
        h.run();
        append(all, h.audio_out("Out"));
    }
    return all;
}

void test_delay()
{
    // Dry 0, wet 1 (the defaults): the impulse comes out 300 samples later.
    {
        OpHarness h("ages.delay.delay");
        h.set_time("Delay Time", kDelaySeconds);
        CHECK(h.create());
        const std::vector<float> out = delay_impulse(h, 3);
        for (int n = 0; n < (int)out.size(); ++n) CHECK(out[n] == (n == kDelaySamples ? 1.0f : 0.0f));
    }
    // Feedback goes through the previous output sample: echoes every 301 samples.
    {
        OpHarness h("ages.delay.delay");
        h.set_time("Delay Time", kDelaySeconds);
        h.set_float("Feedback", 0.5f);
        h.set_float("Dry Level", 1.0f);
        h.set_float("Wet Level", 0.5f);
        CHECK(h.create());
        const std::vector<float> out = delay_impulse(h, 3);
        CHECK(out[0] == 1.0f);
        // d[n] = x[n] + 0.5 out[n-1]; out[n] = 0.5 d[n-300] + x[n]. So the dry
        // sample feeds back too (0.5 into d[1]), as in 5.9.
        CHECK(out[300] == 0.5f);
        CHECK(out[301] == 0.25f);
        CHECK(out[300 + 301] == 0.125f);
        CHECK(out[301 + 301] == 0.0625f);
        CHECK(out[300 + 2 * 301] == 0.03125f);
        CHECK(out[1] == 0.0f && out[299] == 0.0f && out[302] == 0.0f);
    }
    // The default is one second, which is 48000.0039 samples in float: the
    // impulse splits between 48000 and 48001.
    {
        OpHarness h("ages.delay.delay");
        CHECK(h.create());
        const std::vector<float> out = delay_impulse(h, 101);
        volatile float msec = 1000.0f;
        const float samples = msec * 48000.0f * 0.001f;
        const float fraction = samples - 48000.0f;
        CHECK(fraction > 0.0f && fraction < 0.01f);
        CHECK(out[48000] == 1.0f - fraction);
        CHECK(out[48001] == fraction);
        for (int n = 0; n < (int)out.size(); ++n)
            if (n != 48000 && n != 48001) CHECK(out[n] == 0.0f);
    }
    // Delay Time is clamped to Max Delay Time.
    {
        OpHarness h("ages.delay.delay");
        h.set_time("Max Delay Time", kDelaySeconds);
        h.set_time("Delay Time", 3.0);
        CHECK(h.create());
        const std::vector<float> out = delay_impulse(h, 3);
        // Clamped to 6.25 ms = 300 samples.
        for (int n = 0; n < (int)out.size(); ++n) CHECK(out[n] == (n == kDelaySamples ? 1.0f : 0.0f));
    }
    // The Reset trigger empties the line.
    {
        OpHarness h("ages.delay.delay");
        h.set_time("Delay Time", kDelaySeconds);
        CHECK(h.create());
        h.trigger("Reset", 100);
        CHECK(all_zero(delay_impulse(h, 4)));
    }
    // The audio-rate delay time gives the same result for a constant time.
    {
        OpHarness h("ages.delay.delay.audio_time");
        CHECK(h.create());
        for (int i = 0; i < kBlock; ++i) h.audio_in("Delay Time")[i] = (float)kDelaySeconds;
        const std::vector<float> out = delay_impulse(h, 3);
        for (int n = 0; n < (int)out.size(); ++n) CHECK(out[n] == (n == kDelaySamples ? 1.0f : 0.0f));
    }

    check_common({"ages.delay.delay", {"In"}, {"Out"}, [](OpHarness& o) {
                      o.set_time("Delay Time", kDelaySeconds);
                      o.set_time("Max Delay Time", 0.5);
                      o.set_float("Feedback", 0.4f);
                      o.set_float("Dry Level", 0.3f);
                  }});
    OpHarness silent("ages.delay.delay.audio_time");
    CHECK(silent.create());
    for (int b = 0; b < 4; ++b) {
        silent.run();
        for (int i = 0; i < kBlock; ++i) CHECK(silent.audio_out("Out")[i] == 0.0f);
    }
}

// ---- plate reverb ------------------------------------------------------------------
alignas(64) unsigned char g_reverb_memory[4 << 20];

void test_plate()
{
    // The node's wiring around the reverb, repeated here: (L + R) * wet / 2 (faded
    // when Wet Level changes) into the mono reverb, plus dry * input per side.
    Carver carver{g_reverb_memory, 0, sizeof g_reverb_memory};
    dsp::LateReflectionsFastSettings settings = dsp::LateReflectionsFastSettings::defaults();
    dsp::LateReflectionsFast reverb;
    reverb.init(carver, 48000.0f, 512, settings);
    CHECK(carver.ok());

    OpHarness h("ages.reverb.plate");
    CHECK(h.create());
    std::vector<float> left_reverb, right_reverb;
    for (int b = 0; b < 12; ++b) {
        float wet = 1.0f, dry = 1.0f;
        if (b >= 6) {
            wet = 0.5f, dry = 0.25f;
            h.set_float("Wet Level", wet);
            h.set_float("Dry Level", dry);
        }
        if (b == 8) {
            h.set_float("Decay", 0.2f);
            settings.decay = 0.2f;
            reverb.set_settings(settings);
        }
        float* in_left = h.audio_in("In Left");
        float* in_right = h.audio_in("In Right");
        float mono[kBlock];
        for (int i = 0; i < kBlock; ++i) {
            in_left[i] = b == 0 && i == 0 ? 1.0f : 0.0f;
            in_right[i] = b == 7 ? signal_at(i) : 0.0f;
            float gain = 0.5f * wet;
            if (b == 6) gain = 0.5f + (0.25f - 0.5f) * (float)i / (float)kBlock;
            mono[i] = (in_left[i] + in_right[i]) * gain;
        }
        h.run();
        float left[kBlock], right[kBlock];
        reverb.process_audio(g_reverb_memory, mono, kBlock, 1, left, right);
        for (int i = 0; i < kBlock; ++i) {
            CHECK(fabs(h.audio_out("Out Left")[i] - (left[i] + dry * in_left[i])) < 1.0e-6f);
            CHECK(fabs(h.audio_out("Out Right")[i] - (right[i] + dry * in_right[i])) < 1.0e-6f);
        }
        append(left_reverb, left);
        append(right_reverb, right);
    }
    // By hand: the shortest ways to the outputs are the first delay of the other
    // plate, 266 and 353 samples of the 29761 Hz presets, plus the one sample the
    // modulated all-pass takes to open from zero feedback.
    const int first_left = (int)(48000.0f / 29761.0f * 266.0f) + 1;
    const int first_right = (int)(48000.0f / 29761.0f * 353.0f) + 1;
    CHECK(first_left == 430 && first_right == 570);
    for (int n = 0; n < first_left; ++n) CHECK(left_reverb[(size_t)n] == 0.0f);
    for (int n = 0; n < first_right; ++n) CHECK(right_reverb[(size_t)n] == 0.0f);
    CHECK(left_reverb[(size_t)first_left] != 0.0f);
    CHECK(right_reverb[(size_t)first_right] != 0.0f);

    // Bypass copies the inputs through, and flushes the tail.
    h.set_bool("Bypass", true);
    feed(h, "In Left", 0);
    feed(h, "In Right", 1);
    h.run();
    CHECK(memcmp(h.audio_out("Out Left"), h.audio_in("In Left"), sizeof(float) * kBlock) == 0);
    CHECK(memcmp(h.audio_out("Out Right"), h.audio_in("In Right"), sizeof(float) * kBlock) == 0);
    h.set_bool("Bypass", false);
    silence(h, "In Left");
    silence(h, "In Right");
    for (int b = 0; b < 20; ++b) {
        h.run();
        for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out Left")[i] == 0.0f && h.audio_out("Out Right")[i] == 0.0f);
    }

    check_common({"ages.reverb.plate", {"In Left", "In Right"}, {"Out Left", "Out Right"}, [](OpHarness& o) {
                      o.set_float("Delay (ms)", 12.0f);
                      o.set_float("Density", 0.7f);
                      o.set_float("Wet Level", 0.8f);
                  }});
}

// What state_save leaves out of the plate really is not needed: with those bytes
// ruined after every block the output does not change.
void test_plate_state_holes()
{
    // Delay (ms) unbound, bound at 0 and lengthened later, bound and shortened.
    const float delays[3][2] = {{-1.0f, -1.0f}, {0.0f, 400.0f}, {250.0f, 20.0f}};
    for (const float* delay : delays) {
        OpHarness plain("ages.reverb.plate"), scrubbed("ages.reverb.plate");
        for (OpHarness* h : {&plain, &scrubbed}) {
            if (delay[0] >= 0.0f) {
                h->connect("Delay (ms)");
                h->set_float("Delay (ms)", delay[0]);
            }
            CHECK(h->create());
        }
        uint64_t dropped = 0;
        for (int b = 0; b < 300; ++b) {
            for (OpHarness* h : {&plain, &scrubbed}) {
                if (b == 150 && delay[0] >= 0.0f) h->set_float("Delay (ms)", delay[1]);
                if (b == 100 || b == 103) h->set_bool("Bypass", b == 100);
                feed(*h, "In Left", (uint64_t)b);
                feed(*h, "In Right", (uint64_t)b + 3);
                h->run();
            }
            for (const char* out : {"Out Left", "Out Right"})
                CHECK(memcmp(plain.audio_out(out), scrubbed.audio_out(out), sizeof(float) * kBlock) == 0);
            dropped = scrubbed.scrub_state_holes();
        }
        // The two-second pre-delay line (384 kB) goes only when it cannot be heard.
        if (delay[0] < 0.0f) CHECK(dropped > 400000);
        else CHECK(dropped > 20000 && dropped < 100000);
    }
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_biquad();
    test_delay();
    test_plate();
    test_plate_state_holes();
    printf("AGES-PASS ops fx m1\n");
    return 0;
}
