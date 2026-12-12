// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The M2 effect ops through OpHarness. Every op: silence in, silence out with
// the default inputs; reset back to the post-init bytes; a save and load in mid
// render. Then one reference per op: values worked out here where the op has its
// own logic, otherwise the op against the DSP classes put together by hand (the
// classes themselves are checked by test_dsp_*).
#include <math.h>
#include <string.h>

#include <functional>
#include <vector>

#include "epic/dsp/bit_crusher.hpp"
#include "epic/dsp/delay.hpp"
#include "epic/dsp/dynamic_state_variable_filter.hpp"
#include "epic/dsp/dynamics_processor.hpp"
#include "epic/dsp/envelope_follower.hpp"
#include "epic/dsp/filter.hpp"
#include "epic/dsp/flanger.hpp"
#include "epic/dsp/grain_delay.hpp"
#include "epic/dsp/linkwitz_riley_band_splitter.hpp"
#include "epic/dsp/tap_delay_pitch_shifter.hpp"
#include "epic/dsp/wave_shaper.hpp"
#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
constexpr float kRate = 48000.0f;

// A repeatable test signal, different for each `voice`.
float signal_at(int n, int voice = 0)
{
    const double v = 1.0 + 0.37 * voice;
    return 0.4f * (float)sin(0.031 * v * n) + 0.3f * (float)sin(0.47 * v * n + 1.0) + (n == 0 ? 0.5f : 0.0f);
}

void feed(OpHarness& h, const char* name, int block, int voice = 0)
{
    float* in = h.audio_in(name);
    for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i, voice);
}

void silence(OpHarness& h, const char* name) { memset(h.audio_in(name), 0, sizeof(float) * kBlock); }

void impulse(OpHarness& h, const char* name, int block)
{
    silence(h, name);
    if (block == 0) h.audio_in(name)[0] = 1.0f;
}

void append(std::vector<float>& to, const float* from) { to.insert(to.end(), from, from + kBlock); }

bool near(float a, float b, float tolerance = 1.0e-6f) { return fabsf(a - b) <= tolerance; }

unsigned char g_memory[8 << 20];

void* reference_memory()
{
    memset(g_memory, 0, sizeof g_memory);
    return g_memory;
}

// ---- the checks every op gets ------------------------------------------------------
struct Case {
    const char* op;
    std::function<void(OpHarness&)> configure; // before create()
    const char* spawn = nullptr;               // a trigger input fired every block
};

std::vector<const char*> audio_names(const OpVertex* v, uint32_t n)
{
    std::vector<const char*> names;
    for (uint32_t i = 0; i < n; ++i)
        if (v[i].type == AGES_AG_TYPE_AUDIO) names.push_back(v[i].name);
    return names;
}

std::vector<float> render(OpHarness& h, const OpDesc& op, int first_block, int blocks, const char* spawn)
{
    const std::vector<const char*> inputs = audio_names(op.inputs, op.input_count);
    const std::vector<const char*> outputs = audio_names(op.outputs, op.output_count);
    std::vector<float> all;
    for (int b = 0; b < blocks; ++b) {
        for (size_t i = 0; i < inputs.size(); ++i) feed(h, inputs[i], first_block + b, (int)i);
        if (spawn) h.trigger(spawn, 0);
        h.run();
        for (const char* name : outputs) append(all, h.audio_out(name));
    }
    return all;
}

void check_common(const Case& c)
{
    const OpDesc* op = catalog_find_name(c.op);
    CHECK(op != nullptr);
    const std::vector<const char*> inputs = audio_names(op->inputs, op->input_count);
    const std::vector<const char*> outputs = audio_names(op->outputs, op->output_count);
    // Defaults: silence in, silence out. (The compressor's Gain Envelope is the
    // gain it applies: 1 when there is nothing to turn down.)
    {
        OpHarness h(c.op);
        CHECK(h.create());
        for (int b = 0; b < 60; ++b) {
            if (c.spawn) h.trigger(c.spawn, 0);
            h.run();
            for (const char* name : outputs)
                for (int i = 0; i < kBlock; ++i)
                    CHECK(h.audio_out(name)[i] == (strcmp(name, "Gain Envelope") == 0 ? 1.0f : 0.0f));
        }
    }
    // Reset returns the whole arena to its post-init bytes.
    {
        OpHarness h(c.op);
        if (c.configure) c.configure(h);
        CHECK(h.create());
        const std::vector<uint8_t> initial = h.save_state();
        const std::vector<float> first = render(h, *op, 0, 8, c.spawn);
        bool sounds = false;
        for (float v : first) sounds = sounds || v != 0.0f;
        CHECK(sounds);
        for (const char* name : inputs) silence(h, name);
        h.reset();
        CHECK(h.save_state() == initial);
        CHECK(render(h, *op, 0, 8, c.spawn) == first);
    }
    // A save and load in mid render (to another address) changes nothing.
    {
        OpHarness whole(c.op);
        if (c.configure) c.configure(whole);
        CHECK(whole.create());
        const std::vector<float> expected = render(whole, *op, 0, 12, c.spawn);

        OpHarness h(c.op);
        if (c.configure) c.configure(h);
        CHECK(h.create());
        std::vector<float> got = render(h, *op, 0, 5, c.spawn);
        const std::vector<uint8_t> saved = h.save_state();
        render(h, *op, 100, 7, c.spawn); // wander off
        h.load_state(saved);
        const std::vector<float> rest = render(h, *op, 5, 7, c.spawn);
        got.insert(got.end(), rest.begin(), rest.end());
        CHECK(got == expected);
    }
}

// ---- filters -----------------------------------------------------------------------
void test_ladder_svf_onepole()
{
    float in[kBlock], a[kBlock], b[kBlock], c[kBlock], d[kBlock];
    {
        OpHarness h("ages.filter.ladder");
        h.set_float("Cutoff Frequency", 900.0f);
        h.set_float("Resonance", 4.0f);
        CHECK(h.create());
        dsp::LadderFilter ref{};
        ref.init(kRate, 1);
        ref.set_q(4.0f);
        ref.set_frequency(900.0f);
        ref.update();
        for (int block = 0; block < 4; ++block) {
            feed(h, "In", block);
            for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
            h.run();
            ref.process_audio(in, kBlock, a);
            for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out")[i] == a[i]);
        }
    }
    {
        OpHarness h("ages.filter.svf");
        h.set_float("Cutoff Frequency", 1200.0f);
        h.set_float("Resonance", 3.0f);
        h.set_float("Band Stop Control", 0.25f);
        CHECK(h.create());
        dsp::StateVariableFilter ref{};
        ref.init(kRate, 1);
        ref.set_q(3.0f);
        ref.set_frequency(1200.0f);
        ref.set_band_stop_control(0.25f);
        ref.update();
        for (int block = 0; block < 4; ++block) {
            feed(h, "In", block);
            for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
            h.run();
            ref.process_audio(in, kBlock, a, b, c, d);
            for (int i = 0; i < kBlock; ++i) {
                CHECK(h.audio_out("Low Pass Filter")[i] == a[i]);
                CHECK(h.audio_out("High Pass Filter")[i] == b[i]);
                CHECK(h.audio_out("Band Pass")[i] == c[i]);
                CHECK(h.audio_out("Band Stop")[i] == d[i]);
            }
        }
    }
    // By behaviour: a constant passes the low pass and not the high pass.
    {
        OpHarness low("ages.filter.onepole_lp");
        OpHarness high("ages.filter.onepole_hp");
        low.set_float("Cutoff Frequency", 500.0f);
        high.set_float("Cutoff Frequency", 500.0f);
        CHECK(low.create() && high.create());
        for (int block = 0; block < 20; ++block) {
            for (int i = 0; i < kBlock; ++i) low.audio_in("In")[i] = high.audio_in("In")[i] = 0.5f;
            low.run();
            high.run();
        }
        CHECK(near(low.audio_out("Out")[kBlock - 1], 0.5f, 1.0e-4f));
        CHECK(near(high.audio_out("Out")[kBlock - 1], 0.0f, 1.0e-4f));
    }
}

template <int kChannels>
void test_band_split(const char* op, const char* const (&in_names)[kChannels],
                     const char* const (&out_names)[2][kChannels])
{
    OpHarness h(op);
    h.set_float("Crossover 0", 800.0f);
    CHECK(h.create());
    static dsp::LinkwitzRileyBandSplitter ref[kChannels];
    const float crossover = 800.0f;
    for (int c = 0; c < kChannels; ++c)
        ref[c].init(1, kRate, dsp::FilterOrder::FourPole, true, &crossover, 2);
    for (int block = 0; block < 4; ++block) {
        for (int c = 0; c < kChannels; ++c) feed(h, in_names[c], block, c);
        h.run();
        for (int c = 0; c < kChannels; ++c) {
            float in[kBlock], low[kBlock], high[kBlock];
            for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i, c);
            float* bands[2] = {low, high};
            ref[c].process_audio(in, bands, kBlock);
            for (int i = 0; i < kBlock; ++i) {
                CHECK(h.audio_out(out_names[0][c])[i] == low[i]);
                CHECK(h.audio_out(out_names[1][c])[i] == high[i]);
            }
        }
    }
}

void test_dynamic_filter()
{
    OpHarness h("ages.filter.dynamic");
    // The test signal has little near 1 kHz, so the threshold is low.
    h.set_float("Threshold dB", -60.0f);
    CHECK(h.create());
    OpHarness keyed("ages.filter.dynamic");
    keyed.set_float("Threshold dB", -60.0f);
    keyed.connect("Sidechain");
    CHECK(keyed.create());
    dsp::DynamicStateVariableFilter ref{};
    ref.init(kRate, 1);
    ref.set_frequency(1000.0f);
    ref.set_q(1.0f);
    ref.set_dynamic_range(-60.0f);
    ref.set_ratio(4.0f);
    ref.set_threshold(-60.0f);
    ref.set_attack_time(10.0f);
    ref.set_release_time(100.0f);
    ref.set_knee(12.0f);
    ref.set_gain(0.0f);
    ref.set_analog(true);
    ref.set_filter_type(dsp::DynamicFilterType::Bell);
    ref.set_env_mode(dsp::PeakMode::MeanSquared);
    bool differs = false;
    for (int block = 0; block < 6; ++block) {
        float in[kBlock], want[kBlock];
        for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
        feed(h, "Audio", block);
        feed(keyed, "Audio", block);
        silence(keyed, "Sidechain");
        h.run();
        keyed.run();
        ref.process_audio(in, want, nullptr, kBlock);
        for (int i = 0; i < kBlock; ++i) {
            CHECK(h.audio_out("Audio")[i] == want[i]);
            differs = differs || keyed.audio_out("Audio")[i] != want[i];
        }
    }
    CHECK(differs); // a connected, silent sidechain keys the filter
}

// ---- dynamics ----------------------------------------------------------------------
void test_compressor()
{
    // Full dry is the input delayed by the 10 ms lookahead: 480 samples.
    {
        OpHarness h("ages.dynamics.compressor");
        h.set_float("Wet/Dry", 0.0f);
        CHECK(h.create());
        for (int block = 0; block < 3; ++block) {
            feed(h, "Audio", block);
            h.run();
            for (int i = 0; i < kBlock; ++i)
                CHECK(h.audio_out("Audio")[i] == (block == 0 ? 0.0f : signal_at((block - 1) * kBlock + i)));
        }
    }
    // A loud tone is turned down; with a silent sidechain connected it is not.
    {
        OpHarness h("ages.dynamics.compressor");
        OpHarness keyed("ages.dynamics.compressor");
        h.set_float("Threshold dB", -20.0f);
        h.set_float("Ratio", 8.0f);
        keyed.set_float("Threshold dB", -20.0f);
        keyed.set_float("Ratio", 8.0f);
        keyed.connect("Sidechain");
        CHECK(h.create() && keyed.create());
        for (int block = 0; block < 30; ++block) {
            for (int i = 0; i < kBlock; ++i) {
                const float tone = 0.8f * (float)sin(0.13 * (block * kBlock + i));
                h.audio_in("Audio")[i] = keyed.audio_in("Audio")[i] = tone;
            }
            silence(keyed, "Sidechain");
            h.run();
            keyed.run();
        }
        for (int i = 0; i < kBlock; ++i) {
            CHECK(h.audio_out("Gain Envelope")[i] < 0.4f);
            CHECK(near(keyed.audio_out("Gain Envelope")[i], 1.0f, 1.0e-5f));
        }
        h.set_bool("Bypass", true);
        feed(h, "Audio", 0);
        h.run();
        CHECK(memcmp(h.audio_out("Audio"), h.audio_in("Audio"), sizeof(float) * kBlock) == 0);
        for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Gain Envelope")[i] == 0.0f);
    }
}

void test_limiter()
{
    OpHarness h("ages.dynamics.limiter");
    h.set_float("Threshold dB", -6.0f);
    CHECK(h.create());
    float peak = 0.0f;
    for (int block = 0; block < 20; ++block) {
        for (int i = 0; i < kBlock; ++i) h.audio_in("Audio")[i] = 0.9f * (float)sin(0.13 * (block * kBlock + i));
        h.run();
        if (block >= 4)
            for (int i = 0; i < kBlock; ++i) peak = fmaxf(peak, fabsf(h.audio_out("Audio")[i]));
    }
    // -6 dB is 0.501.
    CHECK(peak > 0.45f && peak < 0.52f);
}

void test_envelope_follower()
{
    OpHarness h("ages.analysis.envelope_follower");
    CHECK(h.create());
    dsp::EnvelopeFollower ref{};
    dsp::EnvelopeFollowerParams params;
    params.sample_rate = kRate;
    ref.init(params);
    for (int block = 0; block < 6; ++block) {
        float in[kBlock], want[kBlock];
        for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
        feed(h, "In", block);
        h.run();
        ref.process_audio(in, kBlock, want);
        for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Audio Envelope")[i] == want[i]);
        CHECK(h.float_out("Envelope") == ref.envelope[0]);
        CHECK(h.float_out("Envelope") > 0.0f);
    }
    h.set_bool("Enable", false);
    h.run();
    CHECK(h.float_out("Envelope") == 0.0f);
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Audio Envelope")[i] == 0.0f);
}

// ---- delays and diffusion -----------------------------------------------------------
// 6.25 ms at 48 kHz is exactly 300 samples. The stereo node reads each line
// before writing it, so the echoes are 300 apart (the mono delay's are 301).
void test_stereo_delay()
{
    struct Echo {
        int channel, frame;
        float value;
    };
    const auto run_mode = [](int mode, const std::vector<Echo>& expected) {
        OpHarness h("ages.delay.stereo");
        h.set_enum("Delay Mode", mode);
        h.set_time("Delay Time", 0.00625);
        h.set_float("Delay Ratio", 0.0f);
        h.set_float("Feedback", 0.5f);
        CHECK(h.create());
        std::vector<float> out[2];
        for (int block = 0; block < 3; ++block) {
            impulse(h, "In Left", block);
            silence(h, "In Right");
            h.run();
            append(out[0], h.audio_out("Out Left"));
            append(out[1], h.audio_out("Out Right"));
        }
        for (int channel = 0; channel < 2; ++channel)
            for (int n = 0; n < 1000; ++n) {
                float want = 0.0f;
                for (const Echo& e : expected)
                    if (e.channel == channel && e.frame == n) want = e.value;
                CHECK(near(out[channel][(size_t)n], want));
            }
    };
    run_mode(0, {{0, 300, 1.0f}, {0, 600, 0.5f}, {0, 900, 0.25f}});    // Normal: stays left
    run_mode(1, {{1, 300, 1.0f}, {1, 600, 0.5f}, {1, 900, 0.25f}});    // Cross: moves right
    run_mode(2, {{1, 300, 1.0f}, {0, 600, 0.5f}, {1, 900, 0.25f}});    // Ping Pong: alternates

    // Delay Ratio spreads the two times; Reset empties the lines.
    OpHarness h("ages.delay.stereo");
    h.set_enum("Delay Mode", 0);
    h.set_time("Delay Time", 0.005); // 240 samples, +-25 %
    h.set_float("Delay Ratio", 0.25f);
    CHECK(h.create());
    impulse(h, "In Left", 0);
    impulse(h, "In Right", 0);
    h.run();
    CHECK(near(h.audio_out("Out Left")[300], 1.0f, 1.0e-2f));
    CHECK(near(h.audio_out("Out Right")[180], 1.0f, 1.0e-2f));
    impulse(h, "In Left", 0);
    impulse(h, "In Right", 0);
    h.run();
    h.trigger("Reset", 0);
    silence(h, "In Left");
    silence(h, "In Right");
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out Left")[i] == 0.0f && h.audio_out("Out Right")[i] == 0.0f);
}

void test_pitch_shift()
{
    OpHarness h("ages.delay.pitch_shift");
    h.set_float("Pitch Shift", 7.0f);
    CHECK(h.create());
    void* memory = reference_memory();
    Carver carver{static_cast<uint8_t*>(memory), 0, sizeof g_memory};
    dsp::Delay delay{};
    delay.init(carver, kRate, 0.001f * dsp::TapDelayPitchShifter::kMaxDelayLength);
    dsp::TapDelayPitchShifter shifter{};
    shifter.init(kRate, 7.0f, 30.0f);
    for (int block = 0; block < 8; ++block) {
        float in[kBlock], want[kBlock];
        for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
        feed(h, "In", block);
        h.run();
        shifter.process_audio(delay, memory, in, kBlock, want);
        for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out")[i] == want[i]);
    }
}

std::vector<float> grain_render(uint64_t seed, float range)
{
    OpHarness h("ages.delay.grain");
    h.seed = seed;
    h.set_float("Grain Delay", 20.0f);
    h.set_float("Grain Delay Range", range);
    h.set_float("Grain Duration", 30.0f);
    h.set_float("Grain Duration Range", range);
    CHECK(h.create());
    std::vector<float> all;
    for (int block = 0; block < 12; ++block) {
        feed(h, "In Audio", block);
        if (block % 2 == 0) h.trigger("Grain Spawn", 100);
        h.run();
        append(all, h.audio_out("Out Audio"));
    }
    return all;
}

void test_grain_delay()
{
    const std::vector<float> plain = grain_render(1, 0.0f);
    // Without ranges the seed does not matter; with them it does, repeatably.
    CHECK(plain == grain_render(2, 0.0f));
    CHECK(grain_render(1, 10.0f) == grain_render(1, 10.0f));
    CHECK(grain_render(1, 10.0f) != grain_render(2, 10.0f));

    // The 5.9 block loop: segments include their end frame.
    void* memory = reference_memory();
    Carver carver{static_cast<uint8_t*>(memory), 0, sizeof g_memory};
    static dsp::GrainDelay ref;
    ref.init(carver, kRate, 2.0f);
    ref.set_envelope(dsp::GrainEnvelopeType::Gaussian);
    ref.set_base_pitch_shift_ratio(1.0f);
    ref.set_max_grains(16);
    ref.set_feedback_amount(0.0f);
    for (int block = 0; block < 12; ++block) {
        float in[kBlock], want[kBlock] = {};
        for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
        if (block % 2 == 0) {
            ref.synthesize_audio(memory, 0, 100, in, want);
            ref.spawn_grain(20.0f, 30.0f, 1.0f);
            ref.synthesize_audio(memory, 100, kBlock - 1, in, want);
        } else {
            ref.synthesize_audio(memory, 0, kBlock - 1, in, want);
        }
        for (int i = 0; i < kBlock; ++i) CHECK(plain[(size_t)(block * kBlock + i)] == want[i]);
    }
}

void test_diffuser()
{
    // Each all-pass passes -g of an impulse at once, so four give g^4.
    OpHarness h("ages.reverb.diffuser");
    h.set_float("Feedback", 0.5f);
    CHECK(h.create());
    impulse(h, "Input Audio", 0);
    h.run();
    CHECK(near(h.audio_out("Output Audio")[0], 0.0625f));

    // One all-pass: nothing more until its 5.3125 ms (255 samples) have passed.
    OpHarness one("ages.reverb.diffuser");
    one.set_int("Depth", 1);
    one.set_float("Feedback", 0.5f);
    CHECK(one.create());
    impulse(one, "Input Audio", 0);
    one.run();
    const float* out = one.audio_out("Output Audio");
    CHECK(near(fabsf(out[0]), 0.5f));
    for (int i = 1; i < 255; ++i) CHECK(out[i] == 0.0f);
    CHECK(near(fabsf(out[255]), 0.75f)); // 1 - g^2
}

// ---- modulation and distortion -----------------------------------------------------
void test_flanger_and_ring()
{
    {
        OpHarness h("ages.mod.flanger");
        h.set_float("Center Delay", 3.0f);
        h.set_float("Modulation Rate", 2.0f);
        CHECK(h.create());
        void* memory = reference_memory();
        Carver carver{static_cast<uint8_t*>(memory), 0, sizeof g_memory};
        static dsp::Flanger ref;
        ref.init(carver, kRate);
        for (int block = 0; block < 8; ++block) {
            float in[kBlock], want[kBlock];
            for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
            feed(h, "In Audio", block);
            h.run();
            ref.set_modulation_rate(2.0f);
            ref.set_center_delay(3.0f);
            ref.set_modulation_depth(0.5f);
            ref.set_mix_level(0.5f);
            ref.process_audio(memory, in, kBlock, want);
            for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out Audio")[i] == want[i]);
        }
    }
    OpHarness h("ages.mod.ring");
    CHECK(h.create());
    feed(h, "In Carrier", 0, 0);
    feed(h, "In Modulator", 0, 1);
    h.run();
    for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out Audio")[i] == signal_at(i, 0) * signal_at(i, 1));
}

void test_distortion()
{
    {
        OpHarness h("ages.distort.bitcrusher");
        h.set_float("Sample Rate", 11000.0f);
        h.set_float("Bit Depth", 5.0f);
        CHECK(h.create());
        dsp::BitCrusher ref{};
        ref.init(kRate, 1);
        ref.set_sample_rate_crush(11000.0f);
        ref.set_bit_depth_crush(5.0f);
        for (int block = 0; block < 4; ++block) {
            float in[kBlock], want[kBlock];
            for (int i = 0; i < kBlock; ++i) in[i] = signal_at(block * kBlock + i);
            feed(h, "Audio", block);
            h.run();
            ref.process_audio(in, kBlock, want);
            for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Audio")[i] == want[i]);
        }
    }
    for (int type = 0; type <= 4; ++type) {
        OpHarness h("ages.distort.waveshaper");
        h.set_enum("Type", type);
        h.set_float("Amount", 2.5f);
        h.set_float("Bias", 0.1f);
        h.set_float("OutputGain", 0.8f);
        CHECK(h.create());
        dsp::WaveShaper ref{};
        ref.init();
        ref.set_amount(2.5f);
        ref.set_bias(0.1f);
        ref.set_output_gain_linear(0.8f);
        ref.set_type((dsp::WaveShaperType)type);
        float in[kBlock], want[kBlock];
        for (int i = 0; i < kBlock; ++i) in[i] = signal_at(i);
        feed(h, "In", 0);
        h.run();
        ref.process_audio(in, want, kBlock);
        for (int i = 0; i < kBlock; ++i) CHECK(h.audio_out("Out")[i] == want[i]);
    }
}

// Rising and falling zero crossings of one second of output, for a 200 Hz input.
int subharmonic_crossings(int subharmonic, bool octaver)
{
    OpHarness h("ages.fx.subharmonizer");
    h.set_int("Subharmonic", subharmonic);
    h.set_bool("Octaver Mode", octaver);
    h.set_float("Filter Frequency", 40.0f);
    CHECK(h.create());
    int crossings = 0;
    float previous = 0.0f;
    for (int block = 0; block < 200; ++block) {
        float* in = h.audio_in("Audio In");
        for (int i = 0; i < kBlock; ++i)
            in[i] = 0.8f * (float)sin(2.0 * 3.141592653589793 * 200.0 * (block * kBlock + i + 0.5) / 48000.0);
        h.run();
        if (block < 100) continue;
        for (int i = 0; i < kBlock; ++i) {
            const float v = h.audio_out("Audio Out")[i];
            if ((v > 0.0f) != (previous > 0.0f)) ++crossings;
            previous = v;
        }
    }
    return crossings;
}

void test_subharmonizer()
{
    const auto about = [](int got, int want) { return got >= want - 2 && got <= want + 2; };
    CHECK(about(subharmonic_crossings(1, false), 200)); // 200 Hz / 2
    CHECK(about(subharmonic_crossings(2, false), 133)); // 200 Hz / 3
    CHECK(about(subharmonic_crossings(1, true), 200));  // one octave down
    CHECK(about(subharmonic_crossings(2, true), 100));  // two octaves down
}

// ---- spatial -----------------------------------------------------------------------
void test_mid_side()
{
    OpHarness encode("ages.stereo.ms_encode");
    OpHarness decode("ages.stereo.ms_decode");
    CHECK(encode.create() && decode.create());
    feed(encode, "In Left", 0, 0);
    feed(encode, "In Right", 0, 1);
    encode.run();
    memcpy(decode.audio_in("In Mid"), encode.audio_out("Out Mid"), sizeof(float) * kBlock);
    memcpy(decode.audio_in("In Side"), encode.audio_out("Out Side"), sizeof(float) * kBlock);
    decode.run();
    for (int i = 0; i < kBlock; ++i) {
        const float l = signal_at(i, 0), r = signal_at(i, 1);
        CHECK(near(encode.audio_out("Out Mid")[i], l + r));
        CHECK(near(encode.audio_out("Out Side")[i], l - r));
        CHECK(near(decode.audio_out("Out Left")[i], l));
        CHECK(near(decode.audio_out("Out Right")[i], r));
    }
    // Spread 0 removes the side signal. Only the side gain changes here, and it
    // ramps over one block.
    encode.set_float("Spread Amount", 0.0f);
    for (int block = 0; block < 2; ++block) {
        feed(encode, "In Left", 0, 0);
        feed(encode, "In Right", 0, 1);
        encode.run();
    }
    for (int i = 0; i < kBlock; ++i) CHECK(near(encode.audio_out("Out Side")[i], 0.0f));
    // Equal power at spread 0: all of the power in the mid signal.
    encode.set_bool("Equal Power", true);
    for (int block = 0; block < 2; ++block) encode.run();
    for (int i = 0; i < kBlock; ++i)
        CHECK(near(encode.audio_out("Out Mid")[i], 1.41421356f * (signal_at(i, 0) + signal_at(i, 1)), 2.0e-6f));
}

void test_stereo_pan()
{
    OpHarness h("ages.spatial.stereo_pan");
    CHECK(h.create());
    const auto gains = [&h](float left, float right) {
        for (int block = 0; block < 2; ++block) { // the first one ramps
            for (int i = 0; i < kBlock; ++i) h.audio_in("In")[i] = 1.0f;
            h.run();
        }
        for (int i = 0; i < kBlock; ++i) {
            CHECK(near(h.audio_out("Out Left")[i], left));
            CHECK(near(h.audio_out("Out Right")[i], right));
        }
    };
    gains(0.70710677f, 0.70710677f);
    h.set_float("Pan Amount", -1.0f);
    gains(1.0f, 0.0f);
    h.set_float("Pan Amount", 0.5f);
    gains(0.38268343f, 0.92387953f); // cos and sin of 3 pi / 8
    // A law change alone takes effect; the linear law is mirrored, as in 5.9.
    h.set_enum("Panning Law", 1);
    gains(0.75f, 0.25f);
    h.set_float("Pan Amount", 7.0f);
    gains(1.0f, 0.0f);
}

void test_itd_pan()
{
    // From the right, far away: both gains 0.5, and the left ear hears it
    // 0.34 m / 343 m/s = 47.58 samples later.
    OpHarness h("ages.spatial.itd_pan");
    h.set_float("Angle", 0.0f);
    h.set_float("Distance Factor", 1.0f);
    CHECK(h.create());
    impulse(h, "In", 0);
    h.run();
    const float* left = h.audio_out("Out Left");
    const float* right = h.audio_out("Out Right");
    const float delay = 0.34f / 343.0f * 48000.0f;
    const float fraction = delay - 47.0f;
    CHECK(near(left[47], 0.5f * (1.0f - fraction), 1.0e-4f));
    CHECK(near(left[48], 0.5f * fraction, 1.0e-4f));
    CHECK(near(right[0], 0.5f));
    for (int i = 1; i < kBlock; ++i) CHECK(right[i] == 0.0f);

    // Near, then moved to the other side: the gains follow.
    h.set_float("Distance Factor", 0.0f);
    h.set_float("Angle", 180.0f);
    for (int block = 0; block < 3; ++block) {
        for (int i = 0; i < kBlock; ++i) h.audio_in("In")[i] = 1.0f;
        h.run();
    }
    CHECK(near(h.audio_out("Out Left")[kBlock - 1], 1.0f));
    CHECK(near(h.audio_out("Out Right")[kBlock - 1], 0.0f));
}

void test_common()
{
    check_common({"ages.filter.ladder", [](OpHarness& h) { h.set_float("Cutoff Frequency", 900.0f); }});
    check_common({"ages.filter.svf", [](OpHarness& h) { h.set_float("Cutoff Frequency", 900.0f); }});
    check_common({"ages.filter.onepole_lp", [](OpHarness& h) { h.set_float("Cutoff Frequency", 900.0f); }});
    check_common({"ages.filter.onepole_hp", [](OpHarness& h) { h.set_float("Cutoff Frequency", 900.0f); }});
    check_common({"ages.filter.dynamic", [](OpHarness& h) { h.set_float("Threshold dB", -30.0f); }});
    for (const char* op : {"ages.filter.band_split.mono_2", "ages.filter.band_split.mono_3",
                           "ages.filter.band_split.mono_4", "ages.filter.band_split.stereo_2",
                           "ages.filter.band_split.stereo_3", "ages.filter.band_split.stereo_4"})
        check_common({op, nullptr});
    check_common({"ages.delay.stereo", [](OpHarness& h) {
                      h.set_time("Delay Time", 0.006);
                      h.set_float("Feedback", 0.4f);
                      h.set_float("Dry Level", 0.3f);
                  }});
    check_common({"ages.delay.pitch_shift", [](OpHarness& h) { h.set_float("Pitch Shift", -3.0f); }});
    check_common({"ages.delay.grain",
                  [](OpHarness& h) {
                      h.set_float("Grain Delay", 15.0f);
                      h.set_float("Grain Delay Range", 8.0f);
                      h.set_float("Grain Duration", 25.0f);
                      h.set_float("Pitch Shift Range", 5.0f);
                      h.set_float("Feedback Amount", 0.3f);
                  },
                  "Grain Spawn"});
    check_common({"ages.reverb.diffuser", [](OpHarness& h) { h.set_int("Depth", 6); }});
    check_common({"ages.mod.flanger", [](OpHarness& h) { h.set_float("Center Delay", 3.0f); }});
    check_common({"ages.mod.ring", nullptr});
    check_common({"ages.dynamics.compressor", [](OpHarness& h) {
                      h.set_float("Threshold dB", -20.0f);
                      h.set_float("Wet/Dry", 0.7f);
                  }});
    check_common({"ages.dynamics.limiter", [](OpHarness& h) { h.set_float("Threshold dB", -12.0f); }});
    check_common({"ages.analysis.envelope_follower", nullptr});
    check_common({"ages.distort.bitcrusher", nullptr});
    check_common({"ages.distort.waveshaper", [](OpHarness& h) { h.set_enum("Type", 2); }});
    check_common({"ages.fx.subharmonizer", [](OpHarness& h) { h.set_int("Subharmonic", 2); }});
    check_common({"ages.stereo.ms_encode", nullptr});
    check_common({"ages.stereo.ms_decode", nullptr});
    check_common({"ages.spatial.stereo_pan", [](OpHarness& h) { h.set_float("Pan Amount", 0.3f); }});
    check_common({"ages.spatial.itd_pan", [](OpHarness& h) { h.set_float("Angle", 30.0f); }});
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_ladder_svf_onepole();
    {
        static const char* const mono_in[1] = {"In"};
        static const char* const mono_out[2][1] = {{"Band 0 Out"}, {"Band 1 Out"}};
        static const char* const stereo_in[2] = {"In L", "In R"};
        static const char* const stereo_out[2][2] = {{"Band 0 L", "Band 0 R"}, {"Band 1 L", "Band 1 R"}};
        test_band_split<1>("ages.filter.band_split.mono_2", mono_in, mono_out);
        test_band_split<2>("ages.filter.band_split.stereo_2", stereo_in, stereo_out);
    }
    test_dynamic_filter();
    test_compressor();
    test_limiter();
    test_envelope_follower();
    test_stereo_delay();
    test_pitch_shift();
    test_grain_delay();
    test_diffuser();
    test_flanger_and_ring();
    test_distortion();
    test_subharmonizer();
    test_mid_side();
    test_stereo_pan();
    test_itd_pan();
    test_common();
    printf("AGES-PASS ops fx m2\n");
    return 0;
}
