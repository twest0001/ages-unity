// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DSP batch B1 against values worked out independently of the ported code: by hand,
// or with the same formulas in double precision.
#include <math.h>
#include <string.h>

#include "epic/dsp/array_math.hpp"
#include "epic/dsp/channel_map.hpp"
#include "epic/dsp/delay.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/integer_delay.hpp"
#include "epic/dsp/linear_resampler.hpp"
#include "epic/dsp/midi_note_quantizer.hpp"
#include "epic/dsp/noise.hpp"
#include "epic/dsp/perlin_noise.hpp"
#include "epic/dsp/ring_buffer.hpp"
#include "epic/dsp/sine_wave_table_osc.hpp"
#include "epic/dsp/volume_fader.hpp"
#include "tests/test_support.hpp"

using namespace ages::ag;
using namespace ages::ag::dsp;

namespace {

constexpr double kTau = 6.283185307179586;

bool close_to(double got, double want, double tolerance) { return fabs(got - want) <= tolerance; }

// A little arena for the Rel buffers: the "state base" of a DSP object.
struct Arena {
    alignas(64) unsigned char bytes[1 << 16];
    Carver carver{bytes, 0, sizeof bytes};
    Arena() { memset(bytes, 0, sizeof bytes); }
};

void test_helpers()
{
    CHECK(close_to(convert_to_linear(-6.0f), pow(10.0, -0.3), 1e-6));
    CHECK(close_to(convert_to_decibels(0.5f), 20.0 * log10(0.5), 1e-5));
    CHECK(close_to(convert_to_decibels(0.0f), -160.0, 1e-4)); // floor 1e-8
    CHECK(close_to(get_frequency_from_midi(69.0f), 440.0, 1e-4));
    CHECK(close_to(get_frequency_from_midi(57.0f), 220.0, 1e-4));
    CHECK(close_to(get_midi_from_frequency(880.0f), 81.0, 1e-4));
    CHECK(close_to(get_frequency_multiplier(12.0f), 2.0, 1e-6));
    CHECK(close_to(get_semitones(0.5f), -12.0, 1e-5));
    CHECK(get_gain_from_velocity(127.0f) == 1.0f);

    // Q 1/sqrt(2) is 1.8999... octaves: 2 * log2(0.5 * (sqrt(2) + sqrt(6))).
    CHECK(close_to(get_bandwidth_from_q(0.70710678f), 2.0 * log2(0.5 * (sqrt(2.0) + sqrt(6.0))), 1e-5));
    CHECK(close_to(get_q_from_bandwidth(1.0f), sqrt(2.0), 1e-5));

    // Halfway in the domain is the geometric mean of the range.
    CHECK(close_to(get_log_frequency_clamped(0.5f, 0.0f, 1.0f, 20.0f, 20000.0f), sqrt(20.0 * 20000.0), 1e-2));
    CHECK(close_to(get_linear_frequency_clamped(632.45553f, 0.0f, 1.0f, 20.0f, 20000.0f), 0.5, 1e-5));

    float left = 0, right = 0;
    get_stereo_pan(-1.0f, left, right);
    CHECK(close_to(left, 1.0, 1e-6) && close_to(right, 0.0, 1e-6));
    get_stereo_pan(1.0f, left, right);
    CHECK(close_to(left, 0.0, 1e-6) && close_to(right, 1.0, 1e-6));
    get_stereo_pan(0.0f, left, right); // fast_sin(3 pi / 4) = 4 (3/4) (1/4)
    CHECK(close_to(left, 0.75, 1e-6) && close_to(right, 0.75, 1e-6));

    float mid = 0.75f, side = 0.25f;
    encode_mid_side(mid, side);
    CHECK(mid == 1.0f && side == 0.5f);
    decode_mid_side(mid, side);
    CHECK(mid == 0.75f && side == 0.25f);

    CHECK(fast_tanh(4.0f) == 1.0f);
    CHECK(close_to(fast_tanh(1.0f), 28.0 / 36.0, 1e-6));
    CHECK(close_to(fast_sin(kHalfPi), 1.0, 1e-6));

    ExponentialEase ease;
    ease.init(0.0f, 0.5f);
    ease.set_value(1.0f);
    CHECK(ease.next_value() == 0.5f);
    CHECK(ease.next_value() == 0.75f);

    LinearEase line;
    line.init(100.0f);
    line.set_value(2.0f, 1.0f); // the first set after init jumps
    CHECK(line.is_done() && line.peek() == 2.0f);
    line.set_value(6.0f, 0.04f); // 4 ticks: 2, 3, 4, 5, then holds
    CHECK(line.next_value() == 2.0f && line.next_value() == 3.0f);
    CHECK(line.next_value() == 4.0f && line.next_value() == 5.0f);
    CHECK(line.is_done() && line.next_value() == 5.0f);
}

void test_array_math()
{
    float in[11], out[11];
    for (int i = 0; i < 11; ++i) in[i] = 1.0f;
    array_fade(in, 11, 0.0f, 1.0f, out);
    for (int i = 0; i < 11; ++i) CHECK(close_to(out[i], i / 11.0, 1e-6));

    float sum[11] = {0};
    array_mix_in(in, sum, 11, 1.0f, 0.0f);
    for (int i = 0; i < 11; ++i) CHECK(close_to(sum[i], 1.0 - i / 11.0, 1e-6));

    for (int i = 0; i < 11; ++i) in[i] = (float)(i + 1);
    CHECK(array_sum(in, 11) == 66.0f);

    const int16_t pcm[3] = {32767, -32767, 0};
    float mixed[3] = {0.5f, 0.5f, 0.5f};
    array_mix_in(pcm, mixed, 3, 0.5f);
    CHECK(close_to(mixed[0], 1.0, 1e-6) && close_to(mixed[1], 0.0, 1e-6) && mixed[2] == 0.5f);

    float db[5] = {1.0f, 0.1f, 0.0f, 10.0f, 0.5f};
    array_magnitude_to_decibel_in_place(db, 5, -60.0f);
    CHECK(close_to(db[0], 0.0, 1e-5) && close_to(db[1], -20.0, 1e-4) && close_to(db[2], -60.0, 1e-4));
    CHECK(close_to(db[3], 20.0, 1e-4) && close_to(db[4], 20.0 * log10(0.5), 1e-4));

    float left[3] = {1, 2, 3}, right[3] = {4, 5, 6}, inter[6], l2[3], r2[3];
    const float* sources[2] = {left, right};
    array_interleave(sources, inter, 3, 2);
    CHECK(inter[0] == 1 && inter[1] == 4 && inter[4] == 3 && inter[5] == 6);
    float* targets[2] = {l2, r2};
    array_deinterleave(inter, targets, 3, 2);
    CHECK(memcmp(l2, left, sizeof left) == 0 && memcmp(r2, right, sizeof right) == 0);

    const float x[2] = {1.0f, 0.0f}, d[2] = {0.0f, 1.0f};
    float y[2], dn[2];
    array_apf_long_delay_process(x, d, 2, y, dn, 0.5f);
    CHECK(dn[0] == 1.0f && y[0] == -0.5f);
    CHECK(dn[1] == 0.5f && y[1] == 0.75f);
}

void test_ring_buffer()
{
    Arena a;
    RingBuffer ring;
    ring.init(a.carver, 5);
    const float in[7] = {1, 2, 3, 4, 5, 6, 7};
    CHECK(ring.push(a.bytes, in, 7) == 5 && ring.num() == 5 && ring.remainder() == 0);
    float out[5];
    CHECK(ring.pop(a.bytes, out, 3) == 3 && out[2] == 3);
    CHECK(ring.push(a.bytes, in + 5, 2) == 2 && ring.num() == 4);
    CHECK(ring.peek(a.bytes, out, 4) == 4 && out[0] == 4 && out[1] == 5 && out[2] == 6 && out[3] == 7);
    ring.set_num(2);
    CHECK(ring.num() == 2 && ring.at(a.bytes, 0) == 6);
}

void test_noise()
{
    // Pink noise is the white source through the 5.9 3rd/4th order filter.
    PinkNoise pink;
    pink.init(1234);
    WhiteNoise white;
    white.init(1234);
    const double a[3] = {-2.494956002, 2.017265875, -0.522189400};
    const double b[4] = {0.049922035, -0.095993537, 0.050612699, -0.004408786};
    double x[4] = {0}, y[3] = {0};
    for (int n = 0; n < 256; ++n) {
        const float w = white.generate();
        CHECK(w >= -1.0f && w < 1.0f);
        x[0] = w;
        const double want = x[0] * b[0] + x[1] * b[1] + x[2] * b[2] + x[3] * b[3] - y[0] * a[0] - y[1] * a[1] - y[2] * a[2];
        CHECK(close_to(pink.generate(), want, 1e-4));
        x[3] = x[2]; x[2] = x[1]; x[1] = x[0];
        y[2] = y[1]; y[1] = y[0]; y[0] = want;
    }

    // 1D Perlin: zero at integers; at 0.5 the curve is 1/2, so the value is the
    // mean of the two gradients times 2. Permutation[0] = 63 and [1] = 9 give
    // gradient scales 8/8 and 2/8 on x = 0.5 and x - 1 = -0.5.
    CHECK(perlin_noise_1d(0.0f) == 0.0f && perlin_noise_1d(7.0f) == 0.0f);
    CHECK(close_to(perlin_noise_1d(0.5f), 0.5 * 1.0 + (-0.5) * 0.25, 1e-6));
    CHECK(close_to(perlin_value_noise_1d(0.5f, 2), perlin_noise_1d(0.5f) / 1.5, 1e-6));
    CHECK(perlin_noise_1d(NAN) != perlin_noise_1d(NAN)); // propagates, no crash
}

void test_sine_table()
{
    const float* table = sine_wave_table();
    for (int i = 0; i < kSineWaveTableSize; ++i) {
        const float angle = (float)i / kSineWaveTableSize * 2.f * kPi;
        CHECK(table[i] == (float)sin((double)angle));
    }

    SineWaveTableOsc osc;
    osc.init_default();
    osc.init(48000.0f, 1000.0f, 0.25f); // starts at the peak
    float out[480];
    osc.generate(out, 480);
    for (int i = 0; i < 480; ++i) CHECK(close_to(out[i], cos(kTau * 1000.0 * i / 48000.0), 1e-4));
}

void test_quantizer()
{
    // C major: 1 is half way between 0 and 2, the first nearest wins.
    CHECK(quantize_midi_note(61.0f, 60.0f, MusicalScale::Major) == 60.0f);
    CHECK(quantize_midi_note(65.9f, 60.0f, MusicalScale::Major) == 65.0f);
    CHECK(quantize_midi_note(71.8f, 60.0f, MusicalScale::Major) == 72.0f); // up to the octave
    CHECK(quantize_midi_note(58.9f, 60.0f, MusicalScale::Major) == 59.0f);
    CHECK(quantize_midi_note(63.0f, 60.0f, MusicalScale::Major, true) == 64.0f);
    CHECK(quantize_midi_note(62.4f, 60.0f, MusicalScale::MinorPentatonic) == 63.0f);
    int32_t count = 0;
    scale_degree_set(MusicalScale::Chromatic, false, &count);
    CHECK(count == 12);
}

void test_volume_fader()
{
    VolumeFader fader;
    fader.init();
    CHECK(fader.get_volume() == 1.0f);
    fader.set_volume(0.0f);
    fader.start_fade(1.0f, 1.0f, FaderCurve::Linear);
    for (int i = 0; i < 4; ++i) fader.update(0.125f);
    // 5.9 advances Elapsed before dividing by the time left, so step k of 8
    // lands on k / 7.
    CHECK(close_to(fader.get_volume(), 4.0 / 7.0, 1e-6));
    CHECK(close_to(fader.get_volume_after_time(0.25f), 4.0 / 7.0 + 3.0 / 7.0 * 0.5, 1e-6));
    for (int i = 0; i < 8; ++i) fader.update(0.125f);
    CHECK(fader.get_volume() == 1.0f && !fader.is_fading());

    // S-curve: 0.5 sin(pi a - pi/2) + 0.5 with the fast sine; one 0.25 step of a
    // 1 s fade puts a at 1/3, and fast_sin(-pi/6) is -5/9.
    fader.set_volume(0.0f);
    fader.start_fade(1.0f, 1.0f, FaderCurve::SCurve);
    fader.update(0.25f);
    CHECK(close_to(fader.get_volume(), 2.0 / 9.0, 1e-6));
}

void test_delays()
{
    {
        Arena a;
        Delay delay;
        delay.init(a.carver, 1000.0f, 0.1f); // 101 samples
        CHECK(delay.buffer_size == 101);
        delay.set_delay_msec(5.0f); // 5 samples
        float in[16] = {0}, out[16];
        in[0] = 1.0f;
        delay.process_audio_buffer(a.bytes, in, 16, out);
        for (int i = 0; i < 16; ++i) CHECK(out[i] == (i == 5 ? 1.0f : 0.0f));

        // Fractional delay interpolates between the two neighbours.
        delay.reset(a.bytes);
        delay.set_delay_samples(3.25f);
        delay.process_audio_buffer(a.bytes, in, 16, out);
        CHECK(close_to(out[3], 0.75, 1e-6) && close_to(out[4], 0.25, 1e-6) && out[5] == 0.0f);

        // A NaN or huge delay stays inside the buffer.
        delay.set_delay_samples(NAN);
        delay.process_audio_buffer(a.bytes, in, 16, out);
        delay.set_delay_msec(1e9f);
        CHECK(delay.delay_length_samples() == 100.0f);
    }
    {
        Arena a;
        IntegerDelay delay;
        delay.init(a.carver, 8, 3);
        float x[20], y[20];
        for (int i = 0; i < 20; ++i) x[i] = (float)(i + 1);
        delay.process_audio(a.bytes, x, y, 7);
        delay.process_audio(a.bytes, x + 7, y + 7, 13);
        for (int i = 0; i < 20; ++i) CHECK(y[i] == (i < 3 ? 0.0f : (float)(i - 2)));
        // The peek is the oldest samples of the 8-long line: x[12..14].
        float peeked[8];
        CHECK(delay.peek_delay_line(a.bytes, 8, peeked) == 3);
        CHECK(peeked[0] == 13 && peeked[1] == 14 && peeked[2] == 15);
        delay.set_delay_length_samples(0);
        CHECK(delay.process_audio_sample(a.bytes, 42.0f) == 42.0f);
    }
}

void test_resampler()
{
    Arena a;
    RingBuffer ring;
    ring.init(a.carver, 4096);
    LinearResampler resampler;
    resampler.init(a.carver, 1, 4096);

    float ramp[2048];
    for (int i = 0; i < 2048; ++i) ramp[i] = (float)i;
    ring.push(a.bytes, ramp, 2048);

    float samples[256];
    MultichannelView out{{samples}, 1, 256};
    resampler.set_frame_ratio(1.5f);
    CHECK(resampler.process_and_consume_audio(a.bytes, &ring, out) == 256);
    for (int i = 0; i < 256; ++i) CHECK(close_to(samples[i], 1.5 * i, 1e-3));
    // The next call carries on from input frame 384.
    CHECK(resampler.process_and_consume_audio(a.bytes, &ring, out) == 256);
    for (int i = 0; i < 256; ++i) CHECK(close_to(samples[i], 1.5 * (256 + i), 1e-3));

    // A ramp of the ratio: input frames advance by 1.5, then + delta each frame.
    resampler.reset();
    ring.clear();
    ring.push(a.bytes, ramp, 2048);
    resampler.set_frame_ratio(2.0f, 100);
    CHECK(resampler.process_and_consume_audio(a.bytes, &ring, out) == 256);
    double position = 0, ratio = 1.0;
    for (int i = 0; i < 256; ++i) {
        CHECK(close_to(samples[i], position, 1e-2));
        if (i < 100) ratio += 0.01;
        position += ratio;
    }

    // Short input produces fewer frames and never reads past what is there.
    ring.clear();
    ring.push(a.bytes, ramp, 64);
    resampler.reset();
    resampler.set_frame_ratio(1.0f);
    const int32_t got = resampler.process_and_consume_audio(a.bytes, &ring, out);
    CHECK(got > 0 && got < 64);
}

void test_channel_map()
{
    float gains[kMaxChannelMapGains];
    ChannelMapParams p{1, 2, ChannelMapOrder::OutputMajorOrder, MonoUpmixMethod::EqualPower, false};
    CHECK(create_2d_channel_map(p, gains) == 2 && gains[0] == 0.707f && gains[1] == 0.707f);

    // Stereo to mono: 0.707 from each side.
    p = {2, 1, ChannelMapOrder::OutputMajorOrder, MonoUpmixMethod::Linear, false};
    CHECK(create_2d_channel_map(p, gains) == 2 && gains[0] == 0.707f && gains[1] == 0.707f);

    // Stereo to quad, grouped by input: left feeds front left only.
    p = {2, 4, ChannelMapOrder::OutputMajorOrder, MonoUpmixMethod::Linear, false};
    CHECK(create_2d_channel_map(p, gains) == 8);
    CHECK(gains[0] == 1.0f && gains[1] == 0.0f && gains[4] == 0.0f && gains[5] == 1.0f);
    // Grouped by output with the other order.
    p.order = ChannelMapOrder::InputMajorOrder;
    CHECK(create_2d_channel_map(p, gains) == 8);
    CHECK(gains[0] == 1.0f && gains[1] == 0.0f && gains[2] == 0.0f && gains[3] == 1.0f);

    // 5.1 centre-only mono.
    p = {1, 6, ChannelMapOrder::OutputMajorOrder, MonoUpmixMethod::Linear, true};
    CHECK(create_2d_channel_map(p, gains) == 6 && gains[2] == 1.0f && gains[0] == 0.0f);

    p = {9, 2, ChannelMapOrder::OutputMajorOrder, MonoUpmixMethod::Linear, false};
    CHECK(create_2d_channel_map(p, gains) == 0);
}

} // namespace

int main()
{
    test_helpers();
    test_array_math();
    test_ring_buffer();
    test_noise();
    test_sine_table();
    test_quantizer();
    test_volume_fader();
    test_delays();
    test_resampler();
    test_channel_map();
    printf("AGES-PASS dsp b1\n");
    return 0;
}
