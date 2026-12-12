// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/MidiNoteQuantizer.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The static TMap of TArray scale-degree sets is a constexpr table.
//  - TArrayView -> pointer + count.
#ifndef AGES_AG_EPIC_DSP_MIDI_NOTE_QUANTIZER_HPP
#define AGES_AG_EPIC_DSP_MIDI_NOTE_QUANTIZER_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

enum class MusicalScale : int32_t {
    Major,
    Minor_Dorian,
    Phrygian,
    Lydian,
    Dominant7th_Mixolydian,
    NaturalMinor_Aeolian,
    HalfDiminished_Locrian,
    Chromatic,
    WholeTone,
    DiminishedWholeTone,
    MajorPentatonic,
    MinorPentatonic,
    Blues,
    Bebop_Major,
    Bebop_Minor,
    Bebop_MinorNumber2,
    Bebop_Dominant,
    HarmonicMajor,
    HarmonicMinor,
    MelodicMinor,
    SixthModeOfHarmonicMinor,
    LydianAugmented,
    LydianDominant,
    Augmented,
    Diminished,
    Diminished_BeginWithHalfStep,
    Diminished_BeginWithWholeStep,
    HalfDiminished_LocrianNumber2,
    Spanish_or_Jewish,
    Hindu,
    Count
};

// Semitone offsets of a scale (or only its chord tones). `*count` gets the length.
const float* scale_degree_set(MusicalScale scale, bool chord_tones_only, int32_t* count);
float quantize_midi_note(float note, float root, MusicalScale scale, bool chord_tones_only = false);
float quantize_midi_note(float note, float root, const float* degrees, int32_t num_degrees, float semitone_scale_range = 12.0f);

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
