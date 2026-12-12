// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DSP batch B3: dynamics, envelope following, band splitting, the dynamic filter,
// bit crushing, wave shaping, flanging, grains and pitch shifting, against hand-worked values
// and double-precision versions of the same formulae.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "epic/dsp/bit_crusher.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/dynamic_state_variable_filter.hpp"
#include "epic/dsp/dynamics_processor.hpp"
#include "epic/dsp/envelope_follower.hpp"
#include "epic/dsp/flanger.hpp"
#include "epic/dsp/grain_delay.hpp"
#include "epic/dsp/linkwitz_riley_band_splitter.hpp"
#include "epic/dsp/tap_delay_pitch_shifter.hpp"
#include "epic/dsp/wave_shaper.hpp"
#include "tests/test_support.hpp"

using namespace ages::ag;
using namespace ages::ag::dsp;

namespace {

constexpr double kPiD = 3.141592653589793;
constexpr float kRate = 48000.0f;
constexpr int kLength = 1 << 15;

float g_in[kLength];
float g_out[kLength];
float g_other[kLength];
float g_env[kLength];

alignas(64) unsigned char g_arena[4 * 1024 * 1024];

bool near(double got, double want, double tolerance)
{
    if (fabs(got - want) <= tolerance) return true;
    fprintf(stderr, "got %.9g, want %.9g (tolerance %g)\n", got, want, tolerance);
    return false;
}

// Zeroes the arena, places a T at its start and returns a carver for the rest.
template <typename T>
T& place(Carver& carver)
{
    memset(g_arena, 0, sizeof g_arena);
    carver = Carver{g_arena, sizeof(T), sizeof g_arena};
    return *reinterpret_cast<T*>(g_arena);
}

void sine(float* out, int num, double hz, double amplitude)
{
    for (int n = 0; n < num; ++n) out[n] = (float)(amplitude * sin(2.0 * kPiD * hz * n / kRate));
}

double peak_of(const float* x, int from, int to)
{
    double peak = 0.0;
    for (int n = from; n < to; ++n) peak = fmax(peak, fabs((double)x[n]));
    return peak;
}

// The magnitude response at `hz` of the impulse response `h`.
double gain_at(const float* h, int num, double hz)
{
    double re = 0.0;
    double im = 0.0;
    for (int n = 0; n < num; ++n) {
        re += h[n] * cos(2.0 * kPiD * hz * n / kRate);
        im += h[n] * sin(2.0 * kPiD * hz * n / kRate);
    }
    return sqrt(re * re + im * im);
}

double coefficient(double msec, double time_constant)
{
    return msec > 0.0 ? exp(-1000.0 * time_constant / (msec * (double)kRate)) : 0.0;
}

void test_envelope_follower()
{
    sine(g_in, 4800, 440.0, 0.8);

    EnvelopeFollowerParams params;
    params.attack_msec = 2.0f;
    params.release_msec = 30.0f;
    EnvelopeFollower follower;
    const double attack = coefficient(2.0, 1.00239343);
    const double release = coefficient(30.0, 1.00239343);
    const double window = exp(-1000.0 / (kRate * 5.0));

    for (int mode = 0; mode < 3; ++mode) {
        params.mode = (PeakMode)mode;
        follower.init(params);
        follower.process_audio(g_in, 4800, g_out);
        double mean_square = 0.0;
        double value = 0.0;
        for (int n = 0; n < 4800; ++n) {
            const double x = g_in[n];
            double level = fabs(x);
            if (params.mode != PeakMode::Peak) {
                mean_square = (1.0 - window) * x * x + window * mean_square;
                level = params.mode == PeakMode::MeanSquared ? mean_square : sqrt(mean_square);
            }
            value = (value <= level ? attack : release) * (value - level) + level;
            CHECK(near(g_out[n], value, 2e-5));
        }

        // The sample-by-sample follower agrees with the block one.
        InlineEnvelopeFollower one;
        one.init(kRate, 2.0f, 30.0f, params.mode, true);
        one.process_buffer(g_in, 4800, g_other);
        for (int n = 0; n < 4800; ++n) CHECK(near(g_other[n], g_out[n], 2e-5));
    }

    // True peak of a unit impulse: the largest of the four phases at each lag.
    params.mode = PeakMode::TruePeak;
    params.attack_msec = 0.0f;
    params.release_msec = 0.0f;
    follower.init(params);
    memset(g_in, 0, sizeof(float) * 64);
    g_in[0] = 1.0f;
    follower.process_audio(g_in, 64, g_out);
    CHECK(g_out[0] == 1.0f);
    CHECK(g_out[4] == 0.2003173828125f);
    CHECK(g_out[5] == 0.9721679687500f);
    CHECK(g_out[6] == 0.9721679687500f);
    CHECK(g_out[12] == 0.0f);

    // Interleaved channels are independent and the input may be the output.
    params.num_channels = 2;
    params.mode = PeakMode::Peak;
    follower.init(params);
    for (int n = 0; n < 64; ++n) {
        g_in[2 * n] = 0.5f;
        g_in[2 * n + 1] = -0.25f;
    }
    follower.process_audio(g_in, 64, g_in);
    CHECK(g_in[126] == 0.5f && g_in[127] == 0.25f);
}

struct Rig {
    DynamicsProcessor processor;
};

DynamicsProcessor& new_processor(int channels)
{
    Carver carver{};
    Rig& rig = place<Rig>(carver);
    rig.processor.init(carver, kRate, channels);
    CHECK(carver.ok());
    return rig.processor;
}

// The gain, in linear terms, that a settled detector at `level` gives.
double settled_gain(double level, double threshold, double slope, bool upwards)
{
    const double db = 20.0 * log10(level);
    double gain = slope * (threshold - db);
    if (upwards) gain = fmin(fmax(gain, 0.0), 36.0);
    else if (gain > 0.0) gain = 0.0;
    return pow(10.0, gain / 20.0);
}

void check_settled(DynamicsMode mode, float ratio, float level, double slope)
{
    DynamicsProcessor& p = new_processor(1);
    p.set_processing_mode(mode);
    p.set_ratio(ratio);
    p.set_threshold(-6.0f);
    p.set_knee_bandwidth(0.0f);
    p.set_attack_time(1.0f);
    p.set_release_time(1.0f);
    for (int n = 0; n < 9600; ++n) g_in[n] = level;
    p.process_audio(g_arena, g_in, 9600, g_out);
    const double want = (double)level * settled_gain(level, -6.0, slope, mode == DynamicsMode::UpwardsCompressor);
    CHECK(near(g_out[9599], want, 1e-4));
}

void test_dynamics()
{
    check_settled(DynamicsMode::Compressor, 4.0f, 1.0f, 0.75);
    check_settled(DynamicsMode::Limiter, 4.0f, 1.0f, 1.0);
    check_settled(DynamicsMode::Expander, 2.0f, 0.25f, -0.5);
    check_settled(DynamicsMode::Gate, 1.0f, 0.25f, -1.0);
    check_settled(DynamicsMode::UpwardsCompressor, 4.0f, 0.1f, 0.75);

    // Below the threshold the signal comes out unchanged, 10 ms late.
    {
        DynamicsProcessor& p = new_processor(1);
        p.set_threshold(0.0f);
        p.set_ratio(4.0f);
        p.set_knee_bandwidth(0.0f);
        sine(g_in, 4800, 300.0, 0.5);
        p.process_audio(g_arena, g_in, 4800, g_out);
        for (int n = 0; n < 480; ++n) CHECK(g_out[n] == 0.0f);
        for (int n = 480; n < 4800; ++n) CHECK(near(g_out[n], g_in[n - 480], 1e-7));
    }

    // A soft knee and a moving level against a double-precision version.
    {
        DynamicsProcessor& p = new_processor(1);
        p.set_ratio(3.0f);
        p.set_threshold(-18.0f);
        p.set_knee_bandwidth(12.0f);
        p.set_attack_time(5.0f);
        p.set_release_time(50.0f);
        p.set_lookahead_msec(2.0f);
        p.set_input_gain(3.0f);
        p.set_output_gain(-2.0f);
        for (int n = 0; n < kLength; ++n)
            g_in[n] = (float)((0.05 + 0.9 * (n % 9000) / 9000.0) * sin(2.0 * kPiD * 220.0 * n / kRate));
        p.process_audio(g_arena, g_in, kLength, g_out, nullptr, g_env);

        const double attack = coefficient(5.0, 1.00239343);
        const double release = coefficient(50.0, 1.00239343);
        const double input_gain = pow(10.0, 3.0 / 20.0);
        const double output_gain = pow(10.0, -2.0 / 20.0);
        const double slope = 1.0 - 1.0 / 3.0;
        double value = 0.0;
        for (int n = 0; n < kLength; ++n) {
            const double level = fabs((double)g_in[n] * input_gain);
            value = (value <= level ? attack : release) * (value - level) + level;
            const double db = 20.0 * log10(fmax(value, pow(10.0, -96.0 / 20.0)));
            double s = slope;
            if (db > -24.0 && db < -12.0) s = (db - (-24.0)) / 12.0 * slope;
            double gain = s * (-18.0 - db);
            gain = gain > -1e-8 ? 1.0 : pow(10.0, gain / 20.0);
            CHECK(near(g_env[n], gain, 1e-4));
            const double delayed = n >= 96 ? (double)g_in[n - 96] : 0.0;
            CHECK(near(g_out[n], delayed * gain * output_gain * input_gain, 1e-4));
        }
    }

    // Stereo with peak linking: the louder channel sets both gains. The planar
    // and interleaved forms agree, and the interleaved one works in place.
    {
        DynamicsProcessor& p = new_processor(2);
        p.set_ratio(4.0f);
        p.set_knee_bandwidth(0.0f);
        p.set_channel_link_mode(DynamicsLinkMode::Peak);
        for (int n = 0; n < 9600; ++n) {
            g_in[2 * n] = 1.0f;
            g_in[2 * n + 1] = 0.1f;
        }
        p.process_audio(g_arena, g_in, 19200, g_in);
        const double gain = settled_gain(1.0, -6.0, 0.75, false);
        CHECK(near(g_in[19198], gain, 1e-4));
        CHECK(near(g_in[19199], 0.1 * gain, 1e-4));
    }

    // An external key drives the gain, not the signal.
    {
        DynamicsProcessor& p = new_processor(1);
        p.set_ratio(4.0f);
        p.set_knee_bandwidth(0.0f);
        for (int n = 0; n < 9600; ++n) {
            g_in[n] = 0.1f;
            g_other[n] = 1.0f;
        }
        p.process_audio(g_arena, g_in, 9600, g_out, g_other);
        CHECK(near(g_out[9599], 0.1 * settled_gain(1.0, -6.0, 0.75, false), 1e-4));
    }
}

// A cascade of `order` identical biquads, as the splitter builds them.
void cascade(BiquadFilterType type, float hz, int order, float* inout, int num)
{
    static BiquadFilter filter;
    const float q = convert_to_linear((3.f * (float)order - 6.f) / (float)order);
    for (int i = 0; i < order; ++i) {
        filter.init(kRate, 1, type, hz, get_bandwidth_from_q(q), 0.f);
        for (int n = 0; n < num; ++n) filter.process_audio_frame(inout + n, inout + n);
    }
}

void test_band_splitter()
{
    const float crossovers[3] = {300.0f, 1500.0f, 6000.0f};
    static LinkwitzRileyBandSplitter splitter;
    static float bands[4][4096];
    float* out[4] = {bands[0], bands[1], bands[2], bands[3]};

    // Two bands add back up to an all-pass: unit gain at every frequency, read
    // from the impulse response.
    static float low[kLength];
    static float sum[kLength];
    splitter.init(1, kRate, FilterOrder::FourPole, true, crossovers, 2);
    for (int at = 0; at < kLength; at += 4096) {
        for (int n = 0; n < 4096; ++n) g_in[n] = at + n == 0 ? 1.0f : 0.0f;
        splitter.process_audio(g_in, out, 4096);
        for (int n = 0; n < 4096; ++n) {
            low[at + n] = bands[0][n];
            sum[at + n] = bands[0][n] + bands[1][n];
        }
    }
    const double probes[6] = {60.0, 300.0, 900.0, 1500.0, 4000.0, 12000.0};
    for (double hz : probes) {
        CHECK(near(gain_at(sum, kLength, hz), 1.0, 1e-3));
        // The low band passes bass and holds back treble.
        if (hz == 60.0) CHECK(gain_at(low, kLength, hz) > 0.99);
        if (hz == 12000.0) CHECK(gain_at(low, kLength, hz) < 0.01);
    }

    // Four bands, each against the same filters composed by hand. Odd orders
    // invert bands 1 and 3.
    for (int order = 1; order <= 4; ++order) {
        const BiquadFilterType low = BiquadFilterType::ButterworthLowPass;
        const BiquadFilterType high = BiquadFilterType::ButterworthHighPass;
        const BiquadFilterType all = BiquadFilterType::AllPass;
        splitter.init(1, kRate, (FilterOrder)order, true, crossovers, 4);
        for (int n = 0; n < 4096; ++n) g_in[n] = n == 0 ? 1.0f : 0.0f;
        splitter.process_audio(g_in, out, 4096);
        for (int band = 0; band < 4; ++band) {
            memcpy(g_other, g_in, sizeof(float) * 4096);
            for (int i = 0; i < band; ++i) cascade(high, crossovers[i], order, g_other, 4096);
            if (band < 3) cascade(low, crossovers[band], order, g_other, 4096);
            // The crossovers above this band's own, as all-passes.
            for (int i = band + 1; i < 3; ++i) cascade(all, crossovers[i], order, g_other, 4096);
            const float sign = (order & 1) && (band & 1) ? -1.0f : 1.0f;
            for (int n = 0; n < 4096; ++n) CHECK(near(bands[band][n], sign * g_other[n], 1e-5));
        }
    }
}

void test_dynamic_filter()
{
    static DynamicStateVariableFilter filter;

    // With no dynamic range a bell is a plain peaking filter: `gain` decibels at
    // the centre. This also exercises the initial 1000 Hz.
    filter.init(kRate, 1);
    filter.set_gain(12.0f);
    filter.set_frequency(1000.0f);
    sine(g_in, kLength, 1000.0, 0.1);
    filter.process_audio(g_in, g_out, nullptr, kLength);
    CHECK(near(peak_of(g_out, kLength / 2, kLength), 0.1 * pow(10.0, 12.0 / 20.0), 2e-3));

    // Compression against a double-precision version of the same recursion.
    filter.init(kRate, 1);
    filter.set_frequency(800.0f);
    filter.set_q(2.0f);
    filter.set_ratio(4.0f);
    filter.set_dynamic_range(-60.0f);
    filter.set_threshold(-30.0f);
    filter.set_knee(6.0f);
    filter.set_gain(0.0f);
    filter.set_attack_time(5.0f);
    filter.set_release_time(50.0f);
    filter.set_env_mode(PeakMode::Peak);
    sine(g_in, kLength, 700.0, 0.7);
    filter.process_audio(g_in, g_out, nullptr, kLength);

    const double g = tan(kPiD * 800.0 / kRate);
    const double k = 0.5;
    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    const double attack = coefficient(5.0, 1.00239343);
    const double release = coefficient(50.0, 1.00239343);
    double key_z1 = 0.0, key_z2 = 0.0, z1 = 0.0, z2 = 0.0, value = 0.0;
    for (int start = 0; start < kLength; start += 64) {
        for (int n = start; n < start + 64; ++n) {
            const double v3 = g_in[n] - key_z2;
            const double v1 = a1 * key_z1 + a2 * v3;
            const double v2 = key_z2 + a2 * key_z1 + a3 * v3;
            key_z1 = 2.0 * v1 - key_z1;
            key_z2 = 2.0 * v2 - key_z2;
            const double level = fabs(v1);
            value = (value <= level ? attack : release) * (value - level) + level;
        }
        const double db = 20.0 * log10(fmax(value, 1e-8));
        double dynamic = 0.0;
        if (db > -33.0) {
            double slope = 0.75;
            if (db < -27.0) slope = (db - (-33.0)) / 6.0 * 0.75;
            dynamic = fmax(fmin(slope * (-30.0 - db), 0.0), -60.0);
        }
        const double a0 = fmax(pow(10.0, 0.5 * dynamic / 20.0), 1e-4);
        const double ok = k / a0;
        const double o1 = 1.0 / (1.0 + g * (g + ok));
        const double o2 = g * o1;
        const double o3 = g * o2;
        const double m1 = ok * (a0 * a0 - 1.0);
        for (int n = start; n < start + 64; ++n) {
            const double v3 = g_in[n] - z2;
            const double v1 = o1 * z1 + o2 * v3;
            const double v2 = z2 + o2 * z1 + o3 * v3;
            z1 = 2.0 * v1 - z1;
            z2 = 2.0 * v2 - z2;
            CHECK(near(g_out[n], g_in[n] + m1 * v1, 2e-3));
        }
    }
    // It did turn the band down.
    CHECK(peak_of(g_out, kLength / 2, kLength) < 0.4);

    // A silent external key leaves the signal alone.
    filter.reset();
    memset(g_other, 0, sizeof g_other);
    filter.init(kRate, 1);
    filter.set_dynamic_range(-60.0f);
    filter.set_gain(0.0f);
    filter.process_audio(g_in, g_out, g_other, kLength);
    for (int n = 0; n < kLength; ++n) CHECK(near(g_out[n], g_in[n], 1e-6));
}

void test_bit_crusher()
{
    BitCrusher crusher;
    crusher.init(kRate, 1);
    crusher.set_bit_depth_crush(4.0f);
    crusher.set_sample_rate_crush(12000.0f);
    sine(g_in, 4800, 440.0, 0.9);
    crusher.process_audio(g_in, 4800, g_out);
    // The phase starts full: the first sample is taken at once, the next three
    // frames later, then every fourth.
    double held = 0.0;
    for (int n = 0; n < 4800; ++n) {
        if (n == 0 || n % 4 == 3) held = floor(g_in[n] * 16.0 + 0.5) / 16.0;
        CHECK(near(g_out[n], held, 1e-7));
    }
}

// Each curve against its formula; the curves other than the arctangent use the
// ported approximations, so double versions of those.
void test_wave_shaper()
{
    WaveShaper shaper;
    shaper.init();
    shaper.set_amount(3.0f);
    shaper.set_bias(0.1f);
    shaper.set_output_gain_linear(0.7f);
    const int num = 2001;
    for (int n = 0; n < num; ++n) g_in[n] = -1.0f + 0.001f * (float)n;

    const double bias = 0.1f;
    const double gain = 0.7f;
    auto tanh_of = [](double x) { return x < -3.0 ? -1.0 : (x > 3.0 ? 1.0 : x * (27.0 + x * x) / (27.0 + 9.0 * x * x)); };
    for (int type = 0; type < 5; ++type) {
        shaper.set_type((WaveShaperType)type);
        shaper.process_audio(g_in, g_out, num);
        for (int n = 0; n < num; ++n) {
            const double x = (g_in[n] + bias) * 3.0;
            const double sign = x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0);
            double want = 0.0;
            switch ((WaveShaperType)type) {
            case WaveShaperType::Sin: want = fabs(x) > kPiD / 2 ? sign : (double)fast_sin3((float)x); break;
            case WaveShaperType::ATan: want = atan(x) / atan(3.0); break;
            case WaveShaperType::Tanh: want = tanh_of(x) / tanh_of(3.0); break;
            case WaveShaperType::Cubic: want = fabs(x) > 1.0 ? sign * 2.0 / 3.0 : x - x * x * x / 3.0; break;
            case WaveShaperType::HardClip: want = fmin(fmax(x, -1.0), 1.0); break;
            }
            CHECK(near(g_out[n], gain * want, 1e-5));
        }
    }
}

struct FlangerRig {
    Flanger flanger;
};

void test_flanger()
{
    Carver carver{};
    FlangerRig& rig = place<FlangerRig>(carver);
    Flanger& flanger = rig.flanger;
    flanger.init(carver, kRate);
    CHECK(carver.ok());
    flanger.set_center_delay(1.0f);
    flanger.set_modulation_depth(0.0f);
    flanger.set_mix_level(1.0f);
    sine(g_in, 4800, 440.0, 0.5);
    for (int at = 0; at < 4800; at += 480) flanger.process_audio(g_arena, g_in + at, 480, g_out + at);
    for (int n = 48; n < 4800; ++n) CHECK(near(g_out[n], g_in[n - 48], 1e-5));

    // No wet level: the input. In place.
    flanger.set_mix_level(0.0f);
    memcpy(g_out, g_in, sizeof(float) * 480);
    flanger.process_audio(g_arena, g_out, 480, g_out);
    CHECK(memcmp(g_out, g_in, sizeof(float) * 480) == 0);
}

void test_envelopes()
{
    float table[1024];
    generate_grain_envelope(table, 1024, GrainEnvelopeType::Hann);
    CHECK(near(table[0], 0.0, 1e-7) && near(table[1023], 0.0, 1e-6));
    CHECK(near(grain_envelope_value(table, 1024, 0.5f), 1.0, 1e-4));
    generate_grain_envelope(table, 1024, GrainEnvelopeType::Gaussian);
    CHECK(near(table[0], exp(-0.5 * pow(511.5 / (0.15 * 1023.0), 2.0)), 1e-7));
    CHECK(grain_envelope_value(table, 1024, 1.0f) == table[1023]);
    generate_grain_envelope(table, 1024, GrainEnvelopeType::ExponentialDecay);
    CHECK(near(table[0], 1.0, 1e-6) && table[1023] == 0.0f);
}

struct ShifterRig {
    Delay delay;
    TapDelayPitchShifter shifter;
};

void test_pitch_shifter()
{
    Carver carver{};
    ShifterRig& rig = place<ShifterRig>(carver);
    rig.delay.init(carver, kRate, 0.2f);
    rig.shifter.init(kRate, 0.0f, 20.0f);
    CHECK(carver.ok());
    // No shift: one tap is silent, the other sits half the length back.
    sine(g_in, 4800, 440.0, 0.5);
    rig.shifter.process_audio(rig.delay, g_arena, g_in, 4800, g_out);
    for (int n = 481; n < 4800; ++n) CHECK(near(g_out[n], g_in[n - 480], 1e-4));

    // An octave up: a 440 Hz sine comes out with most of its crossings doubled.
    rig.delay.reset(g_arena);
    rig.shifter.init(kRate, 12.0f, 50.0f);
    sine(g_in, kLength, 440.0, 0.5);
    rig.shifter.process_audio(rig.delay, g_arena, g_in, kLength, g_out);
    int crossings = 0;
    for (int n = 4800; n < kLength; ++n)
        if (g_out[n - 1] < 0.0f && g_out[n] >= 0.0f) ++crossings;
    const double hz = crossings * (double)kRate / (kLength - 4800);
    CHECK(near(hz, 880.0, 40.0));
}

struct GrainRig {
    GrainDelay grains;
};

void test_grain_delay()
{
    Carver carver{};
    GrainRig& rig = place<GrainRig>(carver);
    GrainDelay& grains = rig.grains;
    grains.init(carver, kRate, 2.0f);
    CHECK(carver.ok());

    // Without grains there is no output.
    sine(g_in, 4800, 440.0, 0.5);
    grains.synthesize_audio(g_arena, 0, 479, g_in, g_out);
    for (int n = 0; n < 480; ++n) CHECK(g_out[n] == 0.0f);

    // One 20 ms grain: sound for its length, then silence once the 3 ms
    // lookahead has drained.
    grains.spawn_grain(0.0f, 20.0f, 1.0f);
    CHECK(grains.num_active == 1);
    grains.synthesize_audio(g_arena, 480, 2399, g_in, g_out);
    CHECK(grains.num_active == 0 && grains.num_free == 1);
    CHECK(peak_of(g_out, 480, 1440) > 0.1 && peak_of(g_out, 480, 1440) <= 0.6);
    CHECK(peak_of(g_out, 1600, 2400) == 0.0);

    // The limit on grains holds and freed slots are used again.
    grains.set_max_grains(3);
    for (int i = 0; i < 10; ++i) grains.spawn_grain(5.0f, 20.0f, 1.0f);
    CHECK(grains.num_active == 3 && grains.num_grains == 3);
}

} // namespace

int main()
{
    test_envelope_follower();
    test_dynamics();
    test_band_splitter();
    test_dynamic_filter();
    test_bit_crusher();
    test_wave_shaper();
    test_flanger();
    test_envelopes();
    test_pitch_shifter();
    test_grain_delay();
    printf("AGES-PASS dsp b3\n");
    return 0;
}
