// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixDsp/Private/HarmonixDsp/FusionSampler/FusionVoicePool.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Voices and stems of one player. The voice stealing order follows the fusion
// sampler's pool (priority, releasing, age; here a higher priority number keeps
// its voice longer). The rest is written to ages_music.h. Envelope, LFO and
// filter are epic/sampler/dsp.hpp. No pitch shifter, time stretch or streaming.
// A stolen voice is cut, not faded; note-off lands on its frame, modulation
// updates once per block.
#include <new>
#include <string.h>

#include "ages/core/rng.hpp"
#include "epic/sampler/dsp.hpp"
#include "src/bank.hpp"

namespace ages {
namespace mus {
namespace {

constexpr uint32_t kNoRelease = 0xFFFFFFFFu;
constexpr uint32_t kOneShotKey = 0xFFFFFFFFu;  // note-off zones: never released by key
constexpr uint32_t kDeclickFrames = 64;
constexpr uint32_t kQuickFrames = 240;         // hard stop

struct Voice {
    const Instrument* instrument;  // null: free
    uint32_t zone;
    uint32_t key;
    uint32_t track;
    int32_t note;
    int32_t velocity;
    uint32_t delay;       // frames of this block before it starts
    uint32_t release_in;  // frames until release, kNoRelease
    uint32_t quick;       // hard stop: frames left, 0 = not stopping
    uint32_t cycle;       // LFO cycles, for RANDOM
    double pos;
    float gain;
    float lfo_phase[2];
    float z[2][2];
    Envelope volume;
    Envelope mod;
};

struct Stem {
    const Sample* sample;  // null: silent
    double pos;
    uint32_t delay;
    uint32_t flags;
    uint32_t stop_in;      // frames until the stop fade begins, kNoRelease
    uint32_t stop_fade;
    float gain;
    float target;
    float step;            // per frame
    uint32_t stopping;
};

struct Track {
    float gain;
    float target;
    float step;
    float bend;
    uint32_t last_zone;
    uint32_t cycle;
};

float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Head for `linear` over `frames`; 0 frames jumps.
void ramp(float& value, float& step, float linear, uint32_t frames)
{
    if (frames == 0) value = linear;
    step = frames ? (linear - value) / (float)frames : 0.0f;
}

float toward(float value, float target, float step)
{
    if (value == target) return value;
    value += step;
    if (step == 0.0f || (step > 0.0f && value >= target) || (step < 0.0f && value <= target)) return target;
    return value;
}

}  // namespace

struct Synth {
    Voice* voices;
    uint32_t max_voices;
    float sample_rate;
    Rng rng;
    Track tracks[kSynthTracks];
    Stem stems[AGES_MUS_MAX_STEMS];
};

namespace {

// The enabled envelope that drives the volume, else a short default.
ages_mus_adsr volume_adsr(const Instrument& in, const ages_mus_zone& zone)
{
    if (zone.flags & AGES_MUS_ZONE_ADSR_OVERRIDE) return zone.adsr;
    for (const ages_mus_adsr& a : in.desc.adsr)
        if ((a.flags & AGES_MUS_MOD_ENABLED) && a.target == AGES_MUS_MOD_VOLUME) return a;
    ages_mus_adsr a = {};
    a.sustain = 1.0f;
    a.release = 0.005f;
    return a;
}

const ages_mus_adsr* mod_adsr(const Instrument& in)
{
    for (const ages_mus_adsr& a : in.desc.adsr)
        if ((a.flags & AGES_MUS_MOD_ENABLED) && a.target != AGES_MUS_MOD_VOLUME) return &a;
    return nullptr;
}

// A free voice, else the least important one the new note may take: lowest
// priority, releasing before held, then oldest.
Voice* take_voice(Synth& s, const Instrument& in, int32_t priority)
{
    uint32_t of_instrument = 0;
    Voice* free_voice = nullptr;
    for (uint32_t i = 0; i < s.max_voices; ++i) {
        if (!s.voices[i].instrument) free_voice = free_voice ? free_voice : &s.voices[i];
        else if (s.voices[i].instrument == &in) ++of_instrument;
    }
    const bool capped = in.desc.max_voices && of_instrument >= in.desc.max_voices;
    if (free_voice && !capped) return free_voice;
    Voice* best = nullptr;
    for (uint32_t i = 0; i < s.max_voices; ++i) {
        Voice& v = s.voices[i];
        if (!v.instrument || (capped && v.instrument != &in)) continue;
        const int32_t p = v.instrument->zones[v.zone].priority;
        if (p > priority) continue;
        if (!best) {
            best = &v;
            continue;
        }
        const int32_t bp = best->instrument->zones[best->zone].priority;
        const bool releasing = v.volume.stage >= kEnvRelease, best_releasing = best->volume.stage >= kEnvRelease;
        if (p < bp || (p == bp && releasing && !best_releasing) ||
            (p == bp && releasing == best_releasing && v.volume.age > best->volume.age))
            best = &v;
    }
    return best;
}

void start_voice(Synth& s, const Instrument& in, uint32_t z, const NoteOn& note, uint32_t key)
{
    const ages_mus_zone& zone = in.zones[z];
    Voice* v = take_voice(s, in, zone.priority);
    if (!v) return;
    memset(v, 0, sizeof *v);
    v->instrument = &in;
    v->zone = z;
    v->key = key;
    v->track = note.track;
    v->note = note.note;
    v->velocity = note.velocity;
    v->delay = note.offset;
    v->release_in = kNoRelease;
    const Sample& sample = *in.samples[z];
    const uint64_t end = zone.end_frame ? zone.end_frame : sample.frame_count;
    v->pos = (double)zone.start_frame + (double)in.desc.start_offset_ms * (double)sample.sample_rate / 1000.0;
    if (v->pos >= (double)end) v->pos = (double)zone.start_frame;
    const float velocity = (float)note.velocity / 127.0f;
    v->gain = db_to_linear(zone.gain_db + in.desc.volume_db) *
              ((zone.flags & AGES_MUS_ZONE_VELOCITY_GAIN) ? velocity * velocity : 1.0f);
    for (uint32_t i = 0; i < 2; ++i) v->lfo_phase[i] = in.desc.lfo[i].initial_phase;
    v->volume.start();
    v->mod.start();
}

bool matches(const ages_mus_zone& z, int32_t note, int32_t velocity, bool note_off)
{
    return ((z.flags & AGES_MUS_ZONE_NOTE_OFF) != 0) == note_off && note >= z.min_note && note <= z.max_note &&
           velocity >= z.min_velocity && velocity <= z.max_velocity;
}

void play_zones(Synth& s, const Instrument& in, const NoteOn& note, uint32_t key, bool note_off)
{
    uint32_t count = 0;
    float weight = 0.0f;
    for (uint32_t z = 0; z < in.desc.zone_count; ++z) {
        if (!matches(in.zones[z], note.note, note.velocity, note_off)) continue;
        ++count;
        weight += in.zones[z].random_weight;
    }
    if (!count) return;
    Track& track = s.tracks[note.track];
    const int32_t mode = in.desc.select_mode;
    if (mode == AGES_MUS_SELECT_LAYERS) {
        for (uint32_t z = 0; z < in.desc.zone_count; ++z)
            if (matches(in.zones[z], note.note, note.velocity, note_off)) start_voice(s, in, z, note, key);
        return;
    }
    const bool avoid = mode == AGES_MUS_SELECT_RANDOM_NO_REPEAT && count > 1;
    uint32_t pick = AGES_MUS_NONE;
    if (mode == AGES_MUS_SELECT_CYCLE) {
        uint32_t n = track.cycle++ % count;
        for (uint32_t z = 0; z < in.desc.zone_count; ++z)
            if (matches(in.zones[z], note.note, note.velocity, note_off) && !n--) {
                pick = z;
                break;
            }
    } else {
        float total = 0.0f;
        for (uint32_t z = 0; z < in.desc.zone_count; ++z) {
            if (!matches(in.zones[z], note.note, note.velocity, note_off) || (avoid && z == track.last_zone))
                continue;
            total += weight > 0.0f ? in.zones[z].random_weight : 1.0f;
        }
        float at = s.rng.next_float() * total;
        for (uint32_t z = 0; z < in.desc.zone_count; ++z) {
            if (!matches(in.zones[z], note.note, note.velocity, note_off) || (avoid && z == track.last_zone))
                continue;
            pick = z;
            at -= weight > 0.0f ? in.zones[z].random_weight : 1.0f;
            if (at < 0.0f) break;
        }
    }
    if (pick == AGES_MUS_NONE) return;
    track.last_zone = pick;
    start_voice(s, in, pick, note, key);
}

// Add one voice to the block. Frees it when it has ended.
void render_voice(Synth& s, Voice& v, float* out, float bpm, float gain0, float gain1)
{
    const Instrument& in = *v.instrument;
    const ages_mus_zone& zone = in.zones[v.zone];
    const Sample& sample = *in.samples[v.zone];
    const ages_mus_adsr volume = volume_adsr(in, zone);

    // Modulation, once per block.
    float amp = 1.0f, cents = 0.0f, pan = in.desc.pan + zone.pan, cutoff_octaves = 0.0f;
    const auto modulate = [&](int32_t target, float value, float depth) {
        if (target == AGES_MUS_MOD_VOLUME) amp *= clamp(1.0f - depth * (1.0f - value), 0.0f, 1.0f);
        else if (target == AGES_MUS_MOD_PITCH) cents += (2.0f * value - 1.0f) * depth * 1200.0f;
        else if (target == AGES_MUS_MOD_FILTER_FREQ) cutoff_octaves += (2.0f * value - 1.0f) * depth * 5.0f;
        else if (target == AGES_MUS_MOD_PAN) pan += (2.0f * value - 1.0f) * depth;
    };
    for (uint32_t i = 0; i < 2; ++i) {
        const ages_mus_lfo& lfo = in.desc.lfo[i];
        if (!(lfo.flags & AGES_MUS_MOD_ENABLED)) continue;
        modulate(lfo.target, lfo_wave(lfo.wave, v.lfo_phase[i], v.cycle), lfo.depth);
        const float hz = (lfo.flags & AGES_MUS_LFO_BEAT_SYNC) ? lfo.freq * bpm / 60.0f : lfo.freq;
        float phase = v.lfo_phase[i] + hz * (float)AGES_MUS_BLOCK_FRAMES / s.sample_rate;
        while (phase >= 1.0f && phase < 1.0e6f) phase -= 1.0f, ++v.cycle;
        v.lfo_phase[i] = phase >= 0.0f && phase < 1.0f ? phase : 0.0f;
    }
    const ages_mus_adsr* extra = mod_adsr(in);
    if (extra) {
        // The envelope runs 0..1; centre-based targets get it as the upper half.
        const float level = v.mod.advance(*extra, s.sample_rate, AGES_MUS_BLOCK_FRAMES);
        modulate(extra->target, 0.5f + 0.5f * level, extra->depth);
    }

    const float bend = s.tracks[v.track].bend;
    cents += bend >= 0.0f ? bend * in.desc.bend_up_cents : -bend * in.desc.bend_down_cents;
    const float semis = (zone.flags & AGES_MUS_ZONE_UNPITCHED) ? 0.0f : (float)(v.note - zone.root_note);
    cents += semis * 100.0f + zone.fine_tune_cents + in.desc.fine_tune_cents;
    const double step = (double)exp2_approx(cents / 1200.0f) * (double)sample.sample_rate / (double)s.sample_rate;

    pan = clamp(pan, -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * dmath::kPi * 0.25f;
    const float left = dmath::cos(angle) * v.gain * amp, right = dmath::sin(angle) * v.gain * amp;

    Biquad filter;
    const bool filtered =
        filter.design(in.desc.filter.type, in.desc.filter.freq * exp2_approx(cutoff_octaves), in.desc.filter.q,
                      in.desc.filter.gain_db, s.sample_rate);

    const uint64_t end = zone.end_frame ? zone.end_frame : sample.frame_count;
    const bool loop = (zone.flags & AGES_MUS_ZONE_LOOP) != 0;
    for (uint32_t f = 0; f < AGES_MUS_BLOCK_FRAMES; ++f) {
        if (v.delay) {
            --v.delay;
            if (v.release_in != kNoRelease && v.release_in) --v.release_in;
            continue;
        }
        if (v.release_in != kNoRelease) {
            if (v.release_in == 0) {
                v.release_in = kNoRelease;
                v.volume.release();
                v.mod.release();
            } else {
                --v.release_in;
            }
        }
        float level = v.volume.advance(volume, s.sample_rate, 1);
        if (v.quick) {
            level *= (float)v.quick / (float)kQuickFrames;
            if (--v.quick == 0) v.volume.stage = kEnvDone;
        }
        if (loop && v.pos >= (double)zone.loop_end) {
            const double length = (double)(zone.loop_end - zone.loop_start);
            v.pos -= length * (double)(uint64_t)((v.pos - (double)zone.loop_start) / length);
        }
        if (v.volume.stage == kEnvDone || v.pos >= (double)end) {
            v.instrument = nullptr;
            return;
        }
        const uint64_t i = (uint64_t)v.pos;
        uint64_t next = i + 1;
        if (loop && next >= zone.loop_end) next = zone.loop_start;
        else if (next >= end) next = i;
        float l = sample.at(v.pos, 0, next);
        float r = sample.channels == 2 ? sample.at(v.pos, 1, next) : l;
        if (filtered) {
            l = filter.process(l, v.z[0][0], v.z[0][1]);
            r = filter.process(r, v.z[1][0], v.z[1][1]);
        }
        const float g = level * (gain0 + (gain1 - gain0) * (float)f / (float)AGES_MUS_BLOCK_FRAMES);
        out[2 * f] += l * left * g;
        out[2 * f + 1] += r * right * g;
        v.pos += step;
    }
}

double stem_position(const Sample& sample, double seconds, uint32_t flags)
{
    double pos = seconds > 0.0 ? seconds * (double)sample.sample_rate : 0.0;
    if (!(pos < 1.0e15)) pos = 0.0;
    if ((flags & AGES_MUS_STEM_LOOP) && pos >= (double)sample.frame_count)
        pos -= (double)sample.frame_count * (double)(uint64_t)(pos / (double)sample.frame_count);
    return pos;
}

void render_stem(Synth& s, Stem& stem, float* out)
{
    const Sample& sample = *stem.sample;
    const double step = (double)sample.sample_rate / (double)s.sample_rate;
    const double length = (double)sample.frame_count;
    const bool loop = (stem.flags & AGES_MUS_STEM_LOOP) != 0;
    for (uint32_t f = 0; f < AGES_MUS_BLOCK_FRAMES; ++f) {
        if (stem.stop_in != kNoRelease) {
            if (stem.stop_in == 0) {
                stem.stop_in = kNoRelease;
                stem.stopping = 1;
                stem.target = 0.0f;
                stem.step = -stem.gain / (float)(stem.stop_fade ? stem.stop_fade : kDeclickFrames);
            } else {
                --stem.stop_in;
            }
        }
        if (stem.delay) {
            --stem.delay;
            continue;
        }
        if (loop && stem.pos >= length) stem.pos -= length * (double)(uint64_t)(stem.pos / length);
        stem.gain = toward(stem.gain, stem.target, stem.step);
        if (stem.pos >= length || (stem.stopping && stem.gain <= 0.0f)) {
            stem.sample = nullptr;
            return;
        }
        const uint64_t i = (uint64_t)stem.pos;
        const uint64_t next = i + 1 < sample.frame_count ? i + 1 : loop ? 0 : i;
        const float l = sample.at(stem.pos, 0, next);
        const float r = sample.channels == 2 ? sample.at(stem.pos, 1, next) : l;
        out[2 * f] += l * stem.gain;
        out[2 * f + 1] += r * stem.gain;
        stem.pos += step;
    }
}

// ---- state ------------------------------------------------------------------

struct SavedHeader {
    uint32_t rng[4];
    uint32_t voice_count;
    uint32_t reserved;
};

struct SavedVoice {
    uint64_t instrument_id;
    Voice voice;  // its pointer is saved as null
};

struct SavedStem {
    uint64_t sample_id;
    Stem stem;
};

}  // namespace

size_t synth_bytes(uint32_t max_voices, uint32_t)
{
    return sizeof(Synth) + (size_t)max_voices * sizeof(Voice);
}

Synth* synth_init(void* memory, uint32_t max_voices, uint32_t sample_rate, uint64_t seed)
{
    memset(memory, 0, synth_bytes(max_voices, sample_rate));
    Synth* s = ::new (memory) Synth{reinterpret_cast<Voice*>(static_cast<Synth*>(memory) + 1), max_voices,
                                    (float)sample_rate, Rng(seed), {}, {}};
    for (Track& t : s->tracks) t = Track{1.0f, 1.0f, 0.0f, 0.0f, AGES_MUS_NONE, 0};
    return s;
}

void synth_note_on(Synth* s, const Instrument* in, const NoteOn& note)
{
    if (!in || note.track >= kSynthTracks) return;
    play_zones(*s, *in, note, note.voice_key, false);
}

void synth_note_off(Synth* s, uint32_t key, uint32_t offset)
{
    // Note-off zones start once per released note; they have no key to release.
    const Instrument* released = nullptr;
    NoteOn off = {};
    for (uint32_t i = 0; i < s->max_voices; ++i) {
        Voice& v = s->voices[i];
        if (!v.instrument || v.key != key || key == kOneShotKey || v.volume.stage >= kEnvRelease ||
            v.release_in != kNoRelease)
            continue;
        v.release_in = offset;
        released = v.instrument;
        off = NoteOn{kOneShotKey, v.track, v.note, v.velocity, offset, 120.0f};
    }
    if (released) play_zones(*s, *released, off, kOneShotKey, true);
}

void synth_all_notes_off(Synth* s, uint32_t track, bool hard)
{
    for (uint32_t i = 0; i < s->max_voices; ++i) {
        Voice& v = s->voices[i];
        if (!v.instrument || (track != AGES_MUS_NONE && v.track != track)) continue;
        if (hard) v.quick = v.quick ? v.quick : kQuickFrames;
        else if (v.volume.stage < kEnvRelease) v.release_in = 0;
    }
}

void synth_detach(Synth* s, const Instrument* in)
{
    for (uint32_t i = 0; i < s->max_voices; ++i)
        if (s->voices[i].instrument == in) s->voices[i].instrument = nullptr;
}

void synth_track_gain(Synth* s, uint32_t track, float linear, uint32_t frames)
{
    if (track >= kSynthTracks) return;
    Track& t = s->tracks[track];
    ramp(t.gain, t.step, linear, frames);
    t.target = linear;
}

void synth_pitch_bend(Synth* s, uint32_t track, float amount)
{
    if (track < kSynthTracks) s->tracks[track].bend = clamp(amount, -1.0f, 1.0f);
}

void synth_stem_play(Synth* s, uint32_t slot, const Sample* sample, double seconds, uint32_t offset, uint32_t flags,
                     float linear, uint32_t fade)
{
    Stem& stem = s->stems[slot];
    stem = Stem{};
    if (!sample) return;
    stem.sample = sample;
    stem.pos = stem_position(*sample, seconds, flags);
    stem.delay = offset;
    stem.flags = flags;
    stem.stop_in = kNoRelease;
    stem.target = linear > 0.0f ? linear : 0.0f;
    ramp(stem.gain, stem.step, stem.target, fade);
}

void synth_stem_stop(Synth* s, uint32_t slot, uint32_t offset, uint32_t fade)
{
    Stem& stem = s->stems[slot];
    if (!stem.sample || stem.stopping) return;
    stem.stop_in = offset;
    stem.stop_fade = fade;
}

void synth_stem_gain(Synth* s, uint32_t slot, float linear, uint32_t fade)
{
    Stem& stem = s->stems[slot];
    if (stem.stopping) return;
    const float target = linear > 0.0f ? linear : 0.0f;
    ramp(stem.gain, stem.step, target, fade);
    stem.target = target;
}

void synth_stem_seek(Synth* s, uint32_t slot, double seconds)
{
    Stem& stem = s->stems[slot];
    if (!stem.sample || stem.stopping) return;
    stem.pos = stem_position(*stem.sample, seconds, stem.flags);
    stem.gain = 0.0f;  // fade back in to avoid a click
    stem.step = stem.target / (float)kDeclickFrames;
}

const Sample* synth_stem_sample(const Synth* s, uint32_t slot) { return s->stems[slot].sample; }

void synth_render(Synth* s, float* out, float bpm)
{
    float start[kSynthTracks];
    for (uint32_t t = 0; t < kSynthTracks; ++t) {
        Track& track = s->tracks[t];
        start[t] = track.gain;
        for (uint32_t f = 0; f < AGES_MUS_BLOCK_FRAMES && track.gain != track.target; ++f)
            track.gain = toward(track.gain, track.target, track.step);
    }
    for (uint32_t i = 0; i < s->max_voices; ++i) {
        Voice& v = s->voices[i];
        if (v.instrument) render_voice(*s, v, out, bpm, start[v.track], s->tracks[v.track].gain);
    }
    for (Stem& stem : s->stems)
        if (stem.sample) render_stem(*s, stem, out);
}

uint32_t synth_voice_count(const Synth* s)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < s->max_voices; ++i) n += s->voices[i].instrument != nullptr;
    return n;
}

bool synth_uses(const Synth* s, const Instrument* in)
{
    for (uint32_t i = 0; i < s->max_voices; ++i)
        if (s->voices[i].instrument == in) return true;
    return false;
}

size_t synth_state_size(const Synth* s)
{
    return sizeof(SavedHeader) + sizeof s->tracks + AGES_MUS_MAX_STEMS * sizeof(SavedStem) +
           (size_t)synth_voice_count(s) * sizeof(SavedVoice);
}

void synth_state_write(const Synth* s, void* out)
{
    uint8_t* at = static_cast<uint8_t*>(out);
    const auto put = [&at](const void* data, size_t size) {
        memcpy(at, data, size);
        at += size;
    };
    SavedHeader header = {};
    memcpy(header.rng, s->rng.s, sizeof header.rng);
    header.voice_count = synth_voice_count(s);
    put(&header, sizeof header);
    put(s->tracks, sizeof s->tracks);
    for (const Stem& stem : s->stems) {
        SavedStem saved;
        memset(static_cast<void*>(&saved), 0, sizeof saved);
        saved.sample_id = bank_sample_id(stem.sample);
        saved.stem = stem;
        saved.stem.sample = nullptr;
        put(&saved, sizeof saved);
    }
    // Voices keep their slot order: stealing and mixing depend on it.
    for (uint32_t i = 0; i < s->max_voices; ++i) {
        if (!s->voices[i].instrument) continue;
        SavedVoice saved;
        memset(static_cast<void*>(&saved), 0, sizeof saved);
        saved.instrument_id = bank_instrument_id(s->voices[i].instrument);
        memcpy(static_cast<void*>(&saved.voice), &s->voices[i], sizeof saved.voice);
        saved.voice.instrument = nullptr;
        put(&saved, sizeof saved);
    }
}

ages_result synth_state_read(Synth* s, const Bank* bank, const void* data, size_t size)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    const size_t fixed = sizeof(SavedHeader) + sizeof s->tracks + AGES_MUS_MAX_STEMS * sizeof(SavedStem);
    if (size < fixed) return AGES_ERR_CORRUPT_DATA;
    const auto get = [&at](void* out, size_t n) {
        memcpy(out, at, n);
        at += n;
    };
    SavedHeader header;
    get(&header, sizeof header);
    if (header.voice_count > s->max_voices || size != fixed + (size_t)header.voice_count * sizeof(SavedVoice))
        return AGES_ERR_CORRUPT_DATA;
    memcpy(s->rng.s, header.rng, sizeof header.rng);
    if (!s->rng.valid()) return AGES_ERR_CORRUPT_DATA;
    get(s->tracks, sizeof s->tracks);
    for (const Track& t : s->tracks)
        if (!(t.gain >= 0.0f && t.gain < 1.0e6f && t.target >= 0.0f && t.target < 1.0e6f && t.bend >= -1.0f &&
              t.bend <= 1.0f && t.step > -1.0e6f && t.step < 1.0e6f))
            return AGES_ERR_CORRUPT_DATA;
    for (Stem& stem : s->stems) {
        SavedStem saved;
        get(&saved, sizeof saved);
        stem = saved.stem;
        stem.sample = saved.sample_id ? bank_find_sample(bank, saved.sample_id) : nullptr;
        if (stem.sample && !(stem.pos >= 0.0 && stem.pos < 1.0e15 && stem.gain >= 0.0f && stem.gain < 1.0e6f &&
                             stem.target >= 0.0f && stem.target < 1.0e6f && stem.step > -1.0e6f &&
                             stem.step < 1.0e6f))
            return AGES_ERR_CORRUPT_DATA;
        if (stem.sample && (stem.flags & AGES_MUS_STEM_LOOP) && stem.pos >= 2.0 * (double)stem.sample->frame_count)
            return AGES_ERR_CORRUPT_DATA;
    }
    memset(static_cast<void*>(s->voices), 0, (size_t)s->max_voices * sizeof(Voice));
    for (uint32_t i = 0; i < header.voice_count; ++i) {
        SavedVoice saved;
        get(&saved, sizeof saved);
        Voice v = saved.voice;
        v.instrument = bank_find_instrument(bank, saved.instrument_id);
        // A voice whose asset is gone or no longer fits is dropped.
        if (!v.instrument || v.zone >= v.instrument->desc.zone_count || v.track >= kSynthTracks) continue;
        if (!(v.pos >= 0.0 && v.pos < 1.0e15 && v.gain >= 0.0f && v.gain < 1.0e6f && v.quick <= kQuickFrames &&
              v.note >= 0 && v.note <= 127 && v.velocity >= 0 && v.velocity <= 127))
            return AGES_ERR_CORRUPT_DATA;
        s->voices[i] = v;
    }
    return AGES_OK;
}

void synth_retain(Synth* s, const Instrument* const* bound, const Sample* const* stems)
{
    for (uint32_t i = 0; i < s->max_voices; ++i) {
        Voice& v = s->voices[i];
        if (v.instrument && v.instrument != bound[v.track]) {
            // Voices only ever sound an instrument their player holds.
            bool held = false;
            for (uint32_t t = 0; t < kSynthTracks; ++t) held = held || bound[t] == v.instrument;
            if (!held) v.instrument = nullptr;
        }
    }
    for (uint32_t i = 0; i < AGES_MUS_MAX_STEMS; ++i)
        if (s->stems[i].sample != stems[i]) s->stems[i].sample = nullptr;
}

}  // namespace mus
}  // namespace ages
