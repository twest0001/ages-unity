// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundMidiNoteQuantizerNode.cpp,
//           MetasoundMidiScaleToArrayNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become op functions. Both compute every block instead of
//    only when an input moved.
//  - The sorted copy of the scale lives in state sized from the input array.
//  - The quantizer is the track B port; names are ours.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/midi_note_quantizer.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

// ---- note quantizer --------------------------------------------------------------------------
enum { kNoteIn, kRootNote, kScaleRange, kDegrees };

struct QuantizeState {
    struct Args {
        uint32_t capacity;
    };
    Args args;
    Rel<float> sorted;
    void build(Carver& carver) { sorted = carver.take<float>(args.capacity); }
};

QuantizeState::Args quantize_args(const OpCreate& create)
{
    return {static_cast<const ArrayHeader*>(create.inputs[kDegrees])->capacity};
}
uint64_t quantize_state_size(const OpCreate& create)
{
    return build_state<QuantizeState>(nullptr, quantize_args(create));
}
void quantize_execute(const OpContext& ctx)
{
    QuantizeState& s = state_of<QuantizeState>(ctx);
    const ArrayHeader& scale = *static_cast<const ArrayHeader*>(ctx.inputs[kDegrees]);
    const float note = float_in(ctx.inputs, kNoteIn);
    if (!scale.count) {
        float_out(ctx, 0) = note;
        return;
    }
    float* sorted = s.sorted.get(&s);
    const uint32_t count = scale.count < s.sorted.count ? scale.count : s.sorted.count;
    // Insertion sort: scales are short and nearly always already in order.
    for (uint32_t i = 0; i < count; ++i) {
        const float value = scale.data<float>()[i];
        uint32_t at = i;
        for (; at > 0 && sorted[at - 1] > value; --at) sorted[at] = sorted[at - 1];
        sorted[at] = value;
    }
    float_out(ctx, 0) = dsp::quantize_midi_note(
        dsp::clamp_of(note, -1e12f, 1e12f), dsp::clamp_of(float_in(ctx.inputs, kRootNote), 0.0f, 1e12f), sorted,
        (int32_t)count, dsp::max_of(float_in(ctx.inputs, kScaleRange), 1.0f));
}
ages_result quantize_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<QuantizeState>(ctx.state, quantize_args(create));
    quantize_execute(ctx);
    return AGES_OK;
}
void quantize_reset(const OpContext& ctx)
{
    const QuantizeState::Args args = state_of<QuantizeState>(ctx).args;
    build_state<QuantizeState>(ctx.state, args);
    quantize_execute(ctx);
}

// ---- scale to note array ---------------------------------------------------------------------
void scale_to_notes(const OpContext& ctx)
{
    int32_t scale = int_in(ctx.inputs, 0);
    if (scale < 0 || scale >= (int32_t)dsp::MusicalScale::Count) scale = 0;
    int32_t count = 0;
    const float* degrees = dsp::scale_degree_set((dsp::MusicalScale)scale, bool_in(ctx.inputs, 1), &count);
    ArrayHeader& out = *static_cast<ArrayHeader*>(ctx.outputs[0]);
    const uint32_t n = (uint32_t)count < out.capacity ? (uint32_t)count : out.capacity;
    for (uint32_t i = 0; i < n; ++i) out.data<float>()[i] = degrees[i];
    for (uint32_t i = n; i < out.count; ++i) out.data<float>()[i] = 0.0f;
    out.count = n;
}

// ---- vertex data -----------------------------------------------------------------------------
constexpr OpVertex kQuantizeIn[] = {
    float_vertex("Note In", "Midi Note to quantize", 60.0f),
    float_vertex("Root Note",
                 "Midi note to treat as the Root (e.g. where 0.0 = C, 1.0 = Db/C#, etc). Values are clamped to "
                 "positive values.",
                 0.0f),
    float_vertex("Scale Range In",
                 "The number of semitones in the scale. E.g. a regular diatonic scale will be 12 semitones. Exotic "
                 "scales could be something else.",
                 12.0f),
    vertex("Scale Degrees",
           "Set of notes in ascending order, represeting half steps starting at 0.0f meaning the Root Note. Scale "
           "degrees should be the notes in a scale that not including the octave. Can be the output of the Scale To "
           "Note Array node.",
           AGES_AG_TYPE_ARRAY | AGES_AG_TYPE_FLOAT),
};
constexpr OpVertex kQuantizeOut[] = {vertex("Note Out", "Quantized Note", AGES_AG_TYPE_FLOAT)};

constexpr OpVertex kScaleIn[] = {
    enum_vertex("Scale Degrees", "Select scale preset", "ages.enum.musical_scale", 0),
    bool_vertex("Chord Tones Only",
                "If true, will only return a subset of the scale represeting chord tones. (i.e. scale degrees "
                "1,3,5,7). Will not include chord extensions (i.e. 9, 11, 13).",
                false),
};
constexpr OpVertex kScaleOut[] = {
    vertex("Scale Array Out",
           "Array represeting the scale as semitones above the root starting at 0.0. The scale only includes one "
           "octave and each note only once.",
           AGES_AG_TYPE_ARRAY | AGES_AG_TYPE_FLOAT)};

#define AGES_SCALE(value, name, label) {(int32_t)dsp::MusicalScale::value, 0, name, label}
constexpr EnumEntryDesc kScales[] = {
    AGES_SCALE(Major, "Major", "Major Scale"),
    AGES_SCALE(Minor_Dorian, "Minor_Dorian", "Minor (Dorian)"),
    AGES_SCALE(Phrygian, "Phrygian", "Phrygian "),
    AGES_SCALE(Lydian, "Lydian", "Lydian"),
    AGES_SCALE(Dominant7th_Mixolydian, "Dominant7th_Mixolydian", "Dominant 7th (Mixolydian)"),
    AGES_SCALE(NaturalMinor_Aeolian, "NaturalMinor_Aeolian", "Natural Minor (Aeolian)"),
    AGES_SCALE(HalfDiminished_Locrian, "HalfDiminished_Locrian", "Half Diminished (Locrian)"),
    AGES_SCALE(Chromatic, "Chromatic", "Chromatic"),
    AGES_SCALE(WholeTone, "WholeTone", "Whole-Tone"),
    AGES_SCALE(DiminishedWholeTone, "DiminishedWholeTone", "Diminished Whole-Tone"),
    AGES_SCALE(MajorPentatonic, "MajorPentatonic", "Major Pentatonic "),
    AGES_SCALE(MinorPentatonic, "MinorPentatonic", "Minor Pentatonic "),
    AGES_SCALE(Blues, "Blues", "Blues "),
    AGES_SCALE(Bebop_Major, "Bebop_Major", "Bebop (Major)"),
    AGES_SCALE(Bebop_Minor, "Bebop_Minor", "Bebop (Minor)"),
    AGES_SCALE(Bebop_MinorNumber2, "Bebop_MinorNumber2", "Bebop (Minor) #2"),
    AGES_SCALE(Bebop_Dominant, "Bebop_Dominant", "Bebop (Dominant)"),
    AGES_SCALE(HarmonicMajor, "HarmonicMajor", "Harmonic Major"),
    AGES_SCALE(HarmonicMinor, "HarmonicMinor", "Harmonic Minor "),
    AGES_SCALE(MelodicMinor, "MelodicMinor", "Melodic Minor "),
    AGES_SCALE(SixthModeOfHarmonicMinor, "SixthModeOfHarmonicMinor", "Sixth Mode of Harmonic Minor"),
    AGES_SCALE(LydianAugmented, "LydianAugmented", "Lydian Augmented"),
    AGES_SCALE(LydianDominant, "LydianDominant", "Lydian Dominant "),
    AGES_SCALE(Augmented, "Augmented", "Augmented"),
    AGES_SCALE(Diminished, "Diminished", "Diminished "),
    AGES_SCALE(Diminished_BeginWithHalfStep, "Diminished_BeginWithHalfStep", "Diminished (Begin With Half-Step)"),
    AGES_SCALE(Diminished_BeginWithWholeStep, "Diminished_BeginWithWholeStep",
               "Diminished (Begin With Whole-Step)"),
    AGES_SCALE(HalfDiminished_LocrianNumber2, "HalfDiminished_LocrianNumber2", "Half-Diminished (Locrian #2)"),
    AGES_SCALE(Spanish_or_Jewish, "Spanish_or_Jewish", "Spanish or Jewish Scale"),
    AGES_SCALE(Hindu, "Hindu", "Hindu "),
};
static_assert(sizeof kScales / sizeof kScales[0] == (uint32_t)dsp::MusicalScale::Count, "every scale listed");

} // namespace

const EnumDesc g_music_enums[1] = {{"ages.enum.musical_scale", kScales, count_of(kScales), 0}};

const OpDesc g_music_ops[2] = {
    {"ages.music.note_quantize", "ages.music.note_quantize", "", "MIDI Note Quantizer", "Music",
     "Quantizes a MIDI note to the nearset note that matches provided criteria", 1, 0, 1, 16, kQuantizeIn, 4, 1,
     kQuantizeOut, quantize_state_size, quantize_init, quantize_execute, quantize_reset, nullptr, nullptr},
    computed_op<scale_to_notes>("ages.music.scale_to_notes", "ages.music.scale_to_notes", "",
                                "Scale to Note Array", "Music", "Returns an array represeting the selected scale",
                                kScaleIn, kScaleOut),
};

} // namespace gen
} // namespace ag
} // namespace ages
