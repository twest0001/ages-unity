// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Filter.h
//           Engine/Source/Runtime/SignalProcessing/Private/Filter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see filter.hpp.
#include "epic/dsp/filter.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

constexpr float kMaxFilterFreq = 18000.0f;
constexpr float kNaturalLog2 = 0.69314718055994530942f;
constexpr float kSqrt2 = 1.4142135623730950488f;

int32_t clamp_channels(int32_t channels) { return clamp_of(channels, (int32_t)1, kMaxFilterChannels); }

} // namespace

// ---- biquad ------------------------------------------------------------------------
float BiquadFilter::clamp_cutoff_frequency(float cutoff_hz) const
{
    return clamp_of(cutoff_hz, 5.0f, 0.9f * (sample_rate / 2.0f));
}

void BiquadFilter::init(float in_sample_rate, int32_t channels, BiquadFilterType type, float cutoff_hz,
                        float in_bandwidth, float in_gain_db)
{
    sample_rate = in_sample_rate;
    num_channels = clamp_channels(channels);
    filter_type = type;
    frequency = clamp_cutoff_frequency(cutoff_hz);
    bandwidth = in_bandwidth;
    gain_db = in_gain_db;
    enabled = 1;
    for (int32_t i = 0; i < kMaxFilterChannels; ++i) state[i] = BiquadState{0.0f, 0.0f, 0.0f, 0.0f};
    calculate_coefficients();
}

void BiquadFilter::reset()
{
    for (int32_t i = 0; i < num_channels; ++i) state[i] = BiquadState{0.0f, 0.0f, 0.0f, 0.0f};
}

float BiquadFilter::process_channel(int32_t channel, float x)
{
    BiquadState& s = state[channel];
    const float y = a0 * x + a1 * s.x_z1 + a2 * s.x_z2 - b1 * s.y_z1 - b2 * s.y_z2;
    s.y_z2 = s.y_z1;
    s.y_z1 = y;
    s.x_z2 = s.x_z1;
    s.x_z1 = x;
    return y;
}

void BiquadFilter::process_audio_frame(const float* in, float* out)
{
    for (int32_t c = 0; c < num_channels; ++c) out[c] = process_channel(c, in[c]);
}

void BiquadFilter::process_audio(const float* in, int32_t num, float* out)
{
    if (!enabled) return;
    const int32_t channels = num_channels;
    const int32_t frames = num >= channels ? num / channels : 0;
    const float* in_end = in + (int64_t)frames * channels;
    const float* out_end = out + (int64_t)frames * channels;
    if (in != out && in < out_end && out < in_end) {
        // Partly overlapping buffers: keep the frame-by-frame order.
        for (int32_t i = 0; i + channels <= num; i += channels) process_audio_frame(in + i, out + i);
        return;
    }
    const float c0 = a0, c1 = a1, c2 = a2, d1 = b1, d2 = b2;
    for (int32_t c = 0; c < channels; ++c) {
        BiquadState s = state[c];
        for (int32_t f = 0; f < frames; ++f) {
            const float x = in[(int64_t)f * channels + c];
            const float y = c0 * x + c1 * s.x_z1 + c2 * s.x_z2 - d1 * s.y_z1 - d2 * s.y_z2;
            s.y_z2 = s.y_z1;
            s.y_z1 = y;
            s.x_z2 = s.x_z1;
            s.x_z1 = x;
            out[(int64_t)f * channels + c] = y;
        }
        state[c] = s;
    }
}

void BiquadFilter::process_audio_planar(const float* const* in, int32_t num_frames, float* const* out)
{
    if (!enabled) return;
    for (int32_t c = 0; c < num_channels; ++c)
        for (int32_t i = 0; i < num_frames; ++i) out[c][i] = process_channel(c, in[c][i]);
}

void BiquadFilter::set_params(BiquadFilterType type, float cutoff_hz, float in_bandwidth, float in_gain_db)
{
    const float clamped = clamp_cutoff_frequency(cutoff_hz);
    if (filter_type != type || !is_nearly_equal(frequency, clamped) || !is_nearly_equal(bandwidth, in_bandwidth)
        || !is_nearly_equal(gain_db, in_gain_db)) {
        filter_type = type;
        frequency = clamped;
        bandwidth = in_bandwidth;
        gain_db = in_gain_db;
        calculate_coefficients();
    }
}

void BiquadFilter::set_type(BiquadFilterType type)
{
    if (filter_type != type) {
        filter_type = type;
        calculate_coefficients();
    }
}

void BiquadFilter::set_frequency(float cutoff_hz)
{
    const float clamped = clamp_cutoff_frequency(cutoff_hz);
    if (frequency != clamped) {
        frequency = clamped;
        calculate_coefficients();
    }
}

void BiquadFilter::set_bandwidth(float in_bandwidth)
{
    if (bandwidth != in_bandwidth) {
        bandwidth = in_bandwidth;
        calculate_coefficients();
    }
}

void BiquadFilter::set_gain_db(float in_gain_db)
{
    if (gain_db != in_gain_db) {
        gain_db = in_gain_db;
        if (filter_type == BiquadFilterType::ParametricEq || filter_type == BiquadFilterType::HighShelf
            || filter_type == BiquadFilterType::LowShelf) {
            calculate_coefficients();
        }
    }
}

void BiquadFilter::calculate_coefficients()
{
    const float omega = 2.0f * kPi * frequency / sample_rate;
    const float sn = amath::sin(omega);
    const float cs = amath::cos(omega);
    const float al = sn * sinh_of(0.5f * kNaturalLog2 * bandwidth * omega / sn);

    float n0, n1, n2, d0, d1, d2;
    switch (filter_type) {
    default:
    case BiquadFilterType::Lowpass:
        n0 = (1.0f - cs) / 2.0f;
        n1 = (1.0f - cs);
        n2 = (1.0f - cs) / 2.0f;
        d0 = 1.0f + al;
        d1 = -2.0f * cs;
        d2 = 1.0f - al;
        break;
    case BiquadFilterType::Highpass:
        n0 = (1.0f + cs) / 2.0f;
        n1 = -(1.0f + cs);
        n2 = (1.0f + cs) / 2.0f;
        d0 = 1.0f + al;
        d1 = -2.0f * cs;
        d2 = 1.0f - al;
        break;
    case BiquadFilterType::Bandpass:
        n0 = al;
        n1 = 0.0f;
        n2 = -al;
        d0 = 1.0f + al;
        d1 = -2.0f * cs;
        d2 = 1.0f - al;
        break;
    case BiquadFilterType::Notch:
        n0 = 1.0f;
        n1 = -2.0f * cs;
        n2 = 1.0f;
        d0 = 1.0f + al;
        d1 = -2.0f * cs;
        d2 = 1.0f - al;
        break;
    case BiquadFilterType::ParametricEq: {
        const float amp = amath::pow(10.0f, gain_db / 40.0f);
        n0 = 1.0f + (al * amp);
        n1 = -2.0f * cs;
        n2 = 1.0f - (al * amp);
        d0 = 1.0f + (al / amp);
        d1 = -2.0f * cs;
        d2 = 1.0f - (al / amp);
        break;
    }
    case BiquadFilterType::HighShelf: {
        const float amp = amath::pow(10.0f, gain_db / 40.0f);
        const float beta_sn = sn * sqrt_of(2.0f * amp);
        n0 = amp * ((amp + 1) + (amp - 1) * cs + beta_sn);
        n1 = -2 * amp * ((amp - 1) + (amp + 1) * cs);
        n2 = amp * ((amp + 1) + (amp - 1) * cs - beta_sn);
        d0 = (amp + 1) - (amp - 1) * cs + beta_sn;
        d1 = 2 * ((amp - 1) - (amp + 1) * cs);
        d2 = (amp + 1) - (amp - 1) * cs - beta_sn;
        break;
    }
    case BiquadFilterType::LowShelf: {
        const float amp = amath::pow(10.0f, gain_db / 40.0f);
        const float beta_sn = sn * sqrt_of(2.0f * amp);
        n0 = amp * ((amp + 1) - (amp - 1) * cs + beta_sn);
        n1 = 2 * amp * ((amp - 1) - (amp + 1) * cs);
        n2 = amp * ((amp + 1) - (amp - 1) * cs - beta_sn);
        d0 = (amp + 1) + (amp - 1) * cs + beta_sn;
        d1 = -2 * ((amp - 1) + (amp + 1) * cs);
        d2 = (amp + 1) + (amp - 1) * cs - beta_sn;
        break;
    }
    case BiquadFilterType::AllPass:
        n0 = 1.0f - al;
        n1 = -2.0f * cs;
        n2 = 1.0f + al;
        d0 = 1.0f + al;
        d1 = -2.0f * cs;
        d2 = 1.0f - al;
        break;
    case BiquadFilterType::ButterworthLowPass: {
        const float lambda = 1.f / amath::tan(kPi * frequency / sample_rate);
        const float one_over_q = 2.f * al / sn;
        const float lambda_scaled = kSqrt2 * lambda * one_over_q;
        const float lambda_sq = lambda * lambda;
        n0 = 1.f / (1.f + lambda_scaled + lambda_sq);
        n1 = 2.f * n0;
        n2 = n0;
        d0 = 1.f;
        d1 = n1 * (1.f - lambda_sq);
        d2 = n0 * (1.f - lambda_scaled + lambda_sq);
        break;
    }
    case BiquadFilterType::ButterworthHighPass: {
        const float lambda = amath::tan(kPi * frequency / sample_rate);
        const float one_over_q = 2.f * al / sn;
        const float lambda_scaled = kSqrt2 * lambda * one_over_q;
        const float lambda_sq = lambda * lambda;
        n0 = 1.f / (1.f + lambda_scaled + lambda_sq);
        n1 = -2.f * n0;
        n2 = n0;
        d0 = 1.f;
        d1 = -n1 * (lambda_sq - 1.f);
        d2 = n0 * (1.f - lambda_scaled + lambda_sq);
        break;
    }
    }

    if (__builtin_isfinite(d0)) {
        n0 /= d0;
        n1 /= d0;
        n2 /= d0;
        d1 /= d0;
        d2 /= d0;
    } else {
        n0 = n1 = n2 = d1 = d2 = 0.f;
    }
    a0 = n0;
    a1 = n1;
    a2 = n2;
    b1 = d1;
    b2 = d2;
}

// ---- common ------------------------------------------------------------------------
void FilterBase::init_base(float in_sample_rate, int32_t channels)
{
    sample_rate = in_sample_rate;
    num_channels = clamp_channels(channels);
    frequency = kMaxFilterFreq;
    base_frequency = kMaxFilterFreq;
    mod_frequency = 0.0f;
    external_mod_frequency = 0.0f;
    q = 1.5f;
    mod_q = 0.0f;
    base_q = 1.5f;
    external_mod_q = 0.0f;
    filter_type = FilterType::LowPass;
    changed = 0;
}

void FilterBase::reset_base()
{
    mod_q = 0.0f;
    external_mod_q = 0.0f;
    external_mod_frequency = 0.0f;
    mod_frequency = 0.0f;
    changed = 1;
}

void FilterBase::set_frequency(float cutoff_hz)
{
    if (base_frequency != cutoff_hz) {
        base_frequency = clamp_of(cutoff_hz, 20.f, 0.9f * (sample_rate / 2.f));
        changed = 1;
    }
}

void FilterBase::set_frequency_mod(float semitones)
{
    if (external_mod_frequency != semitones) {
        external_mod_frequency = semitones;
        changed = 1;
    }
}

void FilterBase::set_q(float in_q)
{
    if (base_q != in_q) {
        base_q = in_q;
        changed = 1;
    }
}

void FilterBase::set_q_mod(float in_mod_q)
{
    if (external_mod_q != in_mod_q) {
        external_mod_q = in_mod_q;
        changed = 1;
    }
}

void FilterBase::update()
{
    if (changed) {
        changed = 0;
        frequency = clamp_of(base_frequency * get_frequency_multiplier(mod_frequency + external_mod_frequency), 80.0f,
                             0.9f * (sample_rate / 2.f));
        q = base_q + mod_q + external_mod_q;
    }
}

float FilterBase::g_coefficient() const
{
    const float omega_digital = 2.0f * kPi * frequency;
    const float omega_analog = 2.0f * sample_rate * fast_tan(0.5f * omega_digital / sample_rate);
    return 0.5f * omega_analog / sample_rate;
}

// ---- one pole ----------------------------------------------------------------------
void OnePoleFilter::init(float in_sample_rate, int32_t channels)
{
    init_base(in_sample_rate, channels);
    a0 = 0.0f;
    for (int32_t c = 0; c < kMaxFilterChannels; ++c) z1[c] = 0.0f;
    reset();
}

void OnePoleFilter::reset()
{
    reset_base();
    for (int32_t c = 0; c < num_channels; ++c) z1[c] = 0.0f;
}

void OnePoleFilter::update()
{
    FilterBase::update();
    const float g = g_coefficient();
    a0 = g / (1.0f + g);
}

void OnePoleFilter::process_audio_frame(const float* in, float* out)
{
    const bool high_pass = filter_type == FilterType::HighPass;
    for (int32_t c = 0; c < num_channels; ++c) {
        const float x = in[c];
        const float vn = (x - z1[c]) * a0;
        const float lpf = vn + z1[c];
        z1[c] = vn + lpf;
        out[c] = high_pass ? x - lpf : lpf;
    }
}

void OnePoleFilter::process_audio(const float* in, int32_t num, float* out)
{
    for (int32_t i = 0; i + num_channels <= num; i += num_channels) process_audio_frame(in + i, out + i);
}

// ---- state variable ----------------------------------------------------------------
void StateVariableFilter::init(float in_sample_rate, int32_t channels)
{
    init_base(in_sample_rate, channels);
    input_scale = 1.0f;
    a0 = 1.0f;
    feedback = 1.0f;
    band_stop_param = 0.5f;
    for (int32_t c = 0; c < kMaxFilterChannels; ++c) z1_1[c] = z1_2[c] = 0.0f;
    reset();
}

void StateVariableFilter::reset()
{
    reset_base();
    for (int32_t c = 0; c < num_channels; ++c) z1_1[c] = z1_2[c] = 0.0f;
}

void StateVariableFilter::set_band_stop_control(float band_stop) { band_stop_param = clamp_of(band_stop, 0.0f, 1.0f); }

void StateVariableFilter::update()
{
    FilterBase::update();
    float final_q = clamp_of(q, 1.0f, 10.0f);
    final_q = lerp(0.5f, 25.0f, (final_q - 1.0f) / 9.0f);
    const float g = g_coefficient();
    const float dampening = 0.5f / final_q;
    input_scale = 1.0f / (1.0f + 2.0f * dampening * g + g * g);
    a0 = g;
    feedback = 2.0f * dampening + g;
}

void StateVariableFilter::tick(int32_t c, float x, float& lpf, float& hpf, float& bpf, float& bsf)
{
    hpf = input_scale * (x - feedback * z1_1[c] - z1_2[c]);
    bpf = fast_tanh(a0 * hpf + z1_1[c]);
    lpf = a0 * bpf + z1_2[c];
    bsf = band_stop_param * hpf + (1.0f - band_stop_param) * lpf;
    z1_1[c] = a0 * hpf + bpf;
    z1_2[c] = a0 * bpf + lpf;
}

void StateVariableFilter::process_audio(const float* in, int32_t num, float* out)
{
    for (int32_t i = 0; i + num_channels <= num; i += num_channels) {
        for (int32_t c = 0; c < num_channels; ++c) {
            float lpf, hpf, bpf, bsf;
            tick(c, in[i + c], lpf, hpf, bpf, bsf);
            switch (filter_type) {
            default:
            case FilterType::LowPass: out[i + c] = lpf; break;
            case FilterType::HighPass: out[i + c] = hpf; break;
            case FilterType::BandPass: out[i + c] = bpf; break;
            case FilterType::BandStop: out[i + c] = bsf; break;
            }
        }
    }
}

void StateVariableFilter::process_audio(const float* in, int32_t num, float* lpf_out, float* hpf_out, float* bpf_out,
                                        float* bsf_out)
{
    for (int32_t i = 0; i + num_channels <= num; i += num_channels) {
        for (int32_t c = 0; c < num_channels; ++c) {
            float lpf, hpf, bpf, bsf;
            tick(c, in[i + c], lpf, hpf, bpf, bsf);
            lpf_out[i + c] = lpf;
            hpf_out[i + c] = hpf;
            bpf_out[i + c] = bpf;
            bsf_out[i + c] = bsf;
        }
    }
}

// ---- ladder ------------------------------------------------------------------------
void LadderFilter::init(float in_sample_rate, int32_t channels)
{
    init_base(in_sample_rate, channels);
    k = 0.0f;
    gamma = 0.0f;
    alpha = 0.0f;
    pass_band_gain_compensation = 0.0f;
    for (int32_t i = 0; i < 4; ++i) beta[i] = 0.0f;
    for (int32_t i = 0; i < 5; ++i) factors[i] = 0.0f;
    for (int32_t i = 0; i < 4; ++i) {
        one_pole[i].init(in_sample_rate, channels);
        one_pole[i].set_filter_type(FilterType::LowPass);
    }
}

void LadderFilter::reset()
{
    reset_base();
    for (int32_t i = 0; i < 4; ++i) one_pole[i].reset();
}

void LadderFilter::update()
{
    FilterBase::update();
    const float g = g_coefficient();
    const float ff = g / (1.0f + g);
    gamma = ff * ff * ff * ff;
    alpha = 1.0f / (1.0f + k * gamma);
    beta[0] = ff * ff * ff;
    beta[1] = ff * ff;
    beta[2] = ff;
    beta[3] = 1.0f;
    const float div = 1.0f + ff;
    for (int32_t i = 0; i < 4; ++i) {
        one_pole[i].set_coefficient(ff);
        beta[i] /= div;
    }
    float f0 = 0.0f, f1 = 0.0f, f2 = 0.0f, f3 = 0.0f, f4 = 1.0f; // low pass
    if (filter_type == FilterType::BandPass) {
        f2 = 4.0f;
        f3 = -8.0f;
        f4 = 4.0f;
    } else if (filter_type == FilterType::HighPass) {
        f0 = 1.0f;
        f1 = -4.0f;
        f2 = 6.0f;
        f3 = -4.0f;
        f4 = 1.0f;
    }
    factors[0] = f0;
    factors[1] = f1;
    factors[2] = f2;
    factors[3] = f3;
    factors[4] = f4;
}

void LadderFilter::set_q(float in_q)
{
    q = clamp_of(in_q, 1.0f, 10.0f);
    k = 3.88f * (q - 1.0f) / 9.0f + 0.1f;
}

void LadderFilter::process_audio(const float* in, int32_t num, float* out)
{
    float u[kMaxFilterChannels];
    float o0[kMaxFilterChannels];
    float o1[kMaxFilterChannels];
    float o2[kMaxFilterChannels];
    float o3[kMaxFilterChannels];
    for (int32_t i = 0; i + num_channels <= num; i += num_channels) {
        for (int32_t c = 0; c < num_channels; ++c) {
            float sigma = 0.0f;
            for (int32_t s = 0; s < 4; ++s) sigma += one_pole[s].channel_state(c) * beta[s];
            float x = in[i + c];
            x *= 1.0f + pass_band_gain_compensation * k;
            u[c] = min_of(fast_tanh((x - k * sigma) * alpha), 1.0f);
        }
        one_pole[0].process_audio_frame(u, o0);
        one_pole[1].process_audio_frame(o0, o1);
        one_pole[2].process_audio_frame(o1, o2);
        one_pole[3].process_audio_frame(o2, o3);
        for (int32_t c = 0; c < num_channels; ++c) {
            float y = factors[0] * u[c];
            y += factors[1] * o0[c];
            y += factors[2] * o1[c];
            y += factors[3] * o2[c];
            y += factors[4] * o3[c];
            out[i + c] = y;
        }
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
