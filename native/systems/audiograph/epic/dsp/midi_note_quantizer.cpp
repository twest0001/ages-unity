// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/MidiNoteQuantizer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see midi_note_quantizer.hpp.
#include "epic/dsp/midi_note_quantizer.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

struct ScaleSet {
    int32_t num_degrees;
    int32_t num_chord_tones;
    float degrees[12];
    float chord_tones[6];
};

// In MusicalScale order.
constexpr ScaleSet kScales[] = {
    {7, 4, {0, 2, 4, 5, 7, 9, 11}, {0, 4, 7, 11}}, // Major
    {7, 4, {0, 2, 3, 5, 7, 9, 10}, {0, 3, 7, 10}}, // Minor_Dorian
    {7, 4, {0, 1, 3, 5, 7, 8, 10}, {0, 3, 7, 10}}, // Phrygian
    {7, 4, {0, 2, 4, 6, 7, 9, 11}, {0, 4, 7, 11}}, // Lydian
    {7, 4, {0, 2, 4, 5, 7, 9, 10}, {0, 4, 7, 10}}, // Dominant7th_Mixolydian
    {7, 4, {0, 2, 3, 5, 7, 8, 10}, {0, 3, 7, 10}}, // NaturalMinor_Aeolian
    {7, 4, {0, 1, 3, 5, 6, 8, 10}, {0, 3, 6, 10}}, // HalfDiminished_Locrian
    {12, 6, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0, 2, 4, 6, 8, 10}}, // Chromatic
    {6, 4, {0, 2, 4, 6, 8, 10}, {0, 4, 6, 10}}, // WholeTone
    {7, 4, {0, 1, 3, 4, 6, 8, 10}, {0, 3, 6, 10}}, // DiminishedWholeTone
    {5, 3, {0, 2, 4, 7, 9}, {0, 4, 7}}, // MajorPentatonic
    {5, 4, {0, 3, 5, 7, 10}, {0, 3, 7, 10}}, // MinorPentatonic
    {6, 4, {0, 3, 5, 6, 7, 10}, {0, 3, 7, 10}}, // Blues
    {8, 4, {0, 2, 4, 6, 7, 8, 9, 11}, {0, 4, 7, 11}}, // Bebop_Major
    {8, 4, {0, 2, 3, 5, 7, 8, 9, 11}, {0, 3, 7, 10}}, // Bebop_Minor
    {8, 4, {0, 2, 3, 5, 7, 8, 9, 11}, {0, 3, 7, 11}}, // Bebop_MinorNumber2
    {8, 4, {0, 2, 4, 5, 7, 9, 10, 11}, {0, 4, 7, 11}}, // Bebop_Dominant
    {7, 4, {0, 2, 4, 5, 7, 8, 11}, {0, 4, 7, 11}}, // HarmonicMajor
    {7, 4, {0, 2, 3, 5, 7, 8, 11}, {0, 3, 7, 11}}, // HarmonicMinor
    {7, 4, {0, 2, 3, 5, 7, 9, 11}, {0, 3, 7, 11}}, // MelodicMinor
    {7, 4, {0, 3, 4, 6, 7, 9, 11}, {0, 4, 7, 11}}, // SixthModeOfHarmonicMinor
    {7, 4, {0, 2, 4, 6, 8, 9, 11}, {0, 4, 8, 11}}, // LydianAugmented
    {7, 4, {0, 2, 4, 6, 7, 9, 10}, {0, 4, 7, 10}}, // LydianDominant
    {6, 4, {0, 3, 4, 7, 8, 11}, {0, 4, 8, 11}}, // Augmented
    {8, 4, {0, 2, 3, 5, 6, 8, 9, 11}, {0, 3, 6, 9}}, // Diminished
    {8, 4, {0, 1, 3, 4, 6, 7, 9, 10}, {0, 4, 7, 10}}, // Diminished_BeginWithHalfStep
    {8, 4, {0, 2, 3, 5, 6, 8, 9, 11}, {0, 3, 6, 11}}, // Diminished_BeginWithWholeStep
    {7, 4, {0, 2, 3, 5, 6, 8, 10}, {0, 3, 6, 10}}, // HalfDiminished_LocrianNumber2
    {7, 4, {0, 1, 4, 5, 7, 8, 10}, {0, 4, 7, 10}}, // Spanish_or_Jewish
    {7, 4, {0, 2, 4, 5, 7, 8, 10}, {0, 4, 7, 10}}, // Hindu
};
static_assert((int)(sizeof(kScales) / sizeof(kScales[0])) == (int)MusicalScale::Count, "one set per scale");

float quantize_to_degree(float value, const float* degrees, int32_t num_degrees, float range = 12.0f)
{
    if (!num_degrees) return value;
    float quantized = range;
    float min_delta = abs_of(value - range);
    for (int32_t i = 0; i < num_degrees; ++i) {
        const float delta = abs_of(value - degrees[i]);
        if (delta < min_delta) {
            min_delta = delta;
            quantized = degrees[i];
        }
    }
    return quantized;
}

} // namespace

const float* scale_degree_set(MusicalScale scale, bool chord_tones_only, int32_t* count)
{
    int32_t index = (int32_t)scale;
    if (index < 0 || index >= (int32_t)MusicalScale::Count) index = 0;
    const ScaleSet& set = kScales[index];
    if (chord_tones_only && set.num_chord_tones) {
        *count = set.num_chord_tones;
        return set.chord_tones;
    }
    *count = set.num_degrees;
    return set.degrees;
}

float quantize_midi_note(float note, float root, MusicalScale scale, bool chord_tones_only)
{
    int32_t count = 0;
    const float* degrees = scale_degree_set(scale, chord_tones_only, &count);
    return quantize_midi_note(note, root, degrees, count);
}

float quantize_midi_note(float note, float root, const float* degrees, int32_t num_degrees, float semitone_scale_range)
{
    const float delta = (note - root);
    const float clamped_range = max_of(semitone_scale_range, 1.0f);
    const float octave = floor_of(delta / clamped_range);
    const float to_quantize = delta - (semitone_scale_range * octave);
    // As in 5.9, the quantizer itself always uses the 12-semitone default range.
    const float quantized = quantize_to_degree(to_quantize, degrees, num_degrees);
    return (semitone_scale_range * octave + quantized) + root;
}

} // namespace dsp
} // namespace ag
} // namespace ages
