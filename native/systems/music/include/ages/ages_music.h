/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_music.h - interactive music: MIDI songs, a music clock (tempo, bars,
 * beats, sections), beat-synced commands and events, step sequencers, synced
 * audio stems and a sample-playing instrument. Public C API of the "music"
 * system library (docs/systems/music/DESIGN.md).
 *
 * A "player" is one clock, its sources and a pool of voices. render_range
 * advances players and writes interleaved float audio plus events. A player
 * rendered with out == NULL is a silent clock.
 *
 * Engine-neutral. Time is in seconds or milliseconds as named, musical time in
 * ticks (AGES_MUS_TICKS_PER_QUARTER per quarter note), bars and beats. Bars
 * and beats are 1-based as musicians count them. No world position or axis
 * appears anywhere.
 *
 * Threading (as ages_audiograph.h):
 *   MAIN         the host's control thread. Never concurrent with another MAIN,
 *                MAIN-FENCED or READ call. MAY run while AUDIO calls are in
 *                flight: every MAIN function here is safe against concurrent
 *                rendering of any player.
 *   MAIN-FENCED  as MAIN, and no AUDIO call that renders the named player (or,
 *                for whole-context calls, any player) may be in flight. The
 *                plugin's state_save and state_load are MAIN-FENCED for the
 *                whole context.
 *   READ         concurrent with READ and AUDIO calls.
 *   AUDIO        a RANGE entry for real-time threads: no allocation, no lock,
 *                no system call and no host callback. Job-safe over disjoint
 *                item ranges; one player must never appear in two items that
 *                are rendered at the same time.
 * Commands reach players through a lock-free single-producer queue per player.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch functions apply every valid entry, skip the others, and return the
 * first error. Asset ids are chosen by the host, non-zero, one id space per
 * asset kind. Assets are not in the state blob: the host registers them again
 * under the same ids before state_load.
 */
#ifndef AGES_MUSIC_H
#define AGES_MUSIC_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_MUS_API_MAJOR 1u
#define AGES_MUS_API_MINOR 0u
#define AGES_MUS_STATE_SCHEMA 1u

/* ---- limits (also answered by desc->query) --------------------------------- */
#define AGES_MUS_TICKS_PER_QUARTER 960
#define AGES_MUS_BLOCK_FRAMES 128u          /* internal clock block; surplus frames carry over */
#define AGES_MUS_MAX_SONGS 1024u
#define AGES_MUS_MAX_SAMPLES 8192u
#define AGES_MUS_MAX_INSTRUMENTS 1024u
#define AGES_MUS_MAX_PATTERNS 1024u
#define AGES_MUS_MAX_PLAYERS 256u
#define AGES_MUS_MAX_TRACKS 64u             /* song tracks a player can play */
#define AGES_MUS_MAX_SEQUENCES 8u           /* pattern slots per player */
#define AGES_MUS_MAX_STEMS 32u              /* stem slots per player */
#define AGES_MUS_MAX_ZONES 512u             /* per instrument */
#define AGES_MUS_DEFAULT_VOICES 64u
#define AGES_MUS_MAX_VOICES 256u
#define AGES_MUS_MAX_PATTERN_STEPS 64u      /* per page */
#define AGES_MUS_MAX_PATTERN_ROWS 64u
#define AGES_MUS_MAX_PATTERN_PAGES 16u
#define AGES_MUS_DEFAULT_COMMANDS 256u
#define AGES_MUS_MAX_PENDING 128u           /* quantized commands waiting per player */
#define AGES_MUS_MAX_SONG_BYTES 16777216u
#define AGES_MUS_MIN_SAMPLE_RATE 8000u
#define AGES_MUS_MAX_SAMPLE_RATE 384000u
#define AGES_MUS_NONE 0xFFFFFFFFu

AGES_DEFINE_HANDLE(ages_mus_player);

/* ---- musical units ---------------------------------------------------------- *
 * Used by command quantization, pattern step size and the PULSE event. */
#define AGES_MUS_QUANT_NONE 0        /* now */
#define AGES_MUS_QUANT_BAR 1
#define AGES_MUS_QUANT_BEAT 2        /* beat of the beat map */
#define AGES_MUS_QUANT_32ND 3
#define AGES_MUS_QUANT_16TH 4
#define AGES_MUS_QUANT_8TH 5
#define AGES_MUS_QUANT_QUARTER 6
#define AGES_MUS_QUANT_HALF 7
#define AGES_MUS_QUANT_WHOLE 8
#define AGES_MUS_QUANT_DOTTED_16TH 9
#define AGES_MUS_QUANT_DOTTED_8TH 10
#define AGES_MUS_QUANT_DOTTED_QUARTER 11
#define AGES_MUS_QUANT_DOTTED_HALF 12
#define AGES_MUS_QUANT_DOTTED_WHOLE 13
#define AGES_MUS_QUANT_16TH_TRIPLET 14
#define AGES_MUS_QUANT_8TH_TRIPLET 15
#define AGES_MUS_QUANT_QUARTER_TRIPLET 16
#define AGES_MUS_QUANT_HALF_TRIPLET 17
#define AGES_MUS_QUANT_SECTION 18    /* start of the next section */

/* ---- positions -------------------------------------------------------------- */
#define AGES_MUS_UNIT_TICK 1         /* value = tick (0 = start of the song) */
#define AGES_MUS_UNIT_MS 2           /* value = milliseconds from the start */
#define AGES_MUS_UNIT_BAR_BEAT 3     /* bar = bar number, value = beat (1.0 = downbeat) */
#define AGES_MUS_UNIT_SECTION 4      /* bar = section index */

typedef struct ages_mus_position {
    int32_t unit;                    /* AGES_MUS_UNIT_* */
    int32_t bar;
    double  value;
} ages_mus_position;
AGES_ASSERT_SIZE(ages_mus_position, 16);

typedef struct ages_mus_time {
    int32_t tick;
    int32_t bar;
    float   beat;
    int32_t section;                 /* index, -1 = none */
    double  ms;
} ages_mus_time;
AGES_ASSERT_SIZE(ages_mus_time, 24);

/* ---- songs ------------------------------------------------------------------ *
 * A song is a standard MIDI file (format 0 or 1). Tracks named BEAT or PULSE,
 * SECTION(S) and CHORD(S) build the beat, section and chord maps. With
 * midi == NULL the song is a bare clock using the default tempo and signature. */
#define AGES_MUS_SONG_LOOP 1u        /* loop the whole song */

typedef struct ages_mus_song_desc {
    uint32_t size; uint32_t version; /* AGES_MUS_SONG_DESC_VERSION */
    const void* midi;                /* copied */
    uint64_t midi_bytes;
    float    default_bpm;            /* used when the file has no tempo; 0 = 120 */
    int32_t  default_numerator;      /* used when the file has no signature; 0 = 4 */
    int32_t  default_denominator;    /* 0 = 4 */
    int32_t  length_bars;            /* 0 = from the file (a bare clock: endless) */
    int32_t  count_in_bars;          /* bars before bar 1 at the start of the file; 0 = none */
    uint32_t flags;                  /* AGES_MUS_SONG_* */
} ages_mus_song_desc;
#define AGES_MUS_SONG_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_song_desc, 48);

typedef struct ages_mus_song_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_MUS_SONG_INFO_VERSION */
    int32_t  length_ticks;           /* 0 = endless */
    float    length_bars;
    double   length_ms;
    float    initial_bpm;
    int32_t  numerator;
    int32_t  denominator;
    uint32_t track_count;
    uint32_t section_count;
    uint32_t chord_count;
    uint32_t tempo_count;
    uint32_t signature_count;
    uint32_t text_count;
    uint32_t beat_count;
} ages_mus_song_info;
#define AGES_MUS_SONG_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_song_info, 64);

/* Strings point into the registered song: valid until it is unregistered. */
typedef struct ages_mus_track_info {
    const char* name;
    uint32_t note_count;
    uint32_t channel_mask;           /* bit n = MIDI channel n has notes */
    int32_t  min_note;
    int32_t  max_note;
} ages_mus_track_info;
AGES_ASSERT_SIZE(ages_mus_track_info, 24);

#define AGES_MUS_MARKER_SECTION 1
#define AGES_MUS_MARKER_CHORD 2
#define AGES_MUS_MARKER_TEMPO 3
#define AGES_MUS_MARKER_SIGNATURE 4
#define AGES_MUS_MARKER_TEXT 5

typedef struct ages_mus_marker {
    int32_t  kind;                   /* AGES_MUS_MARKER_* */
    int32_t  tick;
    int32_t  length_ticks;
    int32_t  numerator;              /* SIGNATURE */
    int32_t  denominator;            /* SIGNATURE */
    float    bpm;                    /* TEMPO */
    const char* name;                /* SECTION, CHORD, TEXT; else "" */
    double   ms;
} ages_mus_marker;
AGES_ASSERT_SIZE(ages_mus_marker, 40);

/* ---- samples and instruments ------------------------------------------------ */
#define AGES_MUS_PCM_F32 0
#define AGES_MUS_PCM_S16 1
#define AGES_MUS_REGISTER_RETAIN 1u  /* zero-copy: the host keeps the frames alive until unregister */

typedef struct ages_mus_sample_desc {
    uint32_t size; uint32_t version; /* AGES_MUS_SAMPLE_DESC_VERSION */
    const void* frames;              /* frame_count * channels samples, interleaved */
    uint64_t frame_count;
    uint32_t channels;               /* 1 or 2 */
    uint32_t sample_rate;
    int32_t  format;                 /* AGES_MUS_PCM_* */
    uint32_t flags;                  /* AGES_MUS_REGISTER_RETAIN */
} ages_mus_sample_desc;
#define AGES_MUS_SAMPLE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_sample_desc, 40);

#define AGES_MUS_MOD_VOLUME 0
#define AGES_MUS_MOD_PITCH 1
#define AGES_MUS_MOD_FILTER_FREQ 2
#define AGES_MUS_MOD_PAN 3
#define AGES_MUS_MOD_ENABLED 1u
#define AGES_MUS_LFO_RETRIGGER 2u
#define AGES_MUS_LFO_BEAT_SYNC 4u    /* freq is in cycles per quarter note */
#define AGES_MUS_WAVE_SINE 0
#define AGES_MUS_WAVE_SQUARE 1
#define AGES_MUS_WAVE_SAW_UP 2
#define AGES_MUS_WAVE_SAW_DOWN 3
#define AGES_MUS_WAVE_TRIANGLE 4
#define AGES_MUS_WAVE_RANDOM 5
#define AGES_MUS_FILTER_OFF 0
#define AGES_MUS_FILTER_LOWPASS 1
#define AGES_MUS_FILTER_HIGHPASS 2
#define AGES_MUS_FILTER_BANDPASS 3
#define AGES_MUS_FILTER_PEAK 4
#define AGES_MUS_FILTER_LOWSHELF 5
#define AGES_MUS_FILTER_HIGHSHELF 6

typedef struct ages_mus_adsr {
    int32_t  target;                 /* AGES_MUS_MOD_* */
    uint32_t flags;                  /* AGES_MUS_MOD_ENABLED */
    float    attack;                 /* seconds */
    float    decay;                  /* seconds */
    float    sustain;                /* 0..1 */
    float    release;                /* seconds */
    float    attack_curve;           /* -1..1, 0 = linear */
    float    decay_curve;
    float    release_curve;
    float    depth;                  /* for targets other than VOLUME */
} ages_mus_adsr;
AGES_ASSERT_SIZE(ages_mus_adsr, 40);

typedef struct ages_mus_lfo {
    int32_t  target;                 /* AGES_MUS_MOD_* */
    int32_t  wave;                   /* AGES_MUS_WAVE_* */
    uint32_t flags;                  /* AGES_MUS_MOD_ENABLED | AGES_MUS_LFO_* */
    float    freq;                   /* Hz, or per quarter note with BEAT_SYNC */
    float    depth;                  /* 0..1 */
    float    initial_phase;          /* 0..1 */
} ages_mus_lfo;
AGES_ASSERT_SIZE(ages_mus_lfo, 24);

typedef struct ages_mus_filter {
    int32_t  type;                   /* AGES_MUS_FILTER_* */
    uint32_t flags;                  /* 0 */
    float    freq;                   /* Hz */
    float    q;
    float    gain_db;                /* PEAK and SHELF */
    float    _pad0;
} ages_mus_filter;
AGES_ASSERT_SIZE(ages_mus_filter, 24);

#define AGES_MUS_ZONE_UNPITCHED 1u       /* ignore the played note */
#define AGES_MUS_ZONE_VELOCITY_GAIN 2u   /* velocity scales volume */
#define AGES_MUS_ZONE_NOTE_OFF 4u        /* plays on note-off */
#define AGES_MUS_ZONE_LOOP 8u            /* loop [loop_start, loop_end) while held */
#define AGES_MUS_ZONE_ADSR_OVERRIDE 16u  /* use `adsr` instead of the instrument's volume envelope */

typedef struct ages_mus_zone {
    uint64_t sample_id;
    int32_t  root_note;              /* MIDI note the sample was recorded at */
    int32_t  min_note, max_note;     /* inclusive */
    int32_t  min_velocity, max_velocity;
    float    gain_db;
    float    pan;                    /* -1..1 */
    float    fine_tune_cents;
    uint32_t flags;                  /* AGES_MUS_ZONE_* */
    float    random_weight;
    uint32_t start_frame;
    uint32_t end_frame;              /* 0 = end of the sample */
    uint32_t loop_start;
    uint32_t loop_end;
    int32_t  priority;               /* 0..100, higher keeps its voice longer */
    float    original_bpm;           /* 0 = not tempo-synced (M3 time stretch) */
    ages_mus_adsr adsr;
} ages_mus_zone;
AGES_ASSERT_SIZE(ages_mus_zone, 112);

#define AGES_MUS_SELECT_LAYERS 0
#define AGES_MUS_SELECT_RANDOM 1
#define AGES_MUS_SELECT_RANDOM_NO_REPEAT 2
#define AGES_MUS_SELECT_CYCLE 3

typedef struct ages_mus_instrument_desc {
    uint32_t size; uint32_t version; /* AGES_MUS_INSTRUMENT_DESC_VERSION */
    const ages_mus_zone* zones;      /* copied */
    uint32_t zone_count;
    uint32_t max_voices;             /* 0 = the player's limit */
    float    volume_db;
    float    pan;
    float    bend_down_cents;        /* negative, e.g. -200 */
    float    bend_up_cents;
    float    fine_tune_cents;
    float    start_offset_ms;
    float    portamento_ms;          /* 0 = off (M3) */
    int32_t  select_mode;            /* AGES_MUS_SELECT_* */
    ages_mus_adsr adsr[2];
    ages_mus_lfo lfo[2];
    ages_mus_filter filter;
} ages_mus_instrument_desc;
#define AGES_MUS_INSTRUMENT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_instrument_desc, 208);

/* ---- step sequencer patterns ------------------------------------------------ */
#define AGES_MUS_ROW_MUTED 1u
#define AGES_MUS_PATTERN_LOOP 1u
#define AGES_MUS_PATTERN_AUTO_PAGE 2u   /* advance through the pages; else a command selects */

typedef struct ages_mus_pattern_row {
    int32_t  note;
    int32_t  velocity;
    uint64_t on_mask;                /* bit s = step s is on */
    uint64_t tie_mask;               /* bit s = step s continues the previous note */
    uint32_t flags;                  /* AGES_MUS_ROW_* */
    uint32_t _pad0;
} ages_mus_pattern_row;
AGES_ASSERT_SIZE(ages_mus_pattern_row, 32);

typedef struct ages_mus_pattern_desc {
    uint32_t size; uint32_t version; /* AGES_MUS_PATTERN_DESC_VERSION */
    const ages_mus_pattern_row* rows; /* [page_count * row_count], page by page; copied */
    uint32_t row_count;
    uint32_t page_count;
    uint32_t steps_per_page;
    int32_t  step_unit;              /* AGES_MUS_QUANT_32ND .. QUARTER_TRIPLET or BEAT */
    uint32_t flags;                  /* AGES_MUS_PATTERN_* */
    uint32_t _pad0;
} ages_mus_pattern_desc;
#define AGES_MUS_PATTERN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_pattern_desc, 40);

/* ---- players ---------------------------------------------------------------- */
#define AGES_MUS_PLAYER_AUTOPLAY 1u

typedef struct ages_mus_player_desc {
    uint32_t size; uint32_t version; /* AGES_MUS_PLAYER_DESC_VERSION */
    uint64_t song_id;                /* 0 = none yet (SET_SONG) */
    uint64_t user;                   /* echoed by player_state */
    uint64_t seed;                   /* random zone selection; 0 = from the handle */
    uint32_t sample_rate;
    uint32_t max_voices;             /* 0 = AGES_MUS_DEFAULT_VOICES */
    uint32_t command_capacity;       /* 0 = AGES_MUS_DEFAULT_COMMANDS */
    uint32_t flags;                  /* AGES_MUS_PLAYER_* */
} ages_mus_player_desc;
#define AGES_MUS_PLAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_player_desc, 48);

#define AGES_MUS_TRANSPORT_STOPPED 0
#define AGES_MUS_TRANSPORT_PLAYING 1
#define AGES_MUS_TRANSPORT_PAUSED 2
#define AGES_MUS_TRANSPORT_FINISHED 3

/* Position after the last rendered block (a consistent snapshot). */
typedef struct ages_mus_player_state {
    uint32_t size; uint32_t version; /* caller sets; AGES_MUS_PLAYER_STATE_VERSION */
    int32_t  transport;              /* AGES_MUS_TRANSPORT_* */
    int32_t  bar;
    float    beat;
    int32_t  tick;
    double   ms;
    float    bpm;                    /* musical tempo; the audible tempo is bpm * speed */
    float    speed;
    int32_t  numerator;
    int32_t  denominator;
    int32_t  section;                /* index, -1 = none */
    int32_t  chord;                  /* index, -1 = none */
    int32_t  loop_start_tick;
    int32_t  loop_length_ticks;      /* 0 = no loop */
    uint64_t frames_rendered;
    uint64_t song_id;
    uint64_t user;
    uint32_t sample_rate;
    uint32_t voices;
    uint32_t queue_used;
    uint32_t queue_capacity;
} ages_mus_player_state;
#define AGES_MUS_PLAYER_STATE_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_player_state, 104);

/* ---- commands --------------------------------------------------------------- *
 * kind              index                bits                      value      seconds
 * PLAY, STOP, PAUSE, CONTINUE            -                         -          -
 * SEEK              AGES_MUS_UNIT_*      tick / bar / section      ms / beat
 * SET_SPEED         -                    -                         multiplier
 * SET_TEMPO         -                    -                         bpm, 0 = the song's tempo map
 * SET_LOOP          -                    start tick | length<<32 (length 0 clears)
 * LOOP_SECTION      section index, NONE clears
 * JUMP_SECTION      section index
 * SET_SONG          -                    song id (0 = none)
 * BIND_TRACK        song track           instrument id (0 = unbind)
 * SET_PATTERN       sequence slot        pattern id (0 = clear)
 * BIND_SEQUENCE     sequence slot        instrument id
 * PATTERN_PAGE      sequence slot        page
 * TRACK_MUTE        song track           -                         1 or 0     fade
 * TRACK_GAIN        song track           -                         linear     fade
 * TRANSPOSE         song track, NONE = all                         semitones
 * STEM_PLAY         stem slot            sample id                 linear     fade in
 * STEM_STOP         stem slot            -                         -          fade out
 * STEM_GAIN         stem slot            -                         linear     fade
 * NOTE_ON           song track           note | velocity<<8
 * NOTE_OFF          song track           note
 * PITCH_BEND        song track           -                         -1..1
 * ALL_NOTES_OFF     -
 * METRONOME         -                    instrument id (0 = off)   linear
 * SET_PULSE         -                    AGES_MUS_QUANT_* (0 = off)
 * MASTER_GAIN       -                    -                         linear     fade
 *
 * `quantize` holds the command until the next boundary of that unit. `at_frame`
 * is an absolute frame of the player (frames_rendered); 0 or past = next block;
 * quantization starts counting from there. A command with tag != 0 emits a CUE
 * event when it takes effect. OR AGES_MUS_STEM_LOOP into STEM_PLAY's index
 * to loop the stem. A stem is aligned to song time: it starts at the position
 * the song is at, and follows seeks and loops. PAUSE freezes the voices. */
#define AGES_MUS_CMD_PLAY 1
#define AGES_MUS_CMD_STOP 2
#define AGES_MUS_CMD_PAUSE 3
#define AGES_MUS_CMD_CONTINUE 4
#define AGES_MUS_CMD_SEEK 5
#define AGES_MUS_CMD_SET_SPEED 6
#define AGES_MUS_CMD_SET_TEMPO 7
#define AGES_MUS_CMD_SET_LOOP 8
#define AGES_MUS_CMD_LOOP_SECTION 9
#define AGES_MUS_CMD_JUMP_SECTION 10
#define AGES_MUS_CMD_SET_SONG 11
#define AGES_MUS_CMD_BIND_TRACK 12
#define AGES_MUS_CMD_SET_PATTERN 13
#define AGES_MUS_CMD_BIND_SEQUENCE 14
#define AGES_MUS_CMD_PATTERN_PAGE 15
#define AGES_MUS_CMD_TRACK_MUTE 16
#define AGES_MUS_CMD_TRACK_GAIN 17
#define AGES_MUS_CMD_TRANSPOSE 18
#define AGES_MUS_CMD_STEM_PLAY 19
#define AGES_MUS_CMD_STEM_STOP 20
#define AGES_MUS_CMD_STEM_GAIN 21
#define AGES_MUS_CMD_NOTE_ON 22
#define AGES_MUS_CMD_NOTE_OFF 23
#define AGES_MUS_CMD_PITCH_BEND 24
#define AGES_MUS_CMD_ALL_NOTES_OFF 25
#define AGES_MUS_CMD_METRONOME 26
#define AGES_MUS_CMD_SET_PULSE 27
#define AGES_MUS_CMD_MASTER_GAIN 28
#define AGES_MUS_STEM_LOOP 0x80000000u

typedef struct ages_mus_command {
    ages_mus_player player;
    int32_t  kind;                   /* AGES_MUS_CMD_* */
    int32_t  quantize;               /* AGES_MUS_QUANT_* */
    uint32_t index;
    uint32_t tag;                    /* echoed by the CUE event; 0 = no event */
    uint64_t bits;
    float    value;
    float    seconds;
    uint64_t at_frame;
} ages_mus_command;
AGES_ASSERT_SIZE(ages_mus_command, 48);

/* ---- events ----------------------------------------------------------------- *
 * kind        index                 value        bits
 * TRANSPORT   AGES_MUS_TRANSPORT_*
 * BEAT        beat in bar           -            bar
 * BAR         -                     -            bar
 * SECTION     section index
 * CHORD       chord index
 * TEXT        text index
 * NOTE_ON     song track            velocity     note
 * NOTE_OFF    song track            -            note
 * (a step pattern's notes use track AGES_MUS_MAX_TRACKS + sequence slot)
 * PULSE       pulse number in bar
 * LOOP        -                     -            loop start tick
 * SEEK        -                     -            target tick
 * TEMPO       -                     bpm
 * SIGNATURE   numerator             -            denominator
 * CUE         command kind          -            command tag (also in `tag`)
 * END         -
 * DROPPED     commands or events lost since the last report */
#define AGES_MUS_EVENT_TRANSPORT 1
#define AGES_MUS_EVENT_BEAT 2
#define AGES_MUS_EVENT_BAR 3
#define AGES_MUS_EVENT_SECTION 4
#define AGES_MUS_EVENT_CHORD 5
#define AGES_MUS_EVENT_TEXT 6
#define AGES_MUS_EVENT_NOTE_ON 7
#define AGES_MUS_EVENT_NOTE_OFF 8
#define AGES_MUS_EVENT_PULSE 9
#define AGES_MUS_EVENT_LOOP 10
#define AGES_MUS_EVENT_SEEK 11
#define AGES_MUS_EVENT_TEMPO 12
#define AGES_MUS_EVENT_SIGNATURE 13
#define AGES_MUS_EVENT_CUE 14
#define AGES_MUS_EVENT_END 15
#define AGES_MUS_EVENT_DROPPED 16

typedef struct ages_mus_event {
    int32_t  kind;                   /* AGES_MUS_EVENT_* */
    uint32_t index;
    uint32_t frame;                  /* offset within this call's output (lookahead: from base_frame) */
    uint32_t tag;
    int32_t  tick;
    float    value;
    uint64_t bits;
} ages_mus_event;
AGES_ASSERT_SIZE(ages_mus_event, 32);

/* ---- rendering -------------------------------------------------------------- */
#define AGES_MUS_RENDER_MIX 1u       /* add into `out` instead of overwriting it */

typedef struct ages_mus_render_item {
    ages_mus_player player;          /* in */
    float*   out;                    /* in: frames * out_channels floats; NULL = silent clock */
    uint32_t out_channels;           /* in: 1 or 2 (extra host channels are the binding's job) */
    uint32_t flags;                  /* in: AGES_MUS_RENDER_* */
    int32_t  status;                 /* out: AGES_MUS_TRANSPORT_*, or a negative ages_result */
    uint32_t frames_written;         /* out */
    uint32_t event_count;            /* out: events written; events_per_item + 1 = some dropped */
    uint32_t _pad0;
} ages_mus_render_item;
AGES_ASSERT_SIZE(ages_mus_render_item, 40);

typedef struct ages_mus_render_packet {
    uint32_t size; uint32_t version; /* AGES_MUS_RENDER_PACKET_VERSION */
    ages_mus_render_item* items;     /* [item_count] */
    ages_mus_event* events;          /* [item_count * events_per_item]; may be null */
    uint32_t item_count;
    uint32_t frames;                 /* >= 1, any count */
    uint32_t events_per_item;
    uint32_t flags;                  /* 0 */
} ages_mus_render_packet;
#define AGES_MUS_RENDER_PACKET_VERSION 1u
AGES_ASSERT_SIZE(ages_mus_render_packet, 40);

/* ---- function table --------------------------------------------------------- */
typedef struct ages_mus_api {
    uint32_t size; uint32_t version; /* sizeof(ages_mus_api), AGES_MUS_API_MINOR */

    /* MAIN: parse and validate (the bytes are untrusted), build the maps.
     * Replacing or removing an id that a player or queued command holds is
     * AGES_ERR_STATE (the same rule for every asset kind below). */
    ages_result (AGES_CALL *song_register)(ages_plugin_ctx* ctx, uint64_t song_id, const ages_mus_song_desc* desc);
    /* MAIN */
    ages_result (AGES_CALL *song_unregister)(ages_plugin_ctx* ctx, uint64_t song_id);
    /* READ */
    ages_result (AGES_CALL *song_info)(ages_plugin_ctx* ctx, uint64_t song_id, ages_mus_song_info* out_info);
    /* READ: tracks [first, first + count); *out_total = track count. */
    ages_result (AGES_CALL *song_tracks)(ages_plugin_ctx* ctx, uint64_t song_id, uint32_t first, uint32_t count,
                                         ages_mus_track_info* out_tracks, uint32_t* out_total);
    /* READ: markers of one AGES_MUS_MARKER_* kind in time order. */
    ages_result (AGES_CALL *song_markers)(ages_plugin_ctx* ctx, uint64_t song_id, int32_t kind, uint32_t first,
                                          uint32_t count, ages_mus_marker* out_markers, uint32_t* out_total);
    /* READ: convert positions through the song's maps. */
    ages_result (AGES_CALL *song_convert)(ages_plugin_ctx* ctx, uint64_t song_id, const ages_mus_position* positions,
                                          uint32_t count, ages_mus_time* out_times);

    /* MAIN: PCM for zones and stems. */
    ages_result (AGES_CALL *sample_register)(ages_plugin_ctx* ctx, uint64_t sample_id, const ages_mus_sample_desc* desc);
    /* MAIN */
    ages_result (AGES_CALL *sample_unregister)(ages_plugin_ctx* ctx, uint64_t sample_id);
    /* MAIN: every zone's sample must already be registered; it is then held. */
    ages_result (AGES_CALL *instrument_register)(ages_plugin_ctx* ctx, uint64_t instrument_id,
                                                 const ages_mus_instrument_desc* desc);
    /* MAIN */
    ages_result (AGES_CALL *instrument_unregister)(ages_plugin_ctx* ctx, uint64_t instrument_id);
    /* MAIN */
    ages_result (AGES_CALL *pattern_register)(ages_plugin_ctx* ctx, uint64_t pattern_id,
                                              const ages_mus_pattern_desc* desc);
    /* MAIN */
    ages_result (AGES_CALL *pattern_unregister)(ages_plugin_ctx* ctx, uint64_t pattern_id);

    /* MAIN: allocate everything the player will ever need. */
    ages_result (AGES_CALL *player_create)(ages_plugin_ctx* ctx, const ages_mus_player_desc* desc,
                                           ages_mus_player* out_player);
    /* MAIN-FENCED (this player). */
    ages_result (AGES_CALL *player_destroy)(ages_plugin_ctx* ctx, ages_mus_player player);
    /* MAIN: queue commands; never blocks. A full queue gives
     * AGES_ERR_BUFFER_TOO_SMALL for that entry. */
    ages_result (AGES_CALL *player_post)(ages_plugin_ctx* ctx, const ages_mus_command* commands, uint32_t count);
    /* READ: snapshots of `count` players. */
    ages_result (AGES_CALL *player_state)(ages_plugin_ctx* ctx, const ages_mus_player* players, uint32_t count,
                                          ages_mus_player_state* out_states);
    /* READ: what the player will emit in the next `frames` frames if no further
     * command arrives (pending quantized commands are not simulated). Only kinds
     * BEAT, BAR, SECTION, CHORD, TEXT, NOTE_ON, NOTE_OFF, PULSE, LOOP and TEMPO,
     * selected by kind_mask (bit = 1u << kind). *out_base_frame = frame 0 of the
     * returned offsets. */
    ages_result (AGES_CALL *player_lookahead)(ages_plugin_ctx* ctx, ages_mus_player player, uint32_t frames,
                                              uint32_t kind_mask, ages_mus_event* out_events, uint32_t capacity,
                                              uint32_t* out_count, uint64_t* out_base_frame);

    /* AUDIO: render items [begin, end). Never allocates; a bad handle gets a
     * negative status and silence (no write with MIX). Two calls of n and m
     * frames equal one call of n + m frames, bit for bit. */
    ages_result (AGES_CALL *render_range)(ages_plugin_ctx* ctx, const ages_mus_render_packet* packet, uint32_t begin,
                                          uint32_t end);
} ages_mus_api;
AGES_ASSERT_SIZE(ages_mus_api, 8 + 18 * 8);

AGES_END_C

#endif /* AGES_MUSIC_H */
