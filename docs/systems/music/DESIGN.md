# Music: design (ages_music)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **music**. Interactive music for games: MIDI songs, a sample-accurate music clock with tempo, bars, beats and sections, beat-synced commands and events, step sequencers, synced audio stems and a sample-playing instrument.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, under `Engine/Plugins/Runtime/{Harmonix,MusicEnvironment}`. Those two folder names appear in this document and in file headers only, never in our package, namespace, class, file or UI names.

## 0. Decisions at a glance

1. **One system library, `music`** (`libages_music.so` / `ages_music.dll`), system name `music`, API 1.0, state schema 1.
2. **The library renders its own audio.** A *player* is one clock, its sources (song tracks, patterns, live notes, stems) and a pool of sampler voices. `render_range` advances players and writes interleaved float audio plus events. The threading model is the one `audiograph` already uses: MAIN, MAIN-FENCED, READ and AUDIO.
3. **No link to `audiograph`.** Systems never link each other (ARCHITECTURE §1). Where a project wants a graph to react to the beat, the host reads `player_lookahead` and posts `audiograph` triggers with `at_frame`.
4. **Songs are standard MIDI files.** The library parses the `.mid` bytes itself and derives the tempo, bar, beat, section and chord maps from them. There is no custom song format. Bytes are untrusted and fuzzed.
5. **Quantized commands are the interactive-music API.** Every command can wait for the next bar, beat or note subdivision, and the library applies it on the audio thread. Section jumps, loops, stem fades, track mutes and transposes are all commands.
6. **The third-party pitch shifter is never ported** (and its folder is never opened). Pitch is changed by resampling. Tempo-independent time stretch is our own WSOLA code at milestone M3.
7. **Unity playback uses `OnAudioFilterRead`**, calling the table's function pointer from the audio thread. No second native plugin and no new `DllImport`.

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | MIDI load; tempo/bar/beat/section/chord maps; clock (play, stop, pause, seek, loop, speed, tempo); quantized commands; bar/beat/section/note events; clock-only players; state save/load |
| M2 | Sampler instruments (key zones, velocity layers, 2 envelopes, 2 LFOs, filter, pan, voice stealing); song tracks play instruments; step sequencer patterns; synced stems; metronome; `player_lookahead` |
| M3 | WSOLA time stretch for stems and zones; stutter sequencer; pulse generator; note filters; portamento |
| M4 | Editor tools: song inspector, instrument editor, pattern editor, live debugger; `audiograph` bridge; samples |

**Out of scope**

| Left out | Why |
|---|---|
| `HarmonixDsp/**/Stretchers/**`, `StretcherAndPitchShifter*` (factory, config, base class) | Wraps `smbPitchShift`, whose licence sits under a restricted folder (SCOPE-ALL §2.3). Our resampling and WSOLA replace it |
| Streaming sample playback (`StreamingAudioRendererV2`, `Streaming/`, compressed decode) | The host hands the library PCM |
| Graph node wrappers (`HarmonixMetasound/Nodes` vertex interfaces, data-type registration, analyzers) | Bound to UE's graph system. Only the behaviour inside the listed operators is ported |
| Audio effects (delay, distortion, tape stop, DJ filter, bit crusher, FIR, FFT and multiband analysis) | `audiograph` and `audiomod` own effects and analysis |
| MIDI file writing, MIDI hardware (`MIDIDevice` plugin) | Export is not a game need; the host passes live notes as commands |
| Blueprint libraries, developer settings, property utilities, UObject asset classes, world subsystems | Engine layer |
| Every `*Editor` and `*Tests` module | Our own editor and tests |
| Multi-threaded sampler synchroniser | Players are already independent items of `render_range` |

## 2. Port map

**How far this map is verified:** the file names in it were checked against the full local 5.9.0 tree. Most decisions rest on the file listing, sizes and the main headers; most `.cpp` files have **not** been read.

**Where the first versions differ from the plan** (each is open to be replaced by the port the map names):

| Map row | As written |
|---|---|
| `MusicTransport`, `MusicSeekRequest` (PORT) | Own transport and seek code in `src/commands.cpp`; these sources were not read |
| `MidiStream`, track, channel and note filters (PORT) | No MIDI stream type; the filters are not written. Stuck-note handling is in `epic/seq/sequencer.hpp` |
| Metronome, subdivision and quantize nodes; transport wave player (ADAPT) | Own code: `src/quantize.cpp`, `src/playhead.cpp`, stem alignment in `src/commands.cpp` |
| `FusionSampler`, `FusionVoice`, `FusionPatch` (ADAPT) | Only the voice stealing order is taken from `FusionVoicePool`; voices and zone selection are written to our header |
| `Ramper`, `GainTable`, `GainMatrix`, `Panner` (PORT) | Own linear ramps and equal-power pan |
| Stutter sequencer, portamento, note filters, WSOLA (M3) | Not written |

Legend: **PORT** algorithm ported into `native/systems/music/epic/`. **ADAPT** ported but restructured. **OWN** our code. **SKIP** not used. Paths are relative to `Engine/Plugins/Runtime/Harmonix/Source/`. Sizes are approximate source lines of the `.cpp`.

### 2.1 MIDI and song maps (`epic/midi/`)

| UE 5.9 source (`HarmonixMidi/`) | Lines | Decision | Notes |
|---|---|---|---|
| `MidiReader.{h,cpp}`, `Internal/.../VarLenNumber.h` | 870 | **PORT** | SMF format 0/1 parser. Every length and index is bounds-checked; errors become `AGES_ERR_CORRUPT_DATA` plus a log line |
| `MidiFile.{h,cpp}` (load half), `MidiTrack`, `MidiEvent`, `MidiMsg`, `MidiConstants` | 1700 | **ADAPT** | Rescale to 960 ticks per quarter note. Strings in one pool. `UMidiFile` object layer dropped |
| `TempoMap`, `BarMap`, `BeatMap`, `SectionMap`, `ChordMap`, `MusicMapBase` | 1400 | **PORT** | `TickToMs`/`MsToTick`, bar and beat arithmetic with count-in |
| `SongMaps`, `SongMapReceiver` | 1600 | **ADAPT** | Track-name conventions kept: `BEAT`/`PULSE`, `SECTION(S)`, `CHORD(S)`. A beat map is synthesised when no beat track exists |
| `MidiSongPos`, `MusicTimeSpan`, `MusicTimeSpecifier`, `MidiCursor` | 860 | **PORT** | Position structs, durations in musical units, `bar:beat` parsing |
| `MidiWriter`, `Blueprint/`, `MidiVoiceId`, `MidiReceiver` | — | **SKIP** (voice ids: OWN) | |

### 2.2 Clock and sequencing (`epic/clock/`, `epic/seq/`)

| UE 5.9 source (`HarmonixMetasound/`) | Lines | Decision | Notes |
|---|---|---|---|
| `DataTypes/MidiClock`, `MidiClockEvent` | 1100 | **PORT** | Block of 128 frames (`kMidiGranularity`), advance by tempo map × speed, persistent and transient loops, seek, per-block clock events |
| `DataTypes/MusicTransport`, `MusicSeekRequest` | 400 | **PORT** | Transport state machine and seek targets |
| `DataTypes/MidiStream`, `MidiOps/{StuckNoteGuard,MidiTrackFilter,MidiChannelFilter,MidiNoteFilter}` | 450 | **PORT** | Note events with voice ids; note-offs are never lost across seek, loop or mute |
| `Nodes/MidiPlayerNode` | 690 | **ADAPT** | Clock events to note events from the song's tracks |
| `DataTypes/MidiStepSequence`, `Nodes/StepSequencePlayerNode` | 1500 | **ADAPT** | Pages, rows, tied cells, step size, auto page |
| `Nodes/{MetronomeNode,MidiClockSubdivisionTriggerNode,MidiQuantizeTriggerNode}` | 970 | **ADAPT** | Become the `PULSE` event and the command quantizer |
| `Nodes/MidiStreamTransposerNode`, `Nodes/TransportWavePlayerControllerNode` | 450 | **ADAPT** | Transpose; stem start offset from the clock position |
| `Nodes/StutterSequencerNode`, `DataTypes/MidiStutterSequence`, `MidiOps/PulseGenerator` | 770 | **ADAPT** (M3) | |
| `Components/MusicClockComponent`, `MusicTempometerComponent`, `MusicTimer*`, `MusicClock/` | ~2500 | **OWN** | The Unity components are written fresh against `player_state` and events. Read for behaviour only |
| `MusicEnvironment/` (clock source manager, metronome, music handle) | ~2.8k | **OWN** | Same: a clock-source registry in C# |

### 2.3 Sampler (`epic/sampler/`)

| UE 5.9 source (`HarmonixDsp/`) | Lines | Decision | Notes |
|---|---|---|---|
| `FusionSampler/{FusionSampler,FusionVoice,FusionVoicePool,FusionPatch}` | 4000 | **ADAPT** | Note on/off, zone selection (layers, random, random without repeat, cycle), voice priority and stealing, note-off zones, pitch bend, start offset, portamento (M3). Pitch shifter and streaming paths removed |
| `FusionSampler/Settings/*` | 300 | **ADAPT** | Become `ages_mus_instrument_desc` |
| `Modulators/{Adsr,Lfo,Modulator}` | 500 | **PORT** | Curved ADSR, tempo-synced LFO |
| `Effects/BiquadFilter`, `Ramper`, `GainTable`, `GainMatrix`, `Panner` | 1200 | **PORT** (stereo and mono; `GainMatrix` only what these need) | No surround panning |
| `AliasFusionVoice`, `SingletonFusionVoicePool`, `MorphingLfo`, `VirtualInstrument` | — | **SKIP** | |

Read the `.tps` files and each file's first lines before porting. The only `.tps` under these folders is `Stretchers/smbPitchShift.tps`, which is on the never-open list. Every ported file carries the derived-file header (see `docs/dev/README.md`) and is listed in `docs/SOURCES.md`.

## 3. Architecture

```
 host main thread                      host audio thread
 ----------------                      -----------------
 song/sample/instrument/pattern        render_range(packet, begin, end)
   register                              per player:
 player_create / destroy                   drain command queue
 player_post  ──SPSC queue──────────▶      every 128-frame block:
 player_state ◀──seqlock snapshot────        apply due quantized commands
 player_lookahead                            advance clock  ─▶ clock events
                                             sequencers     ─▶ note events
                                             sampler voices + stems ─▶ audio
 binding drains events ◀──ring──────────   write item events
```

- **Time base.** Ticks are 960 per quarter note. The clock moves in blocks of 128 frames; surplus frames carry over, so two calls of *n* and *m* frames equal one call of *n + m* bit for bit (as `audiograph`).
- **Quantization.** A command with `quantize != NONE` is held until the first block whose tick range crosses the next boundary of that unit. Bar and beat boundaries come from the bar and beat maps, so they follow time-signature changes. A tagged command produces a `CUE` event when it takes effect.
- **Players are independent.** Layers that must stay locked belong in one player (several song tracks, patterns and stems share its clock).
- **Clock-only players** (no instruments, `out == NULL`) drive gameplay timing. A song with no MIDI bytes is a bare tempo and time signature.
- **Voice limit** per player (`max_voices`, default 64, hard 256). All memory is allocated at `player_create`; `render_range` never allocates, locks or calls the host.
- **Asset lifetime.** Posting a command that names an asset takes a reference on the MAIN thread. `*_unregister` returns `AGES_ERR_STATE` while a player or a queued command holds the asset.
- **Determinism** (`AGES_CAP_DETERMINISTIC`): `ages_core` maths only, seeded xoshiro for random zone selection, tick accumulation in `double` with no fast-math.

## 4. C ABI

`native/systems/music/include/ages/ages_music.h` is the contract: assets (song, sample, instrument, pattern), players, the command and event records, the audio render packet and the function table. Our own code, MIT.

Internal seam between the clock, plugin, render loop side and the sampler, stems side: `native/systems/music/src/synth.h`, also ours.

**State blob** (schema 1). Chunks: `GENS` (handle generations), then per player `PLYR` (desc, song/instrument/pattern/stem ids, clock, transport, mutes, gains, sequencer cursors, the unplayed part of the current block), `CMDQ` (waiting and queued commands) and `VOIC` (RNG, track gains, voices and stems). Songs, samples, instruments and patterns are host-owned: the host re-registers them under the same ids before `state_load`. A hot swap needs the audio fence.

## 5. Unity binding (`com.twest.ages.music`, namespace `Ages.Music`)

Depends on `com.twest.ages` and `com.twest.ages.editor`. The `audiograph` bridge is a separate assembly that only compiles when `com.twest.ages.audiograph` is present (asmdef `versionDefines`).

| Piece | Role |
|---|---|
| `AgesSong` | ScriptableObject made by a `ScriptedImporter` for `.mid`/`.midi`: the raw bytes plus cached info (tracks, sections, tempo) |
| `AgesInstrument` | Key zones referencing `AudioClip`s, envelopes, LFOs, filter |
| `AgesPattern` | Step sequencer grid |
| `AgesMusicWorld` | Opens the `music` system, registers assets lazily (ids from asset GUIDs, FNV-1a-64), drains events, runs the audio fence for hot swap |
| `AgesMusicPlayer` | Component with an `AudioSource`; renders in `OnAudioFilterRead`; `Play/Stop/Seek/JumpToSection/Post`; track-to-instrument table; C# events and `UnityEvent`s for bar, beat, section, cue |
| `AgesMusicClock` | Read-only song position for gameplay and animation: bar, beat, phase in the beat and bar, seconds to next boundary, all compensated for output latency |
| `AgesMusicBeatSync` | Small component: fires a `UnityEvent` or drives an Animator parameter every chosen subdivision |

**Audio thread.** `OnAudioFilterRead` pins nothing and allocates nothing: it calls `render_range` through the cached function pointer with a preallocated packet and writes events into a preallocated ring. The audio fence is an `Interlocked` flag pair: the main thread raises "fenced" and waits for "not rendering"; the callback outputs silence while fenced. **Known limit:** a managed audio callback can be paused by a garbage collection; a native shim is a later option if the debugger's underrun counter shows it matters.

**Latency.** Events and `player_state` describe audio that has not been heard yet. The binding subtracts `AudioSettings` buffer latency (user-adjustable offset) when it dispatches events and reports positions.

**Editor tools** (docs/EDITOR-UX.md, all `AgesWindow`/`AgesInspector`, no modal dialogs):

| Tool | Menu | Content |
|---|---|---|
| Song inspector | — | `TimelineStrip` of bars and sections, track list with mute and instrument preview, tempo and signature, preview transport |
| Instrument editor | `Window/AGES/Music/Instrument Editor` | Key × velocity map, drag clips onto keys, zone inspector, on-screen keyboard |
| Pattern editor | `Window/AGES/Music/Pattern Editor` | Step grid with pages, ties, row notes, live play |
| Music Debugger | `Window/AGES/Music/Debugger` | Players, bar:beat, section, queued cues, voices, event log, render time, library status |

Create menu `Assets/Create/AGES/Music/…`; objects `GameObject/AGES/Music/…`; every type has an icon and `[HelpURL]`. Validation with fix buttons: zone with no clip, streaming clip, overlapping `SECTION` tracks, song track with notes but no instrument.

**Player builds** carry the EULA notice and files exactly as `com.twest.ages.audiograph` does (ARCHITECTURE §1a). C# is our own (MIT); there is no `EpicDerived/` folder.

## 6. Dependencies

On `main` already: `ages_core`, loader, ABI headers, `com.twest.ages` (binding core, `gen_bindings.py`), `com.twest.ages.editor`, and `audiograph` (optional at the host level only). Nothing else is needed. The sampler uses its own ported DSP helpers, so `audiograph/epic/dsp` does not have to move to `native/epic/audio/`.

## 7. Tests and validator

**ctest** (`ages_music_*`):

| Test | Proves |
|---|---|
| `maps` (A) | Hand-built MIDI files: tempo changes, 3/4 and 7/8, count-in, sections, chords; tick↔ms and bar:beat round trips |
| `clock` (A) | Play/pause/seek/loop; events at expected frames at 44.1 and 48 kHz; *n + m* equals *n+m* frames |
| `quantize` (A) | Every unit, across a time-signature change and a loop point |
| `notes` (A) | No stuck notes after seek, loop, mute, stop, transpose change |
| `sampler` (B) | Zone selection, envelope shape, stealing, pitch ratio, golden hashes |
| `state` (C) | Save/load mid-note, then bit-identical audio to an uninterrupted run |
| `realtime` (C) | No allocation inside `render_range` (`--wrap=malloc`) |
| `concurrency` (C) | `player_post` and `player_state` while rendering, under TSan |
| `fuzz_midi`, `fuzz_state` (C) | Random and mutated blobs never crash |
| `header` (C) | `ages_music.h` compiles as C11 and C++17 with `-Wpadded -Werror` |

**CLI host** (`native/hosts/cli/scenarios_music.c`, C): a song and a synthetic instrument, commands posted over time, hot swap every N blocks, state compared with an uninterrupted run.

**Unity validator** (`Ages.Music.Editor.Tests`, batch, `AGES-PASS`/`AGES-FAIL`): layout dump check, import a generated `.mid`, play offline and compare the event list, hot swap with the fence, `editor.audit`, `editor.windows`, `editor.undo`.

## 8. Risks

| Risk | Mitigation |
|---|---|
| Managed audio callback underruns | Underrun counter in the debugger; native shim later (generalise the `audiograph` shim) |
| Block-of-128 note timing (2.7 ms at 48 kHz) | Kept from the source; sample-offset note starts are a contained later change |
| Event latency compensation differs per platform | User offset on the world, a tap-to-calibrate sample |
| Porting size (about 25k lines of source in the closure) | M1 needs only maps, clock and commands; the sampler is a separate track |
| Patents (time stretch, tempo-synced playback) | WSOLA from the 1993 published method; a freedom-to-operate check covers it (SCOPE-ALL §2.1) |

## 9. Open questions

1. MIDI importer claims `.mid`/`.midi`. Another installed MIDI package would conflict; the importer can then switch to an explicit "Convert" menu command.
2. Is WSOLA time stretch (M3) wanted at all, or are resampled pitch and per-tempo stem renders enough?
