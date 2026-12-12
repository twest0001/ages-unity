// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMidi/Private/HarmonixMidi/{MidiReader,SongMapReceiver}.cpp,
//           SongMapReceiver.h and Public/HarmonixMidi/MidiReader.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Standard MIDI file (format 0 or 1) to a flat song: events per track, tempo
// and bar maps, section, chord, text and beat markers. The bytes are untrusted.
#ifndef AGES_MUSIC_EPIC_MIDI_READER_HPP
#define AGES_MUSIC_EPIC_MIDI_READER_HPP

#include <stddef.h>
#include <stdint.h>

#include "epic/midi/time_maps.hpp"

namespace ages {
namespace mus {

constexpr uint32_t kMaxFileTracks = 256;
constexpr uint32_t kMaxEvents = 1u << 21;     // channel events per song
constexpr uint32_t kMaxMarkers = 1u << 16;    // each of text, section, chord, beat
constexpr uint32_t kMaxTextBytes = 2048;      // one string
constexpr uint32_t kMaxStringPool = 1u << 22; // all strings
constexpr int32_t kMaxTick = 1 << 29;         // about 4.5 days at 120 bpm

// A channel message. Note-on with velocity 0 is stored as note-off.
struct MidiEvent {
    int32_t tick;
    uint8_t status;
    uint8_t data1;
    uint8_t data2;
    uint8_t pad;
};

struct MidiTrack {
    uint32_t name;        // offset into `strings`
    uint32_t first_event;
    uint32_t event_count;
    uint32_t note_count;
    uint32_t channel_mask;
    int32_t min_note;
    int32_t max_note;
};

struct SongMarker {
    int32_t tick;
    uint32_t name;        // offset into `strings`
};

constexpr int32_t kBeatDownbeat = 0;
constexpr int32_t kBeatStrong = 1;
constexpr int32_t kBeatNormal = 2;

struct BeatPoint {
    int32_t tick;
    int32_t type;         // kBeat*
};

struct MidiSong {
    TempoMap tempo;
    BarMap bars;
    Array<MidiTrack> tracks;
    Array<MidiEvent> events;     // track by track, each in tick order
    Array<char> strings;         // NUL-terminated; offset 0 is ""
    Array<SongMarker> sections;
    Array<SongMarker> chords;
    Array<SongMarker> texts;
    Array<BeatPoint> beats;      // empty: derive beats from `bars`
    int32_t last_tick = 0;

    void init(Host host);
    const char* string(uint32_t offset) const { return strings.data() + offset; }
};

// Used when the file has no tempo or no time signature.
struct MidiDefaults {
    int32_t us_per_quarter = kDefaultUsPerQuarter;
    int32_t numerator = 4;
    int32_t denominator = 4;
};

// `song` is freshly initialised. The maps are finalised with `defaults`.
// `error` points to a static message.
ages_result read_midi_file(Host host, const void* data, uint64_t size, const MidiDefaults& defaults,
                           MidiSong& song, const char** error);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_EPIC_MIDI_READER_HPP
