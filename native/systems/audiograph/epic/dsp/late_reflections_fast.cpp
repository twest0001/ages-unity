// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/LateReflectionsFast.h
//           Engine/Source/Runtime/SignalProcessing/Private/LateReflectionsFast.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see late_reflections_fast.hpp.
#include "epic/dsp/late_reflections_fast.hpp"

#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

constexpr float kPresetSampleRate = 29761.f;

int32_t delay_samples(float sample_rate, float preset) { return (int32_t)(sample_rate / kPresetSampleRate * preset); }

// FIntegerDelay(n, n): a full-length delay.
void init_full_delay(IntegerDelay& delay, Carver& carver, int32_t samples) { delay.init(carver, samples, samples); }

} // namespace

LateReflectionsPlateDelays LateReflectionsPlateDelays::default_left(float sr)
{
    return {delay_samples(sr, 908),  delay_samples(sr, 16),   delay_samples(sr, 353),  delay_samples(sr, 837),
            delay_samples(sr, 2437), delay_samples(sr, 590),  delay_samples(sr, 2656), delay_samples(sr, 187),
            delay_samples(sr, 1041), delay_samples(sr, 1066), delay_samples(sr, 1607), delay_samples(sr, 463)};
}

LateReflectionsPlateDelays LateReflectionsPlateDelays::default_right(float sr)
{
    return {delay_samples(sr, 672),  delay_samples(sr, 16),   delay_samples(sr, 266),  delay_samples(sr, 1845),
            delay_samples(sr, 863),  delay_samples(sr, 1479), delay_samples(sr, 1800), delay_samples(sr, 335),
            delay_samples(sr, 1578), delay_samples(sr, 121),  delay_samples(sr, 1875), delay_samples(sr, 1724)};
}

// ---- plate -------------------------------------------------------------------------
void LateReflectionsPlate::init(Carver& carver, float sample_rate, int32_t max_internal_samples,
                                const LateReflectionsPlateDelays& in)
{
    delays = in;
    dampening = 0.0005f;
    decay = 0.50f;
    density = 0.0f;
    num_internal_samples = min_of(max_internal_samples, delays.delay_i);
    num_internal_samples -= (num_internal_samples % 4);
    num_internal_samples = max_of(num_internal_samples, (int32_t)1);

    modulated_apf.init(carver, -density, delays.modulated_base - delays.modulated_delta,
                       delays.modulated_base + delays.modulated_delta, num_internal_samples, sample_rate);
    init_full_delay(delay_a, carver, delays.delay_a);
    init_full_delay(delay_b, carver, delays.delay_b);
    init_full_delay(delay_c, carver, delays.delay_c);
    init_full_delay(delay_d, carver, delays.delay_d);
    lpf.init(dampening);
    apf.init(carver, density - 0.15f, delays.apf);
    init_full_delay(delay_e, carver, delays.delay_e);
    init_full_delay(delay_f, carver, delays.delay_f);
    init_full_delay(delay_g, carver, delays.delay_g);
    init_full_delay(delay_h, carver, delays.delay_h);
    init_full_delay(delay_i, carver, delays.delay_i);

    const uint32_t n = (uint32_t)num_internal_samples;
    work_a = carver.take<float>(n);
    work_b = carver.take<float>(n);
    work_c = carver.take<float>(n);
    for (int32_t i = 0; i < kPlateNumTaps; ++i) taps[i] = carver.take<float>(n);
}

void LateReflectionsPlate::process_audio_frames(void* base, const float* in, const float* feedback,
                                                const float* modulations, int32_t num)
{
    float* a = work_a.get(base);
    float* b = work_b.get(base);
    float* c = work_c.get(base);
    float* tap[kPlateNumTaps];
    for (int32_t i = 0; i < kPlateNumTaps; ++i) tap[i] = taps[i].get(base);

    array_weighted_sum(feedback, (float)(1.0 - decay), in, a, num);
    modulated_apf.process_audio(base, a, modulations, b, num);
    delay_a.process_audio(base, b, tap[0], num);
    delay_b.process_audio(base, tap[0], tap[1], num);
    delay_c.process_audio(base, tap[1], tap[2], num);
    delay_d.process_audio(base, tap[2], a, num);
    array_multiply_by_constant_in_place(a, num, 1.0f - dampening);
    lpf.process_audio(a, b, num);
    array_multiply_by_constant_in_place(b, num, 1.0f - decay);
    apf.process_audio(base, b, a, c, num);
    delay_e.process_audio(base, c, tap[3], num);
    delay_f.process_audio(base, tap[3], tap[4], num);
    delay_g.process_audio(base, a, tap[5], num);
    delay_h.process_audio(base, tap[5], tap[6], num);
    delay_i.process_audio(base, tap[6], b, num); // heard through peek_delay_line
}

void LateReflectionsPlate::flush_audio(void* base)
{
    delay_a.reset(base);
    delay_b.reset(base);
    delay_c.reset(base);
    delay_d.reset(base);
    delay_e.reset(base);
    delay_f.reset(base);
    delay_g.reset(base);
    delay_h.reset(base);
    delay_i.reset(base);
    lpf.flush_audio();
    modulated_apf.reset(base);
    apf.reset(base);
}

void LateReflectionsPlate::state_holes(StateHoles* out) const
{
    modulated_apf.state_holes(out);
    out->add(work_a);
    out->add(work_b);
    out->add(work_c);
    for (int32_t i = 0; i < kPlateNumTaps; ++i) out->add(taps[i]);
}

void LateReflectionsPlate::set_dampening(float in_dampening)
{
    dampening = in_dampening;
    lpf.set_g(dampening);
}

void LateReflectionsPlate::set_density(float in_density)
{
    density = in_density;
    modulated_apf.set_g(clamp_of(-density, -0.9f, 0.9f));
    apf.set_g(density - 0.15f);
}

// ---- settings ----------------------------------------------------------------------
void LateReflectionsFastSettings::clamp()
{
    late_delay_msec = clamp_of(late_delay_msec, 0.0f, kLateReflectionsMaxDelayMsec);
    late_gain_db = min_of(late_gain_db, 0.0f);
    bandwidth = clamp_of(bandwidth, 0.0f, 0.99999f);
    dampening = clamp_of(dampening, 0.0f, 0.99999f);
    diffusion = clamp_of(diffusion, 0.0f, 0.99999f);
    decay = clamp_of(decay, 0.0001f, 1.0f);
    density = clamp_of(density, 0.0f, 1.0f);
}

bool LateReflectionsFastSettings::operator==(const LateReflectionsFastSettings& o) const
{
    return o.late_delay_msec == late_delay_msec && o.late_gain_db == late_gain_db && o.bandwidth == bandwidth
        && o.diffusion == diffusion && o.dampening == dampening && o.decay == decay && o.density == density;
}

// ---- the reverb --------------------------------------------------------------------
void LateReflectionsFast::init(Carver& carver, float in_sample_rate, int32_t max_internal_samples,
                               const LateReflectionsFastSettings& in_settings)
{
    sample_rate = in_sample_rate;
    gain = 1.0f;
    modulation_phase = 0.0f;
    modulation_quad_phase = kPi / 2.0f;
    settings = in_settings;
    settings.clamp();

    left_plate.init(carver, sample_rate, max_internal_samples, LateReflectionsPlateDelays::default_left(sample_rate));
    right_plate.init(carver, sample_rate, max_internal_samples,
                     LateReflectionsPlateDelays::default_right(sample_rate));
    num_internal_samples = min_of(left_plate.num_internal_samples, right_plate.num_internal_samples);

    const int32_t max_pre_delay = (int32_t)(sample_rate * kLateReflectionsMaxDelayMsec / 1000.0f) + 8;
    pre_delay.init(carver, max_pre_delay, 0);
    input_lpf.init(1.0f - settings.bandwidth);
    apf1.init(carver, settings.diffusion, delay_samples(sample_rate, 142));
    apf2.init(carver, settings.diffusion, delay_samples(sample_rate, 107));
    apf3.init(carver, settings.diffusion - 0.125f, delay_samples(sample_rate, 379));
    apf4.init(carver, settings.diffusion - 0.125f, delay_samples(sample_rate, 277));
    modulation_phase_increment = (float)(2.0 * (double)kPi / sample_rate);

    const uint32_t n = (uint32_t)num_internal_samples;
    work_a = carver.take<float>(n);
    work_b = carver.take<float>(n);
    work_c = carver.take<float>(n);
    left_modulations = carver.take<float>(n);
    right_modulations = carver.take<float>(n);

    apply_settings();
}

void LateReflectionsFast::set_settings(const LateReflectionsFastSettings& in_settings)
{
    settings = in_settings;
    settings.clamp();
    apply_settings();
}

void LateReflectionsFast::apply_settings()
{
    gain = amath::pow(10.0f, settings.late_gain_db / 20.0f);
    pre_delay.set_delay_length_samples((int32_t)(settings.late_delay_msec * sample_rate / 1000.0f));
    input_lpf.set_g(1.0f - settings.bandwidth);
    apf1.set_g(settings.diffusion);
    apf2.set_g(settings.diffusion);
    apf3.set_g(settings.diffusion - 0.125f);
    apf4.set_g(settings.diffusion - 0.125f);
    left_plate.set_density(settings.density);
    left_plate.set_dampening(settings.dampening);
    left_plate.set_decay(settings.decay);
    right_plate.set_density(settings.density);
    right_plate.set_dampening(settings.dampening);
    right_plate.set_decay(settings.decay);
}

void LateReflectionsFast::flush_audio(void* base)
{
    pre_delay.reset(base);
    input_lpf.flush_audio();
    apf1.reset(base);
    apf2.reset(base);
    apf3.reset(base);
    apf4.reset(base);
    left_plate.flush_audio(base);
    right_plate.flush_audio(base);
}

void LateReflectionsFast::state_holes(StateHoles* out, bool pre_delay_fixed) const
{
    left_plate.state_holes(out);
    right_plate.state_holes(out);
    if (pre_delay_fixed) {
        // The line holds the last `delay` inputs just before write_index.
        out->add_ring(pre_delay.line, (uint32_t)pre_delay.write_index,
                      pre_delay.line.count - (uint32_t)pre_delay.delay);
    }
    out->add(work_a);
    out->add(work_b);
    out->add(work_c);
    out->add(left_modulations);
    out->add(right_modulations);
}

void LateReflectionsFast::process_audio(void* base, const float* in, int32_t num_frames, int32_t num_channels,
                                        float* out_left, float* out_right)
{
    if (num_channels != 1 && num_channels != 2) {
        for (int32_t i = 0; i < num_frames; ++i) out_left[i] = out_right[i] = 0.0f;
        return;
    }
    int32_t position = 0;
    while (position < num_frames) {
        const int32_t n = min_of(num_internal_samples, num_frames - position);
        process_audio_block(base, in + (int64_t)position * num_channels, n, num_channels, out_left + position,
                            out_right + position);
        position += n;
    }
}

void LateReflectionsFast::generate_plate_modulations(void* base, int32_t num)
{
    float* left = left_modulations.get(base);
    float* right = right_modulations.get(base);
    const LateReflectionsPlateDelays& l = left_plate.delays;
    const LateReflectionsPlateDelays& r = right_plate.delays;
    // The phases first (each depends on the one before), then the sines.
    // In locals: the stores through left and right could alias the members.
    float phase = modulation_phase, quad_phase = modulation_quad_phase;
    const float increment = modulation_phase_increment;
    for (int32_t i = 0; i < num; ++i) {
        left[i] = phase;
        right[i] = quad_phase;
        phase += increment;
        if (phase > kPi) phase -= 2 * kPi;
        quad_phase += increment;
        if (quad_phase > kPi) quad_phase -= 2 * kPi;
    }
    modulation_phase = phase;
    modulation_quad_phase = quad_phase;
    for (int32_t i = 0; i < num; ++i) {
        const float normal = 0.5f * fast_sin(left[i]) + 0.5f;
        left[i] = (float)l.modulated_base + (normal * (float)l.modulated_delta);
    }
    for (int32_t i = 0; i < num; ++i) {
        const float quad = 0.5f * fast_sin(right[i]) + 0.5f;
        right[i] = (float)r.modulated_base + (quad * (float)r.modulated_delta);
    }
}

void LateReflectionsFast::process_audio_block(void* base, const float* in, int32_t num, int32_t num_channels,
                                              float* out_left, float* out_right)
{
    float* a = work_a.get(base);
    float* b = work_b.get(base);
    float* c = work_c.get(base);

    if (num_channels == 1) {
        for (int32_t i = 0; i < num; ++i) a[i] = in[i];
    } else {
        buffer_sum_2channel_to_mono(in, a, num);
    }
    array_multiply_by_constant_in_place(a, num, settings.bandwidth * gain / (float)num_channels);

    pre_delay.process_audio(base, a, b, num);
    input_lpf.process_audio(b, a, num);
    apf1.process_audio(base, a, b, nullptr, num);
    apf2.process_audio(base, b, a, nullptr, num);
    apf3.process_audio(base, a, b, nullptr, num);
    apf4.process_audio(base, b, a, nullptr, num);

    // Each plate is fed by the other one's tail.
    left_plate.peek_delay_line(base, num, b);
    right_plate.peek_delay_line(base, num, c);
    generate_plate_modulations(base, num);
    left_plate.process_audio_frames(base, a, c, left_modulations.get(base), num);
    right_plate.process_audio_frames(base, a, b, right_modulations.get(base), num);

    const float* lt[kPlateNumTaps];
    const float* rt[kPlateNumTaps];
    for (int32_t i = 0; i < kPlateNumTaps; ++i) {
        lt[i] = left_plate.taps[i].get(base);
        rt[i] = right_plate.taps[i].get(base);
    }

    // 5.9 adds and subtracts the taps one buffer at a time; one pass, same order.
    for (int32_t i = 0; i < num; ++i)
        out_left[i] = rt[0][i] + rt[2][i] - rt[4][i] + rt[6][i] - lt[1][i] - lt[3][i] - lt[5][i];
    for (int32_t i = 0; i < num; ++i)
        out_right[i] = lt[0][i] + lt[2][i] - lt[4][i] + lt[6][i] - rt[1][i] - rt[3][i] - rt[5][i];
}

} // namespace dsp
} // namespace ag
} // namespace ages
