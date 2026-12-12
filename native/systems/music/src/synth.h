// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The seam between the player core (track A: maps, clock, sequencing, plugin,
// render loop) and the sound side (track B: samples, instruments, voices,
// stems). Lead-owned: send the lead a diff instead of editing it.
//
// C++17, no exceptions, RTTI, virtuals or std:: containers. Track B implements
// every function here (in epic/sampler/ for ported code, src/ for our own).
#ifndef AGES_MUSIC_SYNTH_H
#define AGES_MUSIC_SYNTH_H

#include <stddef.h>

#include "ages/ages_music.h"

namespace ages {
namespace mus {

struct Bank;        // samples and instruments of one context
struct Sample;      // one registered sample
struct Instrument;  // one registered instrument
struct Synth;       // voices and stems of one player

// ---- bank (MAIN) ------------------------------------------------------------
Bank* bank_create(const ages_host_api* host);
void bank_destroy(Bank* bank);
ages_result bank_sample_register(Bank* bank, uint64_t id, const ages_mus_sample_desc* desc);
ages_result bank_sample_unregister(Bank* bank, uint64_t id);
ages_result bank_instrument_register(Bank* bank, uint64_t id, const ages_mus_instrument_desc* desc);
ages_result bank_instrument_unregister(Bank* bank, uint64_t id);

// A held asset cannot be unregistered (AGES_ERR_STATE). Player core takes a hold
// (MAIN) when it queues a command naming the asset and releases it once nothing
// uses the asset, which may be on the AUDIO thread: the hold count is atomic
// (relaxed add in acquire, release-ordered subtract in release, acquire load
// before unregistering). Null if the id is unknown.
const Instrument* bank_instrument_acquire(Bank* bank, uint64_t id);
void bank_instrument_release(Bank* bank, const Instrument* instrument);
const Sample* bank_sample_acquire(Bank* bank, uint64_t id);
void bank_sample_release(Bank* bank, const Sample* sample);
// The id an asset was registered under (for the state blob). AUDIO safe.
uint64_t bank_instrument_id(const Instrument* instrument);
uint64_t bank_sample_id(const Sample* sample);

// ---- synth ------------------------------------------------------------------
// The player core allocates synth_bytes() (16-byte aligned) at player_create.
// Everything below synth_init is AUDIO safe: no allocation, lock or host call.
// `offset` is a frame offset inside the current block (< AGES_MUS_BLOCK_FRAMES).
size_t synth_bytes(uint32_t max_voices, uint32_t sample_rate);
Synth* synth_init(void* memory, uint32_t max_voices, uint32_t sample_rate, uint64_t seed);

struct NoteOn {
    uint32_t voice_key;   // unique per sounding note; note-off uses the same key
    uint32_t track;       // 0 .. AGES_MUS_MAX_TRACKS + AGES_MUS_MAX_SEQUENCES
    int32_t note;         // already transposed
    int32_t velocity;     // 1..127
    uint32_t offset;
    float bpm;            // effective tempo, for beat-synced LFOs
};

// Synth tracks: song tracks first, then one per pattern slot, then the metronome.
inline constexpr uint32_t kPatternTrack0 = AGES_MUS_MAX_TRACKS;
inline constexpr uint32_t kMetronomeTrack = AGES_MUS_MAX_TRACKS + AGES_MUS_MAX_SEQUENCES;
inline constexpr uint32_t kSynthTracks = kMetronomeTrack + 1u;

void synth_note_on(Synth* synth, const Instrument* instrument, const NoteOn& note);
void synth_note_off(Synth* synth, uint32_t voice_key, uint32_t offset);
// track == AGES_MUS_NONE means every track. hard = fade out in a few ms, ignore release.
void synth_all_notes_off(Synth* synth, uint32_t track, bool hard);
// Drop every voice that uses the instrument (it is being unbound).
void synth_detach(Synth* synth, const Instrument* instrument);
void synth_track_gain(Synth* synth, uint32_t track, float linear, uint32_t ramp_frames);
void synth_pitch_bend(Synth* synth, uint32_t track, float amount);

// source_seconds = start position inside the sample (the song position; a looping
// stem wraps it); flags = AGES_MUS_STEM_LOOP or 0. Replaces what the slot plays
// at once: the old sample is not touched afterwards.
void synth_stem_play(Synth* synth, uint32_t slot, const Sample* sample, double source_seconds, uint32_t offset,
                     uint32_t flags, float linear, uint32_t fade_frames);
void synth_stem_stop(Synth* synth, uint32_t slot, uint32_t offset, uint32_t fade_frames);
void synth_stem_gain(Synth* synth, uint32_t slot, float linear, uint32_t fade_frames);
void synth_stem_seek(Synth* synth, uint32_t slot, double source_seconds);
// The sample a slot still plays (null once silent), so the core can release it.
const Sample* synth_stem_sample(const Synth* synth, uint32_t slot);

// Add AGES_MUS_BLOCK_FRAMES stereo frames (interleaved) into `out`.
void synth_render(Synth* synth, float* out_stereo, float bpm);
uint32_t synth_voice_count(const Synth* synth);
// True while any voice or stem uses the instrument.
bool synth_uses(const Synth* synth, const Instrument* instrument);

// ---- state (MAIN-FENCED) ----------------------------------------------------
// Voices and stems, stored with sample and instrument ids, never pointers.
size_t synth_state_size(const Synth* synth);
void synth_state_write(const Synth* synth, void* out);
// The blob is untrusted. Voices whose asset is not registered are dropped.
ages_result synth_state_read(Synth* synth, const Bank* bank, const void* data, size_t size);
// After a load: drop voices whose instrument is not in `bound` [kSynthTracks] and
// stems that differ from `stems` [AGES_MUS_MAX_STEMS], so nothing sounds an
// asset the player does not hold.
void synth_retain(Synth* synth, const Instrument* const* bound, const Sample* const* stems);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_SYNTH_H
