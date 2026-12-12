# Audio modulation, analysis and gameplay audio: design (`ages_audiomod`)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES). One engine-neutral library with a Unity binding: a control-rate modulation system (parameters, buses, mixes, generators, patches), gameplay audio zones, layered ambience, a vehicle motor sound simulation, wave tables, and audio analysis (meters, loudness, LKFS, spectrum, pitch, onsets).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, runtime folders fetched into a local copy of the source (§12).

---

## 0. Decisions at a glance

1. **One library, `audiomod`** (`libages_audiomod.so` / `ages_audiomod.dll`), prefix `ages_am_`, C++ `ages::am`, C# `Ages.AudioMod`, package `com.twest.ages.audiomod`.
2. **No link to `audiograph`.** ARCHITECTURE §1: systems never link each other. The *host* connects them: modulation values go into audiograph graph inputs, and audio rendered by audiograph (or any Unity source) is pushed into an analyzer. audiomod only borrows audiograph's threading model (AUDIO and MAIN-FENCED call classes).
3. **Own copies of the small DSP it needs** (LFO, AD envelope, envelope follower, FFT, loudness filters). audiograph's `epic/dsp/` includes its own `src/amath.hpp`, so compiling those files into a second system would drag that system's folder layout along. Moving shared DSP to `native/epic/audio/` is a later clean-up (§14), to be done when tests can run.
4. **Banks are host-owned assets** passed as arrays of POD structs (no file format to parse). The library copies and validates them. After a hot swap the binding registers them again with the same ids (ARCHITECTURE §3 step 4) before `state_load`.
5. **Names are ours.** "Ambience", "layer", "palette", "audio zone", "motor sim", "analyzer". No Epic product names.
6. **Libm is allowed; no determinism claim in 1.0.** `AGES_CAP_DETERMINISTIC` is not set. Randomness uses `ages::Rng` with explicit seeds, so a run repeats on one platform.
7. **No third-party code.** No `.tps` files under any ported folder. The FFT is our own.
8. **Physical units in banks** (seconds, Hz, dB, metres); positions in calls are in host units and converted with `space.meters_per_unit`. Axes come from `ages_space`.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Library skeleton, banks, worlds, parameters, transforms (curves), buses, mixes, patches, LFO and AD generators, value read-back, state save/load |
| M2 | Audio zones (volume, low-pass, reverb, send, override) with priorities and interpolation; layered ambience scheduler |
| M3 | Motor sim (8 component kinds); wave table registry and renderer |
| M4 | Analyzers: meter, loudness, LKFS, spectrum bands, pitch (YIN), onsets; real-time and offline; follower generator fed by a meter |
| M5 | Unity package: components, assets, inspectors, three windows, bridges, validator |

## 2. Port map (UE 5.9 → AGES)

**PORT**: algorithm into `epic/`, renamed, UObject removed. **OWN**: our code. **ENGINE**: binding side. **SKIP**: not used. Paths relative to `Engine/`.

### 2.1 Modulation — `Plugins/Runtime/AudioModulation/Source/AudioModulation`

| UE 5.9 file | Decision | Notes |
|---|---|---|
| `SoundModulationParameter.{h,cpp}` | **PORT** → `epic/mod/parameters.cpp` | The kinds: plain, scaled, volume (dB, floor −100), bipolar, LPF frequency, HPF frequency, additive. Each has a unit conversion and a mix function (below). |
| `SoundModulationValue.{h,cpp}` | **PORT** → `epic/mod/mix_value.cpp` | Linear approach to a target with attack, release and override fade times. |
| `SoundControlBusProxy.cpp` | **PORT** → `epic/mod/modulation.cpp` | Bus value = mix(default) × product of its generators; clamp to [0,1] if the parameter says so. A mix value of "none" leaves the default. |
| `SoundControlBusMixProxy.cpp` | **PORT** → same | Mix instance status (enabled, stopping, stopped), duration, retrigger, stage values kept across re-activation, release to the bus default when stopping. |
| `SoundModulationPatchProxy.cpp` | **PORT** → same | Start from the parameter default, fold each input (bus → transform) with the parameter's mix function; sample-and-hold inputs latch on first evaluation. |
| `AudioModulationSystem.cpp` (`ProcessModulators`) | **PORT** (order) | commands → generators → reset buses and mix generators → bus mixes → patches → publish. |
| `Generators/SoundModulationLFO.cpp` + `SignalProcessing` `DSP/LFO.{h,cpp}` | **PORT** → `epic/mod/lfo.cpp` | Seven shapes, one-shot or loop, advanced once per update (sample rate = 1/dt). |
| `Generators/SoundModulationADEnvelope.cpp` + `DSP/Envelope.{h,cpp}` (`FADEnvelope`) | **PORT** → `epic/mod/ad_envelope.cpp` | Attack/decay with curve factors, looping. |
| `Generators/SoundModulationEnvelopeFollower.cpp` | **ADAPT** | UE taps an audio bus. Here the generator reads the peak of a meter **analyzer** bound with `follower_bind`; gain and invert as in UE; attack/release live in the meter. |
| `AudioModulationStatics`, `Subsystem`, `Destination`, `Settings` | **SKIP** / ENGINE | Our C ABI and Unity components replace them. |
| `<audio-graph>Nodes/*`, `MovieScene*` | **SKIP** | audiograph gets values through graph inputs; cinematics is row 37. |
| `ProfileSerializer`, `Debugger`, `Trace`, address-pattern filters | **SKIP** | Our state blob and editor window; the host passes ids. |

**Mix and conversion rules** (from `SoundModulationParameter.cpp`):

| Kind | Mix `(a, b)` | Normalised v → unit |
|---|---|---|
| plain | `a * b` | `v` |
| scaled | `a * b` | `lerp(min, max, v)` |
| volume | `a * b` | `v > 0 ? 20·log10(v) : min`, clamped |
| bipolar | `a + b − 0.5` | `range·v − range/2` |
| lpf | `min(a, b)` | logarithmic frequency map over [min, max] |
| hpf | `max(a, b)` | logarithmic frequency map |
| additive | `a + b` | `lerp(min, max, v)` |

Transforms on patch inputs come from `Plugins/Runtime/WaveTable` `WaveTableTransform.{h,cpp}` (**PORT** → `epic/mod/transform.cpp`): linear, inverse linear, exp, inverse exp, log, sine quarter, sine full, S-curve, custom keys, table.

### 2.2 Audio zones — `Plugins/AudioGameplayVolume`, `Plugins/AudioGameplay`

| UE 5.9 | Decision | Notes |
|---|---|---|
| `AudioGameplayVolumeSubsystem.cpp` (search, priority sort) | **PORT** → `epic/zones/zones.cpp` | For each payload kind, only the highest-priority zones containing the point apply. |
| `AudioGameplayVolumeListener.cpp` (interpolation) | **PORT** → same | Interior/exterior volume and low-pass interpolate from the moment the settings change. |
| `AudioGameplayVolumeMutator.cpp` (source params) | **PORT** → same | Source gain and low-pass from listener and source membership. We read this file before writing `zones_sources`. |
| `Attenuation/Filter/Reverb/SubmixSend/SubmixOverride VolumeComponent` | **PORT** (settings) | Become payload bits and fields of `ages_am_zone`. |
| `UPrimitiveComponent` containment | **OWN** | Sphere, oriented box, capsule, and convex plane set, tested in the library. |
| Proxy objects, timers, update-rate jitter | **SKIP** | The host decides when to call. |

### 2.3 Layered ambience — `Plugins/Runtime/Soundscape`

| UE 5.9 | Decision | Notes |
|---|---|---|
| `SoundscapeColor.{h,cpp}` (`Update`, `CalculateSpawnParams`, density gate) | **PORT** → `epic/ambience/ambience.cpp` | A "layer": respawn delays, max voices, spawn distance, angle, height clamp, random volume/pitch/fades, duration limit, cull by distance. |
| `SoundScapePalette.{h,cpp}` | **PORT** | A palette is a list of layers with volume, pitch and fade multipliers. |
| `SoundscapeColorPoint.*`, subsystem hash grid | **ADAPT** → `src/point_grid.cpp` (ours) | Tagged world points; density = count near the spawn position. |
| Line traces, `UAudioComponent`, timers | ENGINE | The library emits commands; the host plays, traces and reports voice end. |
| Gameplay-tag playback conditions | **SKIP** | The host starts and stops palettes. |

### 2.4 Motor sim — `Plugins/Runtime/AudioMotorSim`

| UE 5.9 | Decision | Notes |
|---|---|---|
| `AudioMotorModelComponent` (ordered chain, shared runtime context) | **PORT** → `epic/motor/motor.cpp` | Components run in sort order and may change the inputs seen by later ones. |
| `Throttle­State, Boost, Reverse, Resistance, RpmCurve, MotorPhysics, RevLimiter, VelocitySync` | **PORT** → `epic/motor/components.cpp` | Same maths. Speeds cross the ABI in m/s; the ported code converts to what each formula expects (UE passes cm/s and km/h; keep every constant's unit in a comment). |
| `IAudioMotorSimOutput`, debug widgets, `FInstancedStruct` config | ENGINE / OWN | Output struct per motor; config is `ages_am_motor_component`. |

### 2.5 Wave tables — `Plugins/Runtime/WaveTable`

`WaveTableSampler.{h,cpp}` → `epic/table/sampler.cpp` (none/linear/cubic interpolation, one-shot, phase and frequency modulation). `WaveTableSettings` edits (phase, trim, fades, normalise, remove DC) are done by the editor at cook time (**ENGINE**). Importer and bank assets: **SKIP**.

### 2.6 Analysis — `Plugins/Runtime/AudioSynesthesia` and `SignalProcessing`

| UE 5.9 | Decision |
|---|---|
| `MeterAnalyzer` (+ `MeterFactory` results) | **PORT** → `epic/analysis/meter.cpp` |
| `DSP/LoudnessAnalyzer.{h,cpp}`, `LoudnessFactory` | **PORT** → `epic/analysis/loudness.cpp` |
| `LKFSFactory`, `LKFSNRTFactory` (K-weighting, momentary, short-term, gated integrated, loudness range) | **PORT** → `epic/analysis/lkfs.cpp` |
| `SynesthesiaSpectrumAnalyzer`, `ConstantQAnalyzer`, `DSP/ConstantQ.{h,cpp}` | **PORT** → `epic/analysis/spectrum.cpp` |
| `YINPitchDetector` | **PORT** → `epic/analysis/pitch_yin.cpp` |
| `OnsetAnalyzer`, `PeakPicker`, `OnsetNRTFactory` | **PORT** → `epic/analysis/onset.cpp` |
| `FFTPeak`, `AutoCorrelation`, `MaxStrengthPitchTracker` | **SKIP** (YIN covers pitch in 1.0) |
| `AudioFFT`, `FFTAlgorithm`, `VectorFFT` | **OWN** → `src/fft.cpp` (radix-2 real FFT). Keep UE's output scaling in the analyzers. |
| NRT asset classes, `FindNearestByTimestamp`, `InterpolateSorted` | ENGINE (C# over the offline results) |

### 2.7 Left out

- **`Plugins/Experimental/Subsonic`** (event collections that drive `UAudioComponent`s and generator parameter stores): experimental in 5.9, almost entirely UObject binding and component actions. Unity has Audio Random Container and events. Revisit if it leaves Experimental.
- Reverb, send and submix **processing**: Unity's mixer does it. The library only says which reverb asset and what level apply.
- Editor modules and Slate debuggers.

---

## 3. Library and folders

```
native/systems/audiomod/
  include/ages/ages_audiomod.h     public C API (ours)
  CMakeLists.txt                   ours (globs src/ and tests/)
  src/                             our code (MIT)
    am_internal.hpp                module interfaces between tracks (ours)
    plugin.cpp  state.cpp          descriptor, table, chunks           (A)
    bank.cpp  world.cpp            bank validation, worlds, read-back  (A)
    point_grid.cpp                 ambience points                     (A)
    fft.cpp  analyzer.cpp          FFT; analyzer objects, ring, seqlock (B)
    motor_api.cpp  table_api.cpp   motor and table objects             (B)
  epic/                            derived code (EULA only)
    mod/ zones/ ambience/          (A)
    motor/ table/ analysis/        (B)
  tests/                           (C)
native/tests/headers/check_audiomod_headers.sh   (C)
native/hosts/cli/scenarios_audiomod.c            (C)
Packages/com.twest.ages.audiomod/                (D)
```

`ages_add_system` compiles `epic/**` automatically. A binary that links `epic/` is covered by the EULA as a whole (ARCHITECTURE §1a). `src/` may include this system's own `epic/` headers.

## 4. C ABI

Defined in `native/systems/audiomod/include/ages/ages_audiomod.h`.

| Group | Functions | Class |
|---|---|---|
| Banks | `bank_register`, `bank_unregister` | MAIN |
| Worlds | `world_create`, `world_destroy`, `world_update` | MAIN |
| Mixing | `mix_activate`, `mix_deactivate`, `mix_set_stages`, `bus_set_value`, `bus_clear_value`, `generator_retrigger`, `follower_bind` | MAIN |
| Values | `values_read` | READ |
| Zones | `zone_set`, `zone_remove`, `listener_update` | MAIN |
| Zones | `zones_sources` | RANGE |
| Ambience | `palette_start`, `palette_stop`, `points_set`, `ambience_update`, `voice_ended`, `voice_moved` | MAIN |
| Motors | `motor_create`, `motor_destroy`, `motor_reset` | MAIN |
| Motors | `motors_update` | RANGE (a motor appears in only one range) |
| Tables | `table_register`, `table_unregister` | MAIN (unregister: MAIN-FENCED) |
| Tables | `table_render` | AUDIO |
| Analysis | `analyzer_create` | MAIN |
| Analysis | `analyzer_destroy` | MAIN-FENCED |
| Analysis | `analyzer_push` | AUDIO (one producer per analyzer) |
| Analysis | `analyzer_read` | READ |
| Analysis | `analyze_offline` | MAIN |

Ids: banks, buses, mixes, patches, generators, zones, palettes, layers and tables use host-chosen 32-bit ids (name ids are fine). Worlds, motors and analyzers are 64-bit handles.

## 5. Threading

Libraries own no threads and audiomod uses no `parallel_for`. `analyzer_push` follows audiograph's AUDIO rules: no allocation, lock, system call or host callback. Results are published with a sequence counter (odd while writing); `analyzer_read` retries. `state_save`/`state_load` are MAIN-FENCED: the binding stops audio calls first.

## 6. State and hot swap

| Chunk | Content |
|---|---|
| `AMWD` | per world: bank id, bus mix values, mix instances (status, time left, stage values and fades), generator phase/envelope/hold, patch sample-and-hold, follower bindings, zones, listener interpolation, active palettes, voices, layer timers, RNG |
| `AMMO` | per motor: components, runtime context, component state |
| `AMAN` | per analyzer: its description only. DSP history restarts after a swap (meters re-settle). |

Banks, tables and ambience points are host assets and are registered again by the binding. `state_load` of a world whose bank is missing fails with `AGES_ERR_NOT_FOUND`, so the swap rolls back.

## 7. Unity binding

**Package** `Packages/com.twest.ages.audiomod`: `Runtime/Generated/AgesAudiomod.g.cs` (from `gen_bindings.py`), `Runtime/`, `Editor/`, `Plugins/<os>/x86_64/`, EULA, README with the fork notice (ARCHITECTURE §1a).

**Assets** (`Assets/Create/AGES/Audio Modulation/…`): Modulation Parameter, Control Bus, Bus Mix, Generator (LFO, AD, Follower), Patch, Modulation Bank, Ambience Layer, Ambience Palette, Motor Model, Wave Table, Analysis Result.

**Components:** `AudioModWorld`, `ModulationDestination` (applies a bus or patch value to `AudioSource` volume or pitch, low/high-pass cutoff, or an `AudioMixer` exposed parameter), `AudioZone` (collider-like shapes with gizmos), `AudioZoneListener`, `ZoneAffectedSource`, `AmbiencePlayer` (pools `AudioSource`s, runs traces, reports voice end), `MotorSound` (feeds inputs, drives layered loops), `AudioAnalyzerTap` (`OnAudioFilterRead` → `analyzer_push`, no allocation).

**Bridge to audiograph:** a separate assembly with a version define on `com.twest.ages.audiograph`: `ModulationToGraphInput` writes values to a graph instance's float inputs. Neither native library knows about the other.

**Hot swap:** the binding needs a small audio fence (a flag plus an in-flight counter) around `analyzer_push` and `table_render`, as audiograph does.

**Editor windows** (docs/EDITOR-UX.md; all `AgesWindow`, UI Toolkit):

| Window | Content |
|---|---|
| `Window/AGES/Audio Modulation/Mixing Debugger` | buses × active mixes grid with live values, mix activate/deactivate buttons, `PlotView` of selected buses and patches, zone stack at the listener, library status chip |
| `…/Motor Lab` | throttle, brake, speed and boost controls driving a Motor Model without Play mode; RPM, gear and event plot |
| `…/Audio Analysis` | pick an `AudioClip`, run offline analyzers, `TimelineStrip` + plots, save an Analysis Result asset |

Inspectors derive from `AgesInspector` with inline validation (missing bus, parameter kind mismatch, zero attack, empty palette). `AudioZone` has Scene view handles.

## 8. Dependencies on systems already on `main`

| Needs | From |
|---|---|
| ABI, loader, `ages_core` (host, arrays, handle pool, blob, RNG) | first system |
| `com.twest.ages` binding core, `gen_bindings.py` | first system |
| `com.twest.ages.editor` kit | editor track |
| AUDIO / MAIN-FENCED call classes | ARCHITECTURE §4 (added by audiograph) |
| `audiograph` (optional bridge only) | built |

`sobj` tags and `sky` are not needed.

## 9. Tests and validator

**Native** (`tests/`, ctest `ages_audiomod_<name>`):
`bank_validate` (bad indices, NaN, sizes), `parameters` (conversion round trips and the mix table above), `mix_fade` (attack, release, override timing), `patch`, `lfo`, `ad_envelope`, `zones` (priority, interpolation, shapes), `ambience` (voice cap, delays, cull, seeded repeat), `motor_*` per component, `table_render`, `meter`, `lkfs` (a 1 kHz sine at a known dBFS), `spectrum`, `pitch`, `onset`, `state_roundtrip`, `fuzz_state`, `realtime` (no heap calls inside AUDIO functions).

**CLI:** `scenarios_audiomod.c`, scenario `audiomod` for `swaptest` (a mix fade in progress across the swap; hashes must match).

**Header check:** `native/tests/headers/check_audiomod_headers.sh`, `-Wpadded -Werror`, gcc/clang/MinGW.

**Unity validator:** `Ages.AudioMod.Editor.Validation.Run` logs `AGES-PASS`/`AGES-FAIL`: struct layouts, library load, cook of a sample bank, a mix fade sampled against expected values, a zone crossing, a motor run through all gears, offline analysis of a generated tone, swap mid-fade.

## 10. Limits (1.0)

16 worlds, 512 buses, 256 mixes, 64 stages per mix, 512 patches, 8 inputs per patch, 256 generators, 1024 zones, 64 palettes, 256 voices per world, 1024 motors, 128 analyzers, 8 channels, FFT up to 16384.

## 11. Licensing

Derived code: `native/systems/audiomod/epic/` and, if any C# is ported, `Packages/com.twest.ages.audiomod/Runtime/EpicDerived/`, each file with the ARCHITECTURE §1a header above Epic's notice. Our code is MIT. No GPL/LGPL, no third-party libraries. Each track records its ported files in its section of `docs/SOURCES.md`.

## 12. Source files

Under `Engine/Plugins/`:
`Runtime/AudioModulation/Source`, `Runtime/AudioSynesthesia/Source`, `AudioGameplayVolume/Source`, `AudioGameplay/Source`, `Runtime/Soundscape/Source`, `Runtime/AudioMotorSim/Source`, `Runtime/WaveTable/Source`, `Experimental/Subsonic/Source/SubsonicCore/Public` (read only to justify leaving it out). `SignalProcessing` was already cached under `Engine/Source/Runtime/`.

## 13. Risks

- **Control rate is the frame rate.** UE evaluates modulation on the audio render thread; we evaluate in `world_update`. Long frames make fades coarse. The binding may call `world_update` with fixed sub-steps.
- **Unity cannot apply every value everywhere** (no per-source submix send). The bridge documents which destinations exist.
- **Motor unit mix-ups** (cm/s, km/h, normalised RPM) are the main porting hazard; tests must pin numbers.
- **`OnAudioFilterRead`** is a managed audio callback; keep it allocation free.

## 14. Later

Move shared audio DSP (FFT, envelope follower, filters) to `native/epic/audio/` and use it from both audio systems; the other pitch detectors; Constant-Q kernels at higher quality; Subsonic-style event collections; determinism across platforms.
