// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Song registry and the queries over a registered song.
#include "src/context.hpp"

namespace ages {
namespace mus {
namespace {

// The file's last tick rounded up to a bar, unless the desc fixes the length.
int32_t song_length(const MidiSong& midi, int32_t length_bars, bool has_file)
{
    if (length_bars > 0) {
        const double tick = midi.bars.tick_at(midi.bars.start_bar() + length_bars, 1.0);
        return tick < (double)kMaxTick ? (int32_t)tick : kMaxTick;
    }
    if (!has_file) return 0;
    const BarPosition last = midi.bars.position((double)midi.last_tick);
    if (midi.last_tick > 0 && last.bar_tick == midi.last_tick) return midi.last_tick;
    return last.bar_tick + last.ticks_per_bar;
}

// The tick at or before a fractional position; positions a rounding error below
// a tick count as on it.
int32_t whole_tick(double tick)
{
    const double nudged = tick + 1.0e-6;
    int32_t n = (int32_t)nudged;
    if ((double)n > nudged) --n;
    return n;
}

// Index of the marker in force at `tick`, -1 before the first.
int32_t marker_at(const Array<SongMarker>& list, int32_t tick)
{
    uint32_t lo = 0, hi = list.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (list[mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    return (int32_t)lo - 1;
}

}  // namespace

void SongRegistry::init(Host host)
{
    host_ = host;
    index_.init(host);
    songs_.init(host);
}

void SongRegistry::shutdown()
{
    for (Song* song : songs_) host_.destroy(song);
    songs_.reset();
    index_.clear();
}

Song* SongRegistry::find(uint64_t id) const
{
    uint32_t i;
    return index_.find(id, &i) ? songs_[i] : nullptr;
}

ages_result SongRegistry::add(uint64_t id, const ages_mus_song_desc& desc)
{
    if (id == 0) return AGES_ERR_INVALID_ARG;
    Song* old = find(id);
    if (old && __atomic_load_n(&old->holds, __ATOMIC_ACQUIRE)) return AGES_ERR_STATE;
    if (!old && songs_.size() >= AGES_MUS_MAX_SONGS) return AGES_ERR_OUT_OF_MEMORY;

    MidiDefaults defaults;
    if (desc.default_bpm != 0.0f) {
        if (!(desc.default_bpm >= kMinBpm && desc.default_bpm <= kMaxBpm)) return AGES_ERR_INVALID_ARG;
        defaults.us_per_quarter = bpm_to_us_per_quarter(desc.default_bpm);
    }
    if (desc.default_numerator) defaults.numerator = desc.default_numerator;
    if (desc.default_denominator) defaults.denominator = desc.default_denominator;
    const int32_t num = defaults.numerator, den = defaults.denominator;
    if (num < 1 || num > kMaxNumerator || den < 1 || den > kMaxDenominator || (den & (den - 1)) != 0)
        return AGES_ERR_INVALID_ARG;
    if (desc.count_in_bars < 0 || desc.count_in_bars > 1024 || desc.length_bars < 0 || desc.length_bars > 1000000)
        return AGES_ERR_INVALID_ARG;

    Song* song = host_.create<Song>();
    if (!song) return AGES_ERR_OUT_OF_MEMORY;
    song->id = id;
    song->flags = desc.flags;
    song->midi.init(host_);

    const bool has_file = desc.midi != nullptr;
    ages_result result = AGES_OK;
    if (has_file) {
        const char* error = "";
        result = read_midi_file(host_, desc.midi, desc.midi_bytes, defaults, song->midi, &error);
        if (result != AGES_OK)
            host_.logf(AGES_LOG_ERROR, "music", "song %llu: %s", (unsigned long long)id, error);
    } else if (!song->midi.strings.push('\0') || !song->midi.tempo.finalize(defaults.us_per_quarter) ||
               !song->midi.bars.finalize(num, den)) {
        result = AGES_ERR_OUT_OF_MEMORY;
    }

    if (result == AGES_OK) {
        song->midi.bars.set_start_bar(1 - desc.count_in_bars);
        song->length_ticks = song_length(song->midi, desc.length_bars, has_file);
        if (old) {
            uint32_t i = 0;
            index_.find(id, &i);
            songs_[i] = song;
            host_.destroy(old);
            return AGES_OK;
        }
        if (songs_.push(song)) {
            if (index_.set(id, songs_.size() - 1)) return AGES_OK;
            songs_.pop();
        }
        result = AGES_ERR_OUT_OF_MEMORY;
    }
    host_.destroy(song);
    return result;
}

ages_result SongRegistry::remove(uint64_t id)
{
    uint32_t i;
    if (!index_.find(id, &i)) return AGES_ERR_NOT_FOUND;
    Song* song = songs_[i];
    if (__atomic_load_n(&song->holds, __ATOMIC_ACQUIRE)) return AGES_ERR_STATE;
    index_.erase(id);
    songs_.remove_swap(i);
    if (i < songs_.size()) index_.set(songs_[i]->id, i);  // overwrites, so cannot fail
    host_.destroy(song);
    return AGES_OK;
}

ages_result song_info(const Song& song, ages_mus_song_info* out)
{
    if (!out || out->size < sizeof *out || out->version < AGES_MUS_SONG_INFO_VERSION) return AGES_ERR_INVALID_ARG;
    const MidiSong& m = song.midi;
    out->length_ticks = song.length_ticks;
    out->length_bars = song.length_ticks
        ? (float)(m.bars.position((double)song.length_ticks).bar - m.bars.start_bar())
        : 0.0f;
    out->length_ms = song.length_ticks ? m.tempo.tick_to_ms((double)song.length_ticks) : 0.0;
    out->initial_bpm = m.tempo.bpm_at(0.0);
    out->numerator = m.bars.point(0).numerator;
    out->denominator = m.bars.point(0).denominator;
    out->track_count = m.tracks.size();
    out->section_count = m.sections.size();
    out->chord_count = m.chords.size();
    out->tempo_count = m.tempo.size();
    out->signature_count = m.bars.size();
    out->text_count = m.texts.size();
    out->beat_count = m.beats.size();
    return AGES_OK;
}

ages_result song_tracks(const Song& song, uint32_t first, uint32_t count, ages_mus_track_info* out,
                        uint32_t* out_total)
{
    if (!out_total || (count && !out)) return AGES_ERR_INVALID_ARG;
    const uint32_t total = song.midi.tracks.size();
    *out_total = total;
    for (uint32_t i = 0; i < count && first < total && i < total - first; ++i) {
        const MidiTrack& t = song.midi.tracks[first + i];
        out[i] = ages_mus_track_info{song.midi.string(t.name), t.note_count, t.channel_mask, t.min_note, t.max_note};
    }
    return AGES_OK;
}

ages_result song_markers(const Song& song, int32_t kind, uint32_t first, uint32_t count, ages_mus_marker* out,
                         uint32_t* out_total)
{
    if (!out_total || (count && !out)) return AGES_ERR_INVALID_ARG;
    const MidiSong& m = song.midi;
    const Array<SongMarker>* list = nullptr;
    uint32_t total = 0;
    switch (kind) {
    case AGES_MUS_MARKER_SECTION: list = &m.sections; break;
    case AGES_MUS_MARKER_CHORD: list = &m.chords; break;
    case AGES_MUS_MARKER_TEXT: list = &m.texts; break;
    case AGES_MUS_MARKER_TEMPO: total = m.tempo.size(); break;
    case AGES_MUS_MARKER_SIGNATURE: total = m.bars.size(); break;
    default: return AGES_ERR_INVALID_ARG;
    }
    if (list) total = list->size();
    *out_total = total;
    for (uint32_t i = 0; i < count && first < total && i < total - first; ++i) {
        const uint32_t at = first + i;
        ages_mus_marker marker = {};
        marker.kind = kind;
        marker.name = "";
        if (list) {
            marker.tick = (*list)[at].tick;
            marker.name = m.string((*list)[at].name);
            // Sections and chords last until the next one or the end.
            if (kind != AGES_MUS_MARKER_TEXT) {
                const int32_t end = at + 1 < total ? (*list)[at + 1].tick : song.length_ticks;
                marker.length_ticks = end > marker.tick ? end - marker.tick : 0;
            }
        } else if (kind == AGES_MUS_MARKER_TEMPO) {
            marker.tick = m.tempo.point(at).tick;
            marker.bpm = us_per_quarter_to_bpm(m.tempo.point(at).us_per_quarter);
        } else {
            marker.tick = m.bars.point(at).tick;
            marker.numerator = m.bars.point(at).numerator;
            marker.denominator = m.bars.point(at).denominator;
        }
        marker.ms = m.tempo.tick_to_ms((double)marker.tick);
        out[i] = marker;
    }
    return AGES_OK;
}

ages_result song_convert(const Song& song, const ages_mus_position* positions, uint32_t count, ages_mus_time* out)
{
    if (count && (!positions || !out)) return AGES_ERR_INVALID_ARG;
    const MidiSong& m = song.midi;
    ages_result first_error = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_mus_position& p = positions[i];
        double tick = 0.0;
        bool ok = p.value >= -1.0e12 && p.value <= 1.0e12;  // false for NaN
        if (ok) {
            switch (p.unit) {
            case AGES_MUS_UNIT_TICK: tick = p.value; break;
            case AGES_MUS_UNIT_MS: tick = m.tempo.ms_to_tick(p.value); break;
            case AGES_MUS_UNIT_BAR_BEAT: tick = m.bars.tick_at(p.bar, p.value); break;
            case AGES_MUS_UNIT_SECTION:
                ok = p.bar >= 0 && (uint32_t)p.bar < m.sections.size();
                if (ok) tick = m.sections[(uint32_t)p.bar].tick;
                break;
            default: ok = false; break;
            }
        }
        ok = ok && tick >= -(double)kMaxTick && tick <= (double)kMaxTick;
        if (!ok) {
            out[i] = ages_mus_time{0, 0, 0.0f, -1, 0.0};
            if (first_error == AGES_OK) first_error = AGES_ERR_INVALID_ARG;
            continue;
        }
        const int32_t whole = whole_tick(tick);
        const BarPosition pos = m.bars.position(tick + 1.0e-6);
        out[i].tick = whole;
        out[i].bar = pos.bar;
        out[i].beat = (float)pos.beat;
        out[i].section = marker_at(m.sections, whole);
        out[i].ms = m.tempo.tick_to_ms(tick);
    }
    return first_error;
}

}  // namespace mus
}  // namespace ages
