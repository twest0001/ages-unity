// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMidi/Private/HarmonixMidi/{MidiReader,SongMapReceiver}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: one pass over a memory block with every read bounds-checked; any
// ticks-per-quarter value is accepted; unknown meta events are skipped; text is
// kept as bytes; a first tempo or signature after tick 0 follows a default one;
// no UObjects or engine containers.
#include "epic/midi/midi_reader.hpp"

#include <string.h>

namespace ages {
namespace mus {
namespace {

enum class TrackKind { Other, Beat, Section, Chord };

constexpr uint8_t kStrongBeatPitch = 12;
constexpr uint8_t kNormalBeatPitch = 13;

struct Cursor {
    const uint8_t* p;
    const uint8_t* end;

    uint64_t left() const { return (uint64_t)(end - p); }
    bool u8(uint8_t& out)
    {
        if (p >= end) return false;
        out = *p++;
        return true;
    }
    bool be16(uint32_t& out)
    {
        if (left() < 2) return false;
        out = ((uint32_t)p[0] << 8) | p[1];
        p += 2;
        return true;
    }
    bool be32(uint32_t& out)
    {
        if (left() < 4) return false;
        out = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        p += 4;
        return true;
    }
    // Variable-length quantity, at most 4 bytes.
    bool var(uint32_t& out)
    {
        out = 0;
        for (int i = 0; i < 4; ++i) {
            uint8_t b;
            if (!u8(b)) return false;
            out = (out << 7) | (b & 0x7Fu);
            if (!(b & 0x80u)) return true;
        }
        return false;
    }
    bool skip(uint64_t n)
    {
        if (left() < n) return false;
        p += n;
        return true;
    }
};

// Order of events that share a tick: note-offs first, note-ons last.
int rank(uint8_t status)
{
    switch (status & 0xF0) {
    case 0x80: return 1;
    case 0xB0: return 2;
    case 0xC0: return 3;
    case 0xD0: return 4;
    case 0xE0: return 5;
    case 0xA0: return 6;
    case 0x90: return 7;
    default: return 8;
    }
}

struct Reader {
    MidiSong& song;
    Host host;
    MidiDefaults defaults;
    Array<MidiEvent> scratch;
    // Only the first BEAT, SECTION and CHORD track counts.
    bool have_beats = false, have_sections = false, have_chords = false;
    const char* error = nullptr;
    ages_result code = AGES_ERR_CORRUPT_DATA;

    Reader(MidiSong& s, Host h) : song(s), host(h) { scratch.init(h); }

    bool fail(const char* message)
    {
        error = message;
        return false;
    }
    bool oom()
    {
        code = AGES_ERR_OUT_OF_MEMORY;
        return fail("out of memory");
    }

    bool add_string(const uint8_t* bytes, uint32_t length, uint32_t& out)
    {
        uint32_t n = 0;
        while (n < length && bytes[n]) ++n;
        out = 0;
        if (n == 0) return true;
        if (song.strings.size() + n + 1 > kMaxStringPool) return fail("too much text");
        out = song.strings.size();
        if (!song.strings.append(reinterpret_cast<const char*>(bytes), n) || !song.strings.push('\0')) return oom();
        return true;
    }

    // Stable sort by rank of each run of events that share a tick. Linear in the
    // event count, whatever the file holds.
    bool sort_same_tick(uint32_t first)
    {
        const uint32_t size = song.events.size();
        uint32_t start = first;
        while (start < size) {
            uint32_t end = start + 1;
            bool sorted = true;
            while (end < size && song.events[end].tick == song.events[start].tick) {
                if (rank(song.events[end - 1].status) > rank(song.events[end].status)) sorted = false;
                ++end;
            }
            if (!sorted) {
                scratch.clear();
                if (!scratch.append(song.events.data() + start, end - start)) return oom();
                uint32_t at = start;
                for (int r = 1; r <= 8; ++r)
                    for (const MidiEvent& e : scratch)
                        if (rank(e.status) == r) song.events[at++] = e;
            }
            start = end;
        }
        return true;
    }

    // Stable merge sort: text markers come from any track.
    bool sort_markers(Array<SongMarker>& list)
    {
        const uint32_t n = list.size();
        Array<SongMarker> other;
        other.init(host);
        if (!other.resize(n)) return oom();
        SongMarker* src = list.data();
        SongMarker* dst = other.data();
        for (uint32_t width = 1; width < n; width *= 2) {
            for (uint32_t lo = 0; lo < n; lo += 2 * width) {
                const uint32_t mid = lo + width < n ? lo + width : n;
                const uint32_t hi = mid + width < n ? mid + width : n;
                uint32_t i = lo, j = mid;
                for (uint32_t k = lo; k < hi; ++k)
                    dst[k] = (i < mid && (j >= hi || src[i].tick <= src[j].tick)) ? src[i++] : src[j++];
            }
            SongMarker* swap = src;
            src = dst;
            dst = swap;
        }
        if (n && src != list.data()) memcpy(list.data(), src, (size_t)n * sizeof(SongMarker));
        return true;
    }

    bool marker(Array<SongMarker>& list, int32_t tick, uint32_t name)
    {
        if (list.size() >= kMaxMarkers) return fail("too many markers");
        return list.push(SongMarker{tick, name}) || oom();
    }

    bool beat(int32_t tick, uint8_t pitch)
    {
        if (song.beats.size() >= kMaxMarkers) return fail("too many beats");
        int32_t type = kBeatNormal;
        if (pitch == kStrongBeatPitch) {
            const BarPosition pos = song.bars.position((double)tick);
            type = tick == pos.bar_tick ? kBeatDownbeat : kBeatStrong;
        }
        return song.beats.push(BeatPoint{tick, type}) || oom();
    }

    // One track chunk. In a format 0 file the single chunk fills two tracks:
    // `index` takes the channel messages and text, the conductor (track 0)
    // already exists.
    bool track(Cursor c, uint32_t index, uint32_t tpq)
    {
        MidiTrack t = {};
        t.first_event = song.events.size();
        t.min_note = 127;
        TrackKind kind = TrackKind::Other;
        uint64_t file_tick = 0;
        int32_t tick = 0;
        uint8_t running = 0;
        bool ended = false;

        while (!ended) {
            uint32_t delta;
            if (!c.var(delta)) return fail("track has no end-of-track event");
            file_tick += delta;
            const uint64_t scaled = file_tick * AGES_MUS_TICKS_PER_QUARTER / tpq;
            if (scaled > (uint64_t)kMaxTick) return fail("song is too long");
            tick = (int32_t)scaled;
            if (tick > song.last_tick) song.last_tick = tick;

            uint8_t byte;
            if (!c.u8(byte)) return fail("truncated event");

            if (byte == 0xF0 || byte == 0xF7) { // system exclusive
                uint32_t length;
                if (!c.var(length) || !c.skip(length)) return fail("truncated system exclusive event");
                continue;
            }
            if (byte == 0xFF) { // meta
                uint8_t type;
                uint32_t length;
                if (!c.u8(type) || !c.var(length) || c.left() < length) return fail("truncated meta event");
                const uint8_t* body = c.p;
                c.p += length;
                const uint32_t kept = length < kMaxTextBytes ? length : kMaxTextBytes;
                switch (type) {
                case 0x01: // text
                case 0x05: // lyric
                case 0x06: // marker
                case 0x07: { // cue point
                    uint32_t name;
                    if (!add_string(body, kept, name)) return false;
                    if (kind == TrackKind::Section && type == 0x01) {
                        if (!marker(song.sections, tick, name)) return false;
                    } else if (kind == TrackKind::Chord && type == 0x01) {
                        if (!marker(song.chords, tick, name)) return false;
                    } else if (!marker(song.texts, tick, name)) {
                        return false;
                    }
                    break;
                }
                case 0x03: { // track name
                    if (t.name) break;
                    if (!add_string(body, kept, t.name)) return false;
                    const char* name = song.string(t.name);
                    if (!have_beats && (!strcmp(name, "BEAT") || !strcmp(name, "PULSE"))) {
                        kind = TrackKind::Beat;
                        have_beats = true;
                    } else if (!have_sections && (!strcmp(name, "SECTION") || !strcmp(name, "SECTIONS"))) {
                        kind = TrackKind::Section;
                        have_sections = true;
                    } else if (!have_chords && (!strcmp(name, "CHORD") || !strcmp(name, "CHORDS"))) {
                        kind = TrackKind::Chord;
                        have_chords = true;
                    }
                    break;
                }
                case 0x2F: // end of track
                    ended = true;
                    break;
                case 0x51: { // tempo
                    if (length < 3) return fail("short tempo event");
                    const int32_t us = (int32_t)(((uint32_t)body[0] << 16) | ((uint32_t)body[1] << 8) | body[2]);
                    if (!song.tempo.add(tick, us)) return fail("bad or out of order tempo");
                    break;
                }
                case 0x58: { // time signature
                    if (length < 2 || body[1] > 6) return fail("bad time signature");
                    if (!song.bars.add_at_tick(tick, body[0], 1 << body[1]))
                        return fail("bad or overlapping time signature");
                    break;
                }
                default: break;
                }
                continue;
            }

            uint8_t status = 0, data1 = 0, data2 = 0;
            if (byte & 0x80) {
                if (byte >= 0xF0) return fail("unexpected system message");
                status = running = byte;
                if (!c.u8(data1)) return fail("truncated event");
            } else {
                status = running;
                data1 = byte;
                if (!status) return fail("data byte without status");
            }
            const uint8_t type = status & 0xF0;
            if (type != 0xC0 && type != 0xD0 && !c.u8(data2)) return fail("truncated event");
            if ((data1 | data2) & 0x80) return fail("bad data byte");
            if (type == 0x90 && data2 == 0) status = (uint8_t)(0x80 | (status & 0x0F));

            if (kind == TrackKind::Beat && (status & 0xF0) == 0x90 &&
                (data1 == kStrongBeatPitch || data1 == kNormalBeatPitch) && !beat(tick, data1))
                return false;

            if (song.events.size() >= kMaxEvents) return fail("too many events");
            if (!song.events.push(MidiEvent{tick, status, data1, data2, 0})) return oom();
            if ((status & 0xF0) == 0x90) {
                ++t.note_count;
                t.channel_mask |= 1u << (status & 0x0F);
                if (data1 < t.min_note) t.min_note = data1;
                if (data1 > t.max_note) t.max_note = data1;
            }
        }

        if (!sort_same_tick(t.first_event)) return false;
        t.event_count = song.events.size() - t.first_event;
        if (t.note_count == 0) t.min_note = 0;
        if (!t.name && index == 0 && !add_string(reinterpret_cast<const uint8_t*>("Conductor"), 9, t.name)) return false;
        if (!song.tracks.push(t)) return oom();
        return true;
    }

    bool file(const void* data, uint64_t size)
    {
        if (!data || size > AGES_MUS_MAX_SONG_BYTES) return fail("no data or file too large");
        Cursor c{static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size};
        uint32_t id, length, format, count, division;
        if (!c.be32(id) || !c.be32(length) || id != 0x4D546864u || length != 6) return fail("bad file header");
        if (!c.be16(format) || !c.be16(count) || !c.be16(division)) return fail("truncated file header");
        if (format > 1) return fail("only format 0 and 1 are supported");
        if (count == 0 || count > kMaxFileTracks || (format == 0 && count != 1)) return fail("bad track count");
        if (division == 0 || (division & 0x8000u)) return fail("SMPTE or zero time division");
        if (!song.strings.push('\0')) return oom();

        if (format == 0) {
            MidiTrack conductor = {};
            if (!add_string(reinterpret_cast<const uint8_t*>("Conductor"), 9, conductor.name)) return false;
            if (!song.tracks.push(conductor)) return oom();
        }
        for (uint32_t i = 0; i < count; ++i) {
            if (!c.be32(id) || !c.be32(length) || id != 0x4D54726Bu || c.left() < length)
                return fail("bad track header");
            const Cursor body{c.p, c.p + length};
            c.p += length;
            if (!track(body, format == 0 ? 1u : i, division)) return false;
        }
        if (!song.tempo.finalize(defaults.us_per_quarter) ||
            !song.bars.finalize(defaults.numerator, defaults.denominator))
            return oom();
        if (!sort_markers(song.texts)) return false;
        return true;
    }
};

}  // namespace

void MidiSong::init(Host host)
{
    tempo.init(host);
    bars.init(host);
    tracks.init(host);
    events.init(host);
    strings.init(host);
    sections.init(host);
    chords.init(host);
    texts.init(host);
    beats.init(host);
    last_tick = 0;
}

ages_result read_midi_file(Host host, const void* data, uint64_t size, const MidiDefaults& defaults,
                           MidiSong& song, const char** error)
{
    Reader reader(song, host);
    reader.defaults = defaults;
    const bool ok = reader.file(data, size);
    if (error) *error = ok ? "" : reader.error;
    return ok ? AGES_OK : reader.code;
}

}  // namespace mus
}  // namespace ages
