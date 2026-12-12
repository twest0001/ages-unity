// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DSP batch B2: each filter's impulse response, transformed at five frequencies,
// against the transfer function worked out in double precision; the plate
// reverb's energy decay.
#include <math.h>
#include <string.h>

#include <complex>

#include "epic/dsp/buffer_one_pole_lpf.hpp"
#include "epic/dsp/dynamic_delay_apf.hpp"
#include "epic/dsp/filter.hpp"
#include "epic/dsp/interpolated_one_pole.hpp"
#include "epic/dsp/late_reflections_fast.hpp"
#include "epic/dsp/long_delay_apf.hpp"
#include "tests/test_support.hpp"

using namespace ages::ag;
using namespace ages::ag::dsp;

namespace {

using Complex = std::complex<double>;

constexpr double kPiD = 3.141592653589793;
constexpr float kRate = 48000.0f;
constexpr double kFrequencies[5] = {100.0, 500.0, 1000.0, 4000.0, 12000.0};
constexpr int kLength = 1 << 15;

float g_response[kLength];

// z^-1 on the unit circle at `hz`.
Complex delay_at(double hz) { return std::polar(1.0, -2.0 * kPiD * hz / (double)kRate); }

// The impulse response in g_response (made with an impulse of `amplitude`) must
// match `h(z^-1)` at all five frequencies.
template <typename H>
void check_response(const char* what, double amplitude, H h, double tolerance = 1e-3)
{
    for (double hz : kFrequencies) {
        const Complex step = delay_at(hz);
        Complex rotation = 1.0;
        Complex sum = 0.0;
        for (int n = 0; n < kLength; ++n) {
            sum += (double)g_response[n] * rotation;
            rotation *= step;
        }
        const Complex got = sum / amplitude;
        const Complex want = h(step);
        const double scale = std::abs(want) > 1.0 ? std::abs(want) : 1.0;
        if (!(std::abs(got - want) <= tolerance * scale)) {
            fprintf(stderr, "%s at %g Hz: got (%g, %g), want (%g, %g)\n", what, hz, got.real(), got.imag(),
                    want.real(), want.imag());
            CHECK(false);
        }
    }
}

// Runs `process(in, out, n)` on an impulse, in blocks of 64.
template <typename P>
void impulse_response(float amplitude, P process)
{
    float in[64];
    for (int at = 0; at < kLength; at += 64) {
        memset(in, 0, sizeof in);
        if (at == 0) in[0] = amplitude;
        process(in, g_response + at, 64);
    }
}

struct Biquad {
    double a0, a1, a2, b1, b2;
};

Biquad reference_biquad(BiquadFilterType type, double hz, double bandwidth, double gain_db)
{
    const double omega = 2.0 * kPiD * hz / (double)kRate;
    const double sn = sin(omega), cs = cos(omega);
    const double al = sn * sinh(0.5 * log(2.0) * bandwidth * omega / sn);
    const double amp = pow(10.0, gain_db / 40.0);
    const double beta = sn * sqrt(2.0 * amp);
    double n0 = 0, n1 = 0, n2 = 0, d0 = 1 + al, d1 = -2 * cs, d2 = 1 - al;
    switch (type) {
    case BiquadFilterType::Lowpass: n0 = (1 - cs) / 2, n1 = 1 - cs, n2 = n0; break;
    case BiquadFilterType::Highpass: n0 = (1 + cs) / 2, n1 = -(1 + cs), n2 = n0; break;
    case BiquadFilterType::Bandpass: n0 = al, n1 = 0, n2 = -al; break;
    case BiquadFilterType::Notch: n0 = 1, n1 = -2 * cs, n2 = 1; break;
    case BiquadFilterType::AllPass: n0 = 1 - al, n1 = -2 * cs, n2 = 1 + al; break;
    case BiquadFilterType::ParametricEq:
        n0 = 1 + al * amp, n1 = -2 * cs, n2 = 1 - al * amp;
        d0 = 1 + al / amp, d2 = 1 - al / amp;
        break;
    case BiquadFilterType::HighShelf:
        n0 = amp * ((amp + 1) + (amp - 1) * cs + beta);
        n1 = -2 * amp * ((amp - 1) + (amp + 1) * cs);
        n2 = amp * ((amp + 1) + (amp - 1) * cs - beta);
        d0 = (amp + 1) - (amp - 1) * cs + beta;
        d1 = 2 * ((amp - 1) - (amp + 1) * cs);
        d2 = (amp + 1) - (amp - 1) * cs - beta;
        break;
    case BiquadFilterType::LowShelf:
        n0 = amp * ((amp + 1) - (amp - 1) * cs + beta);
        n1 = 2 * amp * ((amp - 1) - (amp + 1) * cs);
        n2 = amp * ((amp + 1) - (amp - 1) * cs - beta);
        d0 = (amp + 1) + (amp - 1) * cs + beta;
        d1 = -2 * ((amp - 1) + (amp + 1) * cs);
        d2 = (amp + 1) + (amp - 1) * cs - beta;
        break;
    case BiquadFilterType::ButterworthLowPass: {
        const double lambda = 1.0 / tan(kPiD * hz / (double)kRate);
        const double scaled = sqrt(2.0) * lambda * (2 * al / sn);
        n0 = 1 / (1 + scaled + lambda * lambda), n1 = 2 * n0, n2 = n0;
        d0 = 1, d1 = n1 * (1 - lambda * lambda), d2 = n0 * (1 - scaled + lambda * lambda);
        break;
    }
    case BiquadFilterType::ButterworthHighPass: {
        const double lambda = tan(kPiD * hz / (double)kRate);
        const double scaled = sqrt(2.0) * lambda * (2 * al / sn);
        n0 = 1 / (1 + scaled + lambda * lambda), n1 = -2 * n0, n2 = n0;
        d0 = 1, d1 = -n1 * (lambda * lambda - 1), d2 = n0 * (1 - scaled + lambda * lambda);
        break;
    }
    }
    return {n0 / d0, n1 / d0, n2 / d0, d1 / d0, d2 / d0};
}

void test_biquad()
{
    for (int type = 0; type <= (int)BiquadFilterType::ButterworthHighPass; ++type) {
        const BiquadFilterType t = (BiquadFilterType)type;
        BiquadFilter filter;
        filter.init(kRate, 1, t, 1500.0f, 1.2f, 6.0f);
        impulse_response(1.0f, [&](const float* in, float* out, int n) { filter.process_audio(in, n, out); });
        const Biquad c = reference_biquad(t, 1500.0, (double)1.2f, 6.0);
        check_response("biquad", 1.0, [&](Complex z) {
            return (c.a0 + c.a1 * z + c.a2 * z * z) / (1.0 + c.b1 * z + c.b2 * z * z);
        });
    }

    // Cutoff is clamped to [5 Hz, 0.45 fs]; reset clears the history; a disabled
    // filter leaves the output alone; two channels are independent.
    BiquadFilter filter;
    filter.init(kRate, 2, BiquadFilterType::Lowpass, 1.0e6f);
    CHECK(filter.frequency == 0.9f * (kRate / 2.0f));
    filter.set_frequency(-3.0f);
    CHECK(filter.frequency == 5.0f);
    filter.set_params(BiquadFilterType::Highpass, 700.0f, 1.0f, 0.0f);
    float in[8] = {1, 0, 0, 0, 0, 0, 0, 0}, out[8], again[8];
    filter.process_audio(in, 8, out);
    CHECK(out[0] != 0.0f && out[1] == 0.0f && out[3] == 0.0f);
    filter.reset();
    filter.process_audio(in, 8, again);
    CHECK(memcmp(out, again, sizeof out) == 0);
    filter.set_enabled(false);
    again[0] = 42.0f;
    filter.process_audio(in, 8, again);
    CHECK(again[0] == 42.0f);
    // A bandwidth so large that sinh overflows silences the filter instead of
    // producing NaN.
    filter.set_enabled(true);
    filter.set_params(BiquadFilterType::Lowpass, 20000.0f, 100.0f, 0.0f);
    filter.reset();
    filter.process_audio(in, 8, out);
    for (float v : out) CHECK(v == 0.0f);
}

// FMath-style fast tangent in double: the one-pole, state-variable and ladder
// filters tune with it.
double fast_tan_reference(double x)
{
    const double shifted = x + 0.5 * kPiD;
    return (x * (1.0 - fabs(x) / kPiD)) / (shifted * (1.0 - fabs(shifted) / kPiD));
}

Complex one_pole_low_pass(double a, Complex z) { return a * (1.0 + z) / (1.0 + (2.0 * a - 1.0) * z); }

void test_one_pole_filter()
{
    const double g = fast_tan_reference(kPiD * 1000.0 / (double)kRate);
    const double a = g / (1.0 + g);
    for (int high = 0; high < 2; ++high) {
        OnePoleFilter filter;
        filter.init(kRate, 1);
        filter.set_filter_type(high ? FilterType::HighPass : FilterType::LowPass);
        filter.set_frequency(1000.0f);
        filter.update();
        impulse_response(1.0f, [&](const float* in, float* out, int n) { filter.process_audio(in, n, out); });
        check_response("one pole", 1.0, [&](Complex z) {
            const Complex low = one_pole_low_pass(a, z);
            return high ? 1.0 - low : low;
        });
    }
}

void test_state_variable()
{
    const double g = fast_tan_reference(kPiD * 1200.0 / (double)kRate);
    const double q = 0.5 + (25.0 - 0.5) * (4.0 - 1.0) / 9.0;
    const double r = 0.5 / q;
    const double band_stop = 0.25;
    for (int type = 0; type < 4; ++type) {
        StateVariableFilter filter;
        filter.init(kRate, 1);
        filter.set_filter_type((FilterType)type);
        filter.set_frequency(1200.0f);
        filter.set_q(4.0f);
        filter.set_band_stop_control((float)band_stop);
        filter.update();
        // Small, so the tanh stage stays linear.
        const float amplitude = 1.0e-3f;
        impulse_response(amplitude, [&](const float* in, float* out, int n) { filter.process_audio(in, n, out); });
        check_response("state variable", (double)amplitude, [&](Complex z) {
            const Complex den = (g * g + 2 * r * g + 1.0) + (2 * g * g - 2.0) * z + (g * g - 2 * r * g + 1.0) * z * z;
            const Complex low = g * g * (1.0 + z) * (1.0 + z) / den;
            const Complex high = (1.0 - z) * (1.0 - z) / den;
            const Complex band = g * (1.0 - z * z) / den;
            switch ((FilterType)type) {
            case FilterType::HighPass: return high;
            case FilterType::BandPass: return band;
            case FilterType::BandStop: return band_stop * high + (1.0 - band_stop) * low;
            default: return low;
            }
        });
    }
}

void test_ladder()
{
    const double g = fast_tan_reference(kPiD * 900.0 / (double)kRate);
    const double ff = g / (1.0 + g);
    const double k = 3.88 * (5.0 - 1.0) / 9.0 + 0.1;
    for (int type = 0; type < 3; ++type) {
        LadderFilter filter;
        filter.init(kRate, 1);
        filter.set_filter_type((FilterType)type);
        filter.set_frequency(900.0f);
        filter.set_q(5.0f);
        filter.update();
        const float amplitude = 1.0e-3f;
        impulse_response(amplitude, [&](const float* in, float* out, int n) { filter.process_audio(in, n, out); });
        check_response("ladder", (double)amplitude, [&](Complex z) {
            // The 5.9 recursion: four one-poles, fed back from their states with
            // weights ff^(3-i) / (1 + ff), and an output that mixes the taps.
            const Complex pole = one_pole_low_pass(ff, z);
            const Complex state = 2.0 * ff * z / (1.0 - (1.0 - 2.0 * ff) * z);
            Complex sigma = 0.0;
            Complex before = 1.0; // pole^i
            for (int i = 0; i < 4; ++i) {
                sigma += pow(ff, 3 - i) / (1.0 + ff) * state * before;
                before *= pole;
            }
            const double alpha = 1.0 / (1.0 + k * pow(ff, 4));
            Complex tap[5];
            tap[0] = alpha / (1.0 + alpha * k * sigma);
            for (int i = 1; i < 5; ++i) tap[i] = tap[i - 1] * pole;
            if ((FilterType)type == FilterType::HighPass) return tap[0] - 4.0 * tap[1] + 6.0 * tap[2] - 4.0 * tap[3] + tap[4];
            if ((FilterType)type == FilterType::BandPass) return 4.0 * tap[2] - 8.0 * tap[3] + 4.0 * tap[4];
            return tap[4];
        });
    }
}

void test_interpolated_one_pole()
{
    const double b1 = exp(-kPiD * 2.0 * 800.0 / (double)kRate);
    InterpolatedLpf low;
    low.init(kRate, 1);
    low.start_frequency_interpolation(800.0f, 64); // the first change jumps
    impulse_response(1.0f, [&](const float* in, float* out, int n) { low.process_audio_buffer(in, out, n); });
    check_response("interpolated low pass", 1.0, [&](Complex z) { return (1.0 - b1) / (1.0 - b1 * z); });

    const double g = fast_tan_reference(kPiD * 800.0 / (double)kRate);
    InterpolatedHpf high;
    high.init(kRate, 1);
    high.start_frequency_interpolation(800.0f, 64);
    impulse_response(1.0f, [&](const float* in, float* out, int n) { high.process_audio_buffer(in, out, n); });
    check_response("interpolated high pass", 1.0,
                   [&](Complex z) { return 1.0 - one_pole_low_pass(g / (1.0 + g), z); });

    // A later change glides over the block and then sits on the target.
    low.start_frequency_interpolation(2000.0f, 64);
    CHECK(fabs(low.b1_curr - b1) < 1e-6);
    float silence[64] = {}, out[64];
    low.process_audio_buffer(silence, out, 32);
    const double target = exp(-kPiD * 2.0 * 2000.0 / (double)kRate);
    CHECK(fabs(low.b1_curr - (b1 + target) / 2.0) < 1e-5);
    low.process_audio_buffer(silence, out, 32);
    low.stop_frequency_interpolation();
    CHECK(fabs(low.b1_curr - target) < 1e-6);
}

void test_buffer_one_pole()
{
    BufferOnePoleLpf filter;
    filter.init(0.0f);
    filter.set_frequency(0.25f);
    const double g = exp(-kPiD * 0.25);
    impulse_response(1.0f, [&](const float* in, float* out, int n) { filter.process_audio(in, out, n); });
    check_response("buffer one pole", 1.0, [&](Complex z) { return (1.0 - g) / (1.0 - g * z); });
}

alignas(64) unsigned char g_arena[4 << 20];

void test_long_delay_apf()
{
    Carver carver{g_arena, 0, sizeof g_arena};
    LongDelayApf apf;
    apf.init(carver, 0.6f, 113);
    CHECK(carver.ok());
    auto run = [&](const float* in, float* out, int n) { apf.process_audio(g_arena, in, out, nullptr, n); };
    impulse_response(1.0f, run);
    auto h = [&](Complex z) {
        const Complex d = std::pow(z, 113);
        return (d - 0.6) / (1.0 - 0.6 * d);
    };
    check_response("long delay all-pass", 1.0, h);
    apf.reset(g_arena);
    impulse_response(1.0f, run);
    check_response("long delay all-pass after reset", 1.0, h);
}

void test_dynamic_delay_apf()
{
    const double delays[2] = {100.0, 100.25};
    for (double delay : delays) {
        Carver carver{g_arena, 0, sizeof g_arena};
        DynamicDelayApf apf;
        apf.init(carver, 0.5f, 64, 256, 32, kRate);
        CHECK(carver.ok());
        float samples[64];
        for (float& v : samples) v = (float)delay;
        auto run = [&](const float* in, float* out, int n) { apf.process_audio(g_arena, in, samples, out, n); };
        const double whole = floor(delay), fraction = delay - whole;
        auto h = [&](Complex z) {
            const Complex d = std::pow(z, whole) * ((1.0 - fraction) + fraction * z);
            return (d - 0.5) / (1.0 - 0.5 * d);
        };
        impulse_response(1.0f, run);
        check_response("dynamic delay all-pass", 1.0, h);
        apf.reset(g_arena);
        impulse_response(1.0f, run);
        check_response("dynamic delay all-pass after reset", 1.0, h);
    }
}

constexpr int kReverbSamples = 48000 * 2;
float g_left[kReverbSamples];
float g_right[kReverbSamples];

// Renders the impulse response of a reverb; returns the bytes it carved.
uint64_t render_reverb(float decay, int channels, float* left, float* right)
{
    LateReflectionsFastSettings settings = LateReflectionsFastSettings::defaults();
    settings.decay = decay;

    Carver measure{nullptr, 0, 0};
    LateReflectionsFast probe;
    probe.init(measure, kRate, 256, settings);
    CHECK(measure.used <= sizeof g_arena);

    memset(g_arena, 0x5a, sizeof g_arena);
    Carver carver{g_arena, 0, measure.used};
    LateReflectionsFast reverb;
    reverb.init(carver, kRate, 256, settings);
    CHECK(carver.ok());
    CHECK(carver.used == measure.used);

    float in[512];
    for (int at = 0; at < kReverbSamples; at += 256) {
        const int n = kReverbSamples - at < 256 ? kReverbSamples - at : 256;
        memset(in, 0, sizeof in);
        if (at == 0)
            for (int c = 0; c < channels; ++c) in[c] = 1.0f;
        reverb.process_audio(g_arena, in, n, channels, left + at, right + at);
    }

    // Flushed, it is silent again.
    reverb.flush_audio(g_arena);
    memset(in, 0, sizeof in);
    float tail_left[256], tail_right[256];
    for (int i = 0; i < 100; ++i) {
        reverb.process_audio(g_arena, in, 256, channels, tail_left, tail_right);
        for (int s = 0; s < 256; ++s) CHECK(tail_left[s] == 0.0f && tail_right[s] == 0.0f);
    }
    return carver.used;
}

double energy(const float* x, int from, int to)
{
    double sum = 0.0;
    for (int i = from; i < to; ++i) {
        CHECK(isfinite(x[i]));
        sum += (double)x[i] * (double)x[i];
    }
    return sum;
}

void test_late_reflections()
{
    render_reverb(0.1f, 1, g_left, g_right);
    const double long_tail = energy(g_left, 48000, 72000);

    render_reverb(0.5f, 1, g_left, g_right);
    // Energy falls from each half second to the next.
    double previous = energy(g_left, 0, 24000);
    CHECK(previous > 0.0);
    for (int w = 1; w < 4; ++w) {
        const double next = energy(g_left, w * 24000, (w + 1) * 24000);
        CHECK(next < previous);
        previous = next;
    }
    CHECK(energy(g_right, 0, 24000) > 0.0);
    CHECK(memcmp(g_left, g_right, sizeof g_left) != 0);
    // More Decay means a shorter tail.
    CHECK(energy(g_left, 48000, 72000) < long_tail);

    // The same signal on two channels sums to the mono response.
    static float left[kReverbSamples], right[kReverbSamples];
    render_reverb(0.5f, 2, left, right);
    CHECK(memcmp(left, g_left, sizeof left) == 0);
    CHECK(memcmp(right, g_right, sizeof right) == 0);
}

} // namespace

int main()
{
    test_biquad();
    test_one_pole_filter();
    test_state_variable();
    test_ladder();
    test_interpolated_one_pole();
    test_buffer_one_pole();
    test_long_delay_apf();
    test_dynamic_delay_apf();
    test_late_reflections();
    printf("AGES-PASS dsp b2\n");
    return 0;
}
