// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundConversionNodes.cpp,
//           MetasoundDecibelsToLinearGain.cpp, MetasoundLinearGainToDecibels.cpp, MetasoundBPMToSecondsNode.cpp,
//           MetasoundFreqToMIDINode.cpp, MetasoundMIDIToFreqNode.cpp, MetasoundSemitoneToFreqMultiplierNode.cpp,
//           MetasoundFreqMultiplierToSemitoneNode.cpp, MetasoundFilterQToBandwidthNode.cpp,
//           MetasoundLinearToLogFrequencyNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become op functions. Converters that skipped the work when
//    their one input had not moved (by 1e-8) now compute every block.
//  - Time to Int32 and BPM To Seconds are defined for every input value.
//  - Names are ours.
//  Kept from 5.9: MIDI To Frequency (Int32) truncates the frequency to a whole
//  number, and Linear To Log Frequency only recomputes when Value changes.
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

constexpr float kMaxFloat = 3.402823466e+38f;
constexpr float kSmallestFloat = 1.17549435e-38f;

// ---- type conversions ------------------------------------------------------------------------
void float_to_time(const OpContext& ctx) { time_out(ctx, 0) = (double)float_in(ctx.inputs, 0); }
void time_to_float(const OpContext& ctx) { float_out(ctx, 0) = (float)time_in(ctx.inputs, 0); }
void int_to_time(const OpContext& ctx) { time_out(ctx, 0) = (double)(float)int_in(ctx.inputs, 0); }
void time_to_int(const OpContext& ctx) { int_out(ctx, 0) = truncate_int32(time_in(ctx.inputs, 0)); }
void float_to_audio(const OpContext& ctx)
{
    const float value = float_in(ctx.inputs, 0);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) out[i] = value;
}
void audio_to_float(const OpContext& ctx)
{
    const float* in = audio_in(ctx.inputs, 0);
    float sum = 0.0f;
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) sum += in[i];
    float_out(ctx, 0) = sum / (float)ctx.settings->block_frames;
}

// ---- pitch and level --------------------------------------------------------------------------
void db_to_linear(const OpContext& ctx) { float_out(ctx, 0) = dsp::convert_to_linear(float_in(ctx.inputs, 0)); }
void linear_to_db(const OpContext& ctx)
{
    const float linear = dsp::max_of(float_in(ctx.inputs, 0), kSmallestFloat);
    float_out(ctx, 0) = dsp::max_of(dsp::convert_to_decibels(linear, kSmallestFloat), -240.0f);
}
void freq_to_midi(const OpContext& ctx) { float_out(ctx, 0) = dsp::get_midi_from_frequency(float_in(ctx.inputs, 0)); }
void midi_to_freq_float(const OpContext& ctx)
{
    float_out(ctx, 0) = dsp::get_frequency_from_midi(dsp::clamp_of(float_in(ctx.inputs, 0), 0.0f, 127.0f));
}
void midi_to_freq_int(const OpContext& ctx)
{
    const int32_t note = dsp::clamp_of(int_in(ctx.inputs, 0), 0, 127);
    float_out(ctx, 0) = (float)truncate_int32(dsp::get_frequency_from_midi((float)note));
}
void semitones_to_multiplier(const OpContext& ctx)
{
    float_out(ctx, 0) = dsp::get_frequency_multiplier(float_in(ctx.inputs, 0));
}
void multiplier_to_semitones(const OpContext& ctx) { float_out(ctx, 0) = dsp::get_semitones(float_in(ctx.inputs, 0)); }
void q_to_bandwidth(const OpContext& ctx)
{
    float_out(ctx, 0) = dsp::get_bandwidth_from_q(dsp::max_of(float_in(ctx.inputs, 0), dsp::kKindaSmallNumber));
}
void bpm_to_seconds(const OpContext& ctx)
{
    const float bpm = dsp::clamp_of(float_in(ctx.inputs, 0), 1.0f, kMaxFloat / 4.0f);
    const float multiplier = dsp::clamp_of(float_in(ctx.inputs, 1), dsp::kKindaSmallNumber, kMaxFloat / 4.0f);
    const float divisions = dsp::clamp_of(float_in(ctx.inputs, 2), 1.0f, kMaxFloat / 4.0f);
    const float quarter = 60.0f / bpm;
    time_out(ctx, 0) = (double)(4.0f * multiplier * quarter / divisions);
}

// ---- linear to log frequency -----------------------------------------------------------------
struct LogFrequencyState {
    float previous;
};

void log_frequency(const OpContext& ctx)
{
    const float lo = dsp::max_of(float_in(ctx.inputs, 3), dsp::kSmallNumber);
    const float hi = dsp::max_of(float_in(ctx.inputs, 4), dsp::kSmallNumber);
    float_out(ctx, 0) = dsp::get_log_frequency_clamped(float_in(ctx.inputs, 0), float_in(ctx.inputs, 1),
                                                       float_in(ctx.inputs, 2), lo, hi);
}
uint64_t log_frequency_state_size(const OpCreate&) { return sizeof(LogFrequencyState); }
void log_frequency_reset(const OpContext& ctx)
{
    state_of<LogFrequencyState>(ctx).previous = float_in(ctx.inputs, 0);
    log_frequency(ctx);
}
ages_result log_frequency_init(const OpCreate&, const OpContext& ctx)
{
    log_frequency_reset(ctx);
    return AGES_OK;
}
void log_frequency_execute(const OpContext& ctx)
{
    LogFrequencyState& s = state_of<LogFrequencyState>(ctx);
    const float value = float_in(ctx.inputs, 0);
    if (!dsp::is_nearly_equal(value, s.previous)) {
        s.previous = value;
        log_frequency(ctx);
    }
}

// ---- vertex data --------------------------------------------------------------------------------
constexpr const char* kFloatText = "Input Float value.";
constexpr const char* kTimeText = "Input Time value.";
constexpr OpVertex kFromFloat[] = {float_vertex("In", kFloatText, 0.0f)};
constexpr OpVertex kFromTime[] = {time_vertex("In", kTimeText, 0.0)};
constexpr OpVertex kFromInt[] = {int_vertex("In", "Input Int32 value.", 0)};
constexpr OpVertex kFromAudio[] = {audio_vertex("In", "Input Audio value.")};
constexpr OpVertex kToTime[] = {vertex("Out", "Output Time value.", AGES_AG_TYPE_TIME)};
constexpr OpVertex kToFloat[] = {vertex("Out", "Output Float value.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kToInt[] = {vertex("Out", "Output Int32 value.", AGES_AG_TYPE_INT32)};
constexpr OpVertex kToAudio[] = {vertex("Out", "Output Audio value.", AGES_AG_TYPE_AUDIO)};

constexpr OpVertex kDbIn[] = {float_vertex("Decibels", "Input logarithmic (dB) gain.", 0.0f)};
constexpr OpVertex kDbToLinearOut[] = {
    vertex("Linear Gain", "Output corresponding linear gain.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kLinearIn[] = {float_vertex("Linear Gain", "Input linear gain.", 1.0f)};
constexpr OpVertex kLinearToDbOut[] = {
    vertex("Decibels", "Output corresponding logarithmic (dB) gain.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kFreqIn[] = {float_vertex("Frequency In", "Input frequency value in Hz.", 440.0f)};
constexpr OpVertex kMidiOut[] = {
    vertex("Out MIDI", "Output MIDI note value that corresponds to the input frequency value.",
           AGES_AG_TYPE_FLOAT)};
constexpr const char* kMidiText = "A value representing a MIDI note value.";
constexpr OpVertex kMidiFloatIn[] = {float_vertex("MIDI In", kMidiText, 60.0f)};
constexpr OpVertex kMidiIntIn[] = {int_vertex("MIDI In", kMidiText, 60)};
constexpr OpVertex kFrequencyOut[] = {
    vertex("Out Frequency", "Output frequency value in hertz that corresponds to the input Midi note value.",
           AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kSemitoneIn[] = {float_vertex("Semitones", "Input difference in semitones.", 0.0f)};
constexpr OpVertex kMultiplierOut[] = {
    vertex("Frequency Multiplier", "Output corresponding frequency multiplier.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kMultiplierIn[] = {float_vertex("Frequency Multiplier", "Input frequency multiplier.", 1.0f)};
constexpr OpVertex kSemitoneOut[] = {
    vertex("Semitones", "Output corresponding difference in semitones.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kQIn[] = {float_vertex("Q", "Q parameter for filter control.", 1.0f)};
constexpr OpVertex kBandwidthOut[] = {vertex("Bandwidth", "Resulting bandwidth value.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kBpmIn[] = {
    float_vertex("BPM", "Beats Per Minute.", 90.0f),
    float_vertex("Beat Multiplier", "The multiplier of the BPM.", 1.0f),
    float_vertex("Divisions of Whole Note", "Divisions of a whole note.", 4.0f),
};
constexpr OpVertex kSecondsOut[] = {vertex("Seconds", "The output time in seconds.", AGES_AG_TYPE_TIME)};
constexpr OpVertex kLogFrequencyIn[] = {
    float_vertex("Value",
                 "Linear input value to map to log frequency output. Input and output are clamped to specified "
                 "domain and range.",
                 0.0f),
    float_vertex("Min Domain", "Min domain for the input value.", 0.0f),
    float_vertex("Max Domain", "Max domain for the input value.", 1.0f),
    float_vertex("Min Range", "Min positive range for the output frequency (Hz) value.", 20.0f),
    float_vertex("Max Range", "Max positive range for the output frequency (Hz) value.", 20000.0f),
};
constexpr OpVertex kLogFrequencyOut[] = {
    vertex("Frequency", "Output frequency value in hertz that is the log frequency of the input value.",
           AGES_AG_TYPE_FLOAT)};

#define AGES_CONVERT(compute, name, display, category, text, inputs, outputs)                           \
    computed_op<compute>("ages.convert." name, "ages.convert." name, "", display, category, text,       \
                         inputs, outputs)

constexpr const char* kMidiDesc = "Converts a Midi note value to a frequency (hz) value.";

} // namespace

const OpDesc g_convert_ops[16] = {
    AGES_CONVERT(float_to_time, "float_to_time", "Float To Time", "Conversions", "Converts from Float to Time.",
                 kFromFloat, kToTime),
    AGES_CONVERT(time_to_float, "time_to_float", "Time To Float", "Conversions", "Converts from Time to Float.",
                 kFromTime, kToFloat),
    AGES_CONVERT(int_to_time, "int32_to_time", "Int32 To Time", "Conversions", "Converts from Int32 to Time.",
                 kFromInt, kToTime),
    AGES_CONVERT(time_to_int, "time_to_int32", "Time To Int32", "Conversions", "Converts from Time to Int32.",
                 kFromTime, kToInt),
    AGES_CONVERT(float_to_audio, "float_to_audio", "Float To Audio", "Conversions",
                 "Converts from float to audio buffer with each sample set to the given float value.", kFromFloat,
                 kToAudio),
    AGES_CONVERT(audio_to_float, "audio_to_float", "Audio To Float", "Conversions",
                 "Converts from audio buffer to float by averaging sample values over the buffer. ", kFromAudio,
                 kToFloat),
    AGES_CONVERT(db_to_linear, "db_to_linear", "Decibels to Linear Gain", "Dynamics",
                 "Converts a logarithmic (dB) gain value to a linear gain value.", kDbIn, kDbToLinearOut),
    AGES_CONVERT(linear_to_db, "linear_to_db", "Linear Gain to Decibels", "Dynamics",
                 "Converts a linear gain value to a logarithmic (dB) gain value.", kLinearIn, kLinearToDbOut),
    AGES_CONVERT(bpm_to_seconds, "bpm_to_seconds", "BPM To Seconds", "Conversions",
                 "Calculates a beat time in seconds from the given BPM, beat multiplier and divisions of a whole "
                 "note.",
                 kBpmIn, kSecondsOut),
    AGES_CONVERT(freq_to_midi, "freq_to_midi", "Frequency To MIDI", "Music",
                 "Converts a frequency (Hz) value to a Midi Note value.", kFreqIn, kMidiOut),
    computed_op<midi_to_freq_float>("ages.convert.midi_to_freq.float", "ages.convert.midi_to_freq", "float",
                                    "MIDI To Frequency (Float)", "Music", kMidiDesc, kMidiFloatIn, kFrequencyOut),
    computed_op<midi_to_freq_int>("ages.convert.midi_to_freq.int32", "ages.convert.midi_to_freq", "int32",
                                  "MIDI To Frequency (Int32)", "Music", kMidiDesc, kMidiIntIn, kFrequencyOut),
    AGES_CONVERT(semitones_to_multiplier, "semitones_to_multiplier", "Semitone to Frequency Multiplier",
                 "Conversions", "Converts a number of semitones to the corresponding frequency multiplier.",
                 kSemitoneIn, kMultiplierOut),
    AGES_CONVERT(multiplier_to_semitones, "multiplier_to_semitones", "Frequency Multiplier to Semitone",
                 "Conversions", "Converts a frequency multiplier to the corresponding difference in semitones.",
                 kMultiplierIn, kSemitoneOut),
    AGES_CONVERT(q_to_bandwidth, "q_to_bandwidth", "Filter Q To Bandwidth", "Math",
                 "Converts Filter Q To Bandwidth.", kQIn, kBandwidthOut),
    {"ages.convert.linear_to_log_frequency", "ages.convert.linear_to_log_frequency", "", "Linear To Log Frequency",
     "Math", "Converts a linear space input value to log-frequency space.", 1, 0, 1, 16, kLogFrequencyIn, 5, 1,
     kLogFrequencyOut, log_frequency_state_size, log_frequency_init, log_frequency_execute, log_frequency_reset,
     nullptr, nullptr},
};

} // namespace gen
} // namespace ag
} // namespace ages
