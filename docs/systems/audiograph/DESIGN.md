# Procedural audio graph: design (`ages_audiograph`)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES). A block-based, sample-accurate audio graph runtime and its node library (graph-audio-style, ported from UE 5.9), as one engine-neutral library, plus a Unity binding that plays it on Unity's audio thread.

The contracts are committed and compile-checked:

| File | What it is |
|---|---|
| `native/systems/audiograph/include/ages/ages_audiograph.h` | Public C API: graph blob format, buffers, op catalogue queries, instances, command queue, render packet, events, listener helper. 18 functions. |
| `native/systems/audiograph/src/ag_op.hpp` | Internal C++ op framework: settings, slot value types, `Rel<T>`/`Carver` (position-independent state), `OpDesc`, catalogue tables, runtime helpers ops call |
| `native/systems/audiograph/epic/include/ag/trigger.hpp` | `ages::ag::Trigger`: 5.9 `FTrigger` with a fixed 64-frame array, flat and pointer-free |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_audiograph_headers.sh` (public header: gcc, clang, MinGW; C11 and C++17; `-Wpadded -Werror`. Internal contracts: C++17 `-Werror` on all three compilers.) Result at commit: `AGES-PASS audiograph headers`. `scripts/gen_bindings.py` parses the header into `Packages/com.twest.ages.audiograph/Runtime/Generated/AgesAudiograph.g.cs` (namespace `Ages.Audiograph`, 25 structs), and its layout dump compiles and matches every `AGES_ASSERT_SIZE`.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched into a local copy of the source (§13).

---

## 0. Decisions at a glance

1. **One system library, `audiograph`** (`libages_audiograph.so` / `ages_audiograph.dll`). The DSP library (ported `SignalProcessing`) is compiled into it, not a separate DLL: nothing else needs it yet, and a second DLL would double the hot-swap surface. When `audiomod` (row 12) or `music` (row 27) need the same DSP, `epic/dsp/` moves to `native/epic/audio/` (shared ported code) with no API change.
2. **Port the 5.9 operator semantics; replace the UObject/reflection layer with a pointer-free blob and an arena.** UE's document → `FFrontendGraph` → `FOperatorBuilder` → `FGraphOperator` becomes: editor compiles a flat blob → `graph_register` validates and builds an execution plan → `instance_create` lays out one arena per voice → `render_range` runs ops in plan order per block. Data references (shared pointers between operators) become typed **slots** in the arena.
3. **Position-independent operator state.** Every op's state is one block of the instance arena with no pointers inside (buffers are `Rel<T>` offsets from the op's own base). The runtime saves, restores and migrates state as raw bytes per node, keyed by the node's stable editor uid. This one rule gives click-free hot swap, live graph editing and save games together.
4. **The audio thread is a first-class caller.** A new marking, **AUDIO** (a RANGE entry for real-time threads), runs concurrently with the control thread. Commands go through a lock-free per-instance queue; triggers can be scheduled to an exact absolute frame. Hot swap uses a **fence with a pre-rendered reserve** in the binding, so audio continues bit-exactly across a swap. This extends ARCHITECTURE §3 and §4.
5. **The library is the single source of truth for the node catalogue.** Editors query ops, vertices, defaults, enums and descriptions at runtime (`op_count/op_info/op_vertex/enum_entries`); the Unity Graph Toolkit editor has one generic node class whose ports come from the catalogue.
6. **Wave players read host PCM.** No decoders are ported (Ogg/Vorbis, Opus, Bink, Oodle stay out). The host registers decoded PCM (`buffer_register`, f32 or s16, zero-copy with `RETAIN`); Unity gives it from `AudioClip.GetData`.
7. **Deterministic by construction.** Scalar DSP paths only in 1.0 (no ISPC, no FMA, `-ffp-contract=off`), our own deterministic `exp/log/pow/tan/tanh/sin/cos` (`src/amath`), seeded xoshiro PRNG per node. Golden WAV hashes on Linux in M1; `AGES_CAP_DETERMINISTIC` only after a Linux/Windows comparison.
8. **No libraries own threads; no `parallel_for` needed.** Nothing in a MAIN call needs parallel work (graph validation and arena layout are linear and small). Rendering is the RANGE work, already split per voice. **No ABI addition is proposed for threads.**
9. **No MPL code.** Nothing in the ported closure uses Eigen or fTetWild (checked by include closure, §2.6), so the MPL question does not touch this system.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Runtime core (blob, plan, arena, render loop, queue, events, state) + **11 ops**: sine and saw oscillators, ADSR, biquad, gain (multiply audio by float), mixer, wave player, trigger repeat, random, delay, plate reverb. Rendered offline by `ages_ag_render` into WAV files; golden hashes bit-compared on Linux. `swaptest audiograph` MATCH. Allocation-counting test passes. |
| M2 | The full 5.9 standard node set (§2.4, about 190 op variants), arrays, variables, enums; fuzzed blob loader (100k mutations, no crash); live graph update (`AGES_AG_REGISTER_LIVE_UPDATE`); catalogue complete. |
| M3 | Unity: native audio playback of **64 voices at 48 kHz without glitches** (per-voice `AudioSource` path and mixer-bus path); hot swap during playback with **no click** (bit-exact continuation through the fence). |
| M4 | Graph Toolkit editor: authoring, compile to blob, live meters and probes, inspector for graph inputs. |
| later | Synthesis plugin DSP (row 6 of the notes: granulator, wavetable, synth voices), wave tables (`Engine` WaveTable nodes), host-streamed buffers for long music, SSE2 paths, ISPC kernels, host-settable arrays. |

**Out of scope:** UE's asset classes and audio-component glue (`Engine` UObjects, `the UE audio graph source asset`, subsystems), the editor (`Editor`), the frontend registry, search, document controllers and transforms, the operator cache, the audio mixer (Unity's mixer replaces it), send/receive transmission, analyzers' UObject plumbing, print/log nodes (no logging on the audio thread), the wave writer (file I/O on the audio thread), decoders.

---

## 2. Port map (UE 5.9 → AGES)

Legend as in the animation design: **PORT** (algorithm and layout ported into `epic/`, renamed, UObject removed), **ADAPT** (ported but restructured: no virtuals, no `TArray`, fixed capacities, arena storage), **OWN** (our code replaces it), **ENGINE** (binding side), **SKIP**. Paths are relative to `Engine/`. Line counts are of the files fetched (`.h` + `.cpp`).

### 2.1 Graph core (`Plugins/Runtime/<audio-graph>/Source/GraphCore`, 79 files)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `OperatorInterface.h`, `ExecutableOperator.h` | 196+359 | **ADAPT** → `ag_op.hpp` (ours) + per-op functions | `IOperator` already hands out plain `FExecuteFunction`/`FPostExecuteFunction`/`FResetFunction` pointers; we keep exactly that shape as `OpDesc` function pointers, with no virtuals (`__cxa_pure_virtual` would pull libstdc++). `BindInputs/BindOutputs` become slot tables the runtime builds. |
| `GraphOperator.cpp/.h` | 243+96 | **ADAPT** → `src/plan.cpp`, `src/render.cpp` | Execute stack in node order, post-execute stack in **reverse** order, reset stack in node order. Kept verbatim as semantics. |
| `OperatorBuilder.cpp/.h`, `GraphAlgo.cpp/.h`, `GraphLinter.cpp` | 735+185+493+311+235 | **ADAPT** → `src/plan.cpp` | Validation (vertices exist, edge types match, no duplicate inputs, no cycles), depth-first topological sort, unconnected inputs take their default literal, output routing. The builder's error objects become log lines plus `AGES_ERR_CORRUPT_DATA`. Pruning is off in 5.9 (`PruneNodes` commented out); we keep it off. |
| `Source/Runtime/SignalProcessing/Public/DSP/DirectedGraphAlgo.h`, `Private/DirectedGraphAlgo.cpp` | 140+461 | **PORT** → `epic/graph/graph_algo.cpp` | The depth-first and Kahn topological sorts the builder calls, over index arrays instead of `TArray`/`TMap`. Deterministic order (ties by node index). |
| `OperatorSettings.cpp/.h` | 138+119 | **PORT** → `epic/graph/settings.cpp` | Block frames = round(sample_rate / block_rate) to a multiple of 4, clamped to [4, 16384]; fallback 48 kHz. |
| `AudioBuffer.h` | 165 | **OWN** | A slot of `block_frames` floats, 16-byte aligned. |
| `DataReference*.h`, `Vertex*.cpp/.h`, `DataFactory.h`, `Literal.cpp/.h` | ~6.5k | **OWN** (read for semantics) | Typed slots + bindings replace the reference/vertex-data machinery. Literal rules kept: a literal of the wrong type for an input is a build error; `None` constructs the type's default; array literals construct arrays. `EVertexAccessType::Value` becomes `AGES_AG_VERTEX_CONSTRUCTOR` (read once at create). |
| `VariableNodes.h/.cpp`, `Variable.h` | 566+97+149 | **ADAPT** → `epic/graph/variable_ops.cpp` | Set (mutator), Get (accessor), Get Delayed (deferred accessor: previous block's value, copied in post-execute). The compiler adds order edges: Set before Get, Get Delayed before Set. |
| `Environment.*`, `RenderCost.*`, `ProfilingOperator.*`, `ThreadLocalDebug.*`, `Trace.*` | ~1.1k | **SKIP** / OWN | Environment keys (instance id, graph hierarchy) become `instance_desc` fields; profiling is the host's job (no host calls on the audio thread). |
| `DynamicOperator*.cpp/.h`, `DynamicGraphAlgo.*`, `RebindableGraphOperator.*` | ~3k | **OWN** (read for semantics) | 5.9's live graph edits (transactor, audio fades on rebuilt nodes). Our live update (§6.6) carries per-node state by uid instead; the 5.9 fade-in on new nodes (`DynamicOperatorAudioFade.cpp`, 221 lines) is **PORT**ed for nodes that start fresh during a live update. |
| `Facade.*`, `Node*.cpp/.h`, `BasicNode.*`, `VariantNodeFacade.*`, `Polymorphic.*`, `BuildError.*`, `Graph.cpp/.h`, `BuilderInterface.h`, `ParamHelper.h`, `DataReferenceMacro.h` | ~3k | **SKIP** | Registration, facades, metadata macros. Their vertex names, defaults and descriptions are carried into each op's `OpVertex` table (Epic data: lives in `epic/nodes/`). |

### 2.2 Generator (`Generator`, 13 files)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Generator.cpp` (`OnGenerateAudio`, `FillWithBuffer`, `InterleaveGeneratedAudio`, `ApplyPendingUpdatesToInputs`) | 1357 | **ADAPT** → `epic/graph/render_loop.cpp` | Per call: apply queued parameters at block start, execute, check the finished trigger (`FinishSample` = first finished frame × channels), interleave, copy with an overflow buffer when the host asks for a frame count that is not a block multiple, then post-execute. The one-block deferred finish is kept. The overflow `TArray` becomes a fixed `block_frames × channels` region in the arena. |
| `GeneratorBuilder.*`, `OperatorCache.*`, `InstanceCounter.*`, `GeneratorModule*` | ~1.9k | **SKIP** | Async build tasks, operator pooling, stats. `instance_create` builds synchronously on the control thread. |

### 2.3 Frontend (document model and conversion only, ~25 of 198 files fetched)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Trigger.h/.cpp` | ~300 | **ADAPT** → `epic/include/ag/trigger.hpp` (committed) | Fixed 64-frame capacity; see the file header for every change. |
| `Time.h`, `Primitives.*` | ~400 | **ADAPT** | TIME = double seconds; Bool/Int32/Float/String data types. |
| `FrontendDocument.h`, `FrontendGraphBuilder.cpp/.h`, `FrontendGraph.*`, `InputNode.*`, `OutputNode.*`, `LiteralNode.h`, `FrontendLiteral.h`, `Enum.h`, `FrontendDocumentVersioning.h` | ~5k | **OWN** (read for semantics) | We do not port UE's document. Our own document is the Graph Toolkit graph (§10.5); our compiler (C#) does what `FrontendGraphBuilder` does: input nodes → graph inputs, output nodes → graph outputs, literal nodes and defaults → literals, subgraph (graph-reference) nodes and presets → **flattened**, pages → resolved at cook, variables → var ops + order edges. Interface names of the source interface (on play, on finished, output formats, spatialisation inputs) become **roles** (`AGES_AG_ROLE_*`). |
| `ArrayNodes.h`, `ArrayRandomNode.*`, `ArrayShuffleNode.*` | ~2.5k (headers fetched; `.cpp` fetched ) | **ADAPT** → `epic/nodes/array_ops.cpp` | Get, Set, Num, Concatenate, Subset, Random Get, Shuffle per element type; capacity fixed per slot at create (compiler-computed, `AGES_AG_MAX_ARRAY`). |
| Registry, search, controllers, transforms, query, asset manager, parameter packs, router (send/receive), analyzers | ~1.1M bytes | **SKIP** | |

### 2.4 Node library (`StandardNodes`, 98 files, plus the wave player)

Every op name is ours (`ages.<group>.<name>[.<variant>]`); 5.9's generic node names ("Biquad Filter", "ADSR Envelope") are used as display names only where they are plain technical terms. Op tables: the port `epic/nodes/ops_fx.cpp`, the port `epic/nodes/ops_gen.cpp`, the port `src/ops_core.cpp`.

**effects; DSP-heavy:**

| UE 5.9 file(s) | Op base names (variants) | M |
|---|---|---|
| `BasicFilters.cpp` (969) | `ages.filter.biquad`, `.ladder`, `.svf`, `.onepole_lp`, `.onepole_hp` (audio) | biquad M1 |
| `DynamicFilterNode.cpp` | `ages.filter.dynamic` | M2 |
| `BandsplitterNode.cpp` | `ages.filter.band_split` (mono/stereo × 2–4 bands) | M2 |
| `DelayNode.cpp` | `ages.delay.delay` | M1 |
| `StereoDelayNode.cpp`, `GrainDelayNode.cpp`, `DopplerPitchShiftNode.cpp` | `ages.delay.stereo`, `.grain`, `.pitch_shift` | M2 |
| `PlateReverbNode.cpp`, `DiffuserNode.cpp` | `ages.reverb.plate` (stereo), `ages.reverb.diffuser` | plate M1 |
| `FlangerNode.cpp`, `RingModNode.cpp` | `ages.mod.flanger`, `ages.mod.ring` | M2 |
| `CompressorNode.cpp`, `LimiterNode.cpp` | `ages.dynamics.compressor`, `.limiter` | M2 |
| `EnvelopeFollowerNode.cpp` (+ types) | `ages.analysis.envelope_follower` | M2 |
| `BitcrusherNode.cpp`, `WaveShaperNode.cpp` | `ages.distort.bitcrusher`, `.waveshaper` | M2 |
| `SubharmonizerNode.cpp` | `ages.fx.subharmonizer` | M2 |
| `MidSideNodes.cpp` | `ages.stereo.ms_encode`, `.ms_decode` | M2 |
| `StereoPannerNode.cpp`, `ITDPannerNode.cpp` | `ages.spatial.stereo_pan`, `.itd_pan` | M2 |

**generators, envelopes, control, maths, players:**

| UE 5.9 file(s) | Op base names (variants) | M |
|---|---|---|
| `OscillatorNodes.cpp`, `Oscillators.h` | `ages.osc.sine`, `.saw`, `.square`, `.triangle`, `ages.osc.lfo` | sine, saw M1 |
| `SuperOscillatorNode.cpp`, `AdditiveSynthNode.cpp` | `ages.osc.super` (mono/stereo), `ages.osc.additive` | M2 (super needs B's dynamics) |
| `NoiseGenerator.cpp`, `LowFrequencyNoise.cpp`, `PerlinNoiseNode.cpp` | `ages.noise.noise`, `.lf_noise`, `.perlin` (audio/float) | M2 |
| `ADEnvelopeNode.cpp`, `ADSREnvelopeNode.cpp` | `ages.env.ad`, `ages.env.adsr` (audio/float) | ADSR M1 |
| `Trigger*.cpp` (17 files) | `ages.trigger.accumulate`, `.any` (2–8), `.filter` (coin), `.compare` (types), `.gate` (control), `.counter`, `.delay`, `.once`, `.on_threshold` (types), `.on_change` (types), `.pipe`, `.repeat`, `.route` (types × 2–8), `.select` (2–8), `.sequence` (2–8), `.toggle`; `ages.debug.trigger_on_nan` | repeat M1 |
| `MathNodes.cpp` (1460), `AbsoluteValueNodes.cpp`, `ClampNode.cpp`, `MinNode.cpp`, `MaxNode.cpp`, `MapRangeNode.cpp` | `ages.math.add`, `.sub`, `.mul`, `.div`, `.mod`, `.pow`, `.log`, `.abs`, `.clamp`, `.min`, `.max`, `.map_range` (per data type as 5.9 registers them; `ages.math.mul.audio_float` is the M1 "gain") | mul M1 |
| `ConversionNodes.cpp`, `DecibelsToLinearGain.cpp`, `LinearGainToDecibels.cpp`, `BPMToSecondsNode.cpp`, `FreqToMIDINode.cpp`, `MIDIToFreqNode.cpp`, `SemitoneToFreqMultiplierNode.cpp`, `FreqMultiplierToSemitoneNode.cpp`, `FilterQToBandwidthNode.cpp`, `LinearToLogFrequencyNode.cpp` | `ages.convert.*` | M2 |
| `MidiNoteQuantizerNode.cpp`, `MidiScaleToArrayNode.cpp` | `ages.music.note_quantize`, `.scale_to_notes` | M2 |
| `MixerNode.cpp`, `CrossfadeNode.cpp`, `SwitchAndRampNode.cpp`, `InterpToNode.cpp`, `SampleAndHoldNode.cpp` | `ages.mix.mixer` (mono/stereo/N-channel × 2–8), `.crossfade` (audio/float × 2–8), `ages.mix.switch_ramp`, `ages.mix.interp_to`, `ages.mix.sample_hold` | mixer M1 |
| `RandomNode.h/.cpp`, `ValueNode.h/.cpp` | `ages.random.get` (float/int32/bool/time), `ages.value.*` | random M1 |
| `Engine/Private/WavePlayerNode.cpp` (+ `Wave.h`) | `ages.wave.player` (mono, stereo, quad, 5.1, 7.1) | M1 |
| `ArrayNodes.h`, `ArrayRandomNode.*`, `ArrayShuffleNode.*` (Frontend) | `ages.array.*` | M2 |
| `DebugLogNode.cpp`, `WaveWriterNode.cpp`, `NumberedFileCache.*`, `AudioFormats.*` (deprecated Mono/Stereo formats) | — | **SKIP** |

**Wave player (ADAPT).** 5.9 reads through `FSoundWaveProxyReader` (Engine runtime: decoding, seeking, loop handling) and resamples with `Audio::FMultichannelLinearResampler`. We keep the node's behaviour (play/stop, start time, pitch shift in semitones clamped to ±6 octaves, loop start/duration, on-play/on-finished/on-nearly-finished/on-looped/on-cue-point triggers, cue id, loop ratio, playback location and time) and replace the proxy reader with our own reader over a registered `PcmView` (OWN: seeking is an index, looping is arithmetic). The cue-point **label** output becomes an INT32 label name id (no strings on the audio thread). "Maintain audio sync" is moot (PCM is never late).

**core ops:** `ages.var.set`, `ages.var.get`, `ages.var.get_delayed` per type (config literal = variable index).

### 2.5 DSP library (`Source/Runtime/SignalProcessing`, 199 files) → `epic/dsp/`

The include closure of the node files above is 40 headers / 22.7k lines. We port only what the ops execute: about **12k lines**. Rules: `TArray`/`FAlignedFloatBuffer` → `Rel<float>` carved at init; `TArrayView` → pointer + count; `FMath` trig/exp → `src/amath` (deterministic); `VectorRegister` and `.ispc` → the scalar fallback that 5.9 already contains; classes keep their 5.9 algorithms and member order. Each DSP class gets `static uint64_t state_bytes(...)` + `init(Carver&, ...)` so ops can size it.

| Batch | Files (`Public/DSP/*.h` + `Private/*.cpp`) | Needed by |
|---|---|---|
| **B1** (first, others wait on it) | `Dsp.h` (helpers: dB, pitch, pan laws, clamp, fast approximations), `BufferVectorOperations`, `FloatArrayMath` (scalar), `AlignedBuffer`, `Noise`, `PerlinNoise`, `SineWaveTableOsc`, `MidiNoteQuantizer`, `VolumeFader`, `Delay`, `IntegerDelay`, `MultichannelBuffer`, `MultichannelLinearResampler`, `ChannelMap` | A (channel conversion), C (oscillators, noise, mixer, wave player, interp), B (delay) |
| **B2** | `Filter` (biquad, ladder, SVF, one-pole), `InterpolatedOnePole`, `BufferOnePoleLPF`, `LongDelayAPF`, `DynamicDelayAPF`, `LateReflectionsFast` | biquad, plate reverb (M1), diffuser |
| **B3** | `DynamicsProcessor`, `EnvelopeFollower`, `LinkwitzRileyBandSplitter`, `DynamicStateVariableFilter`, `BitCrusher`, `WaveShaper`, `Flanger`, `GrainDelay`, `GrainEnvelope`, `TapDelayPitchShifter` | effects (M2), C's super oscillator |
| skip | `AudioFFT`, `FFTAlgorithm`, `VectorFFT`, `ConvolutionAlgorithm`, `UniformPartitionConvolution` (pulled in by headers only), `Encoders/*`, `MultithreadedPatching`, `SpectrumAnalyzer`, `LoudnessAnalyzer`, `Granulator` (later, Synthesis), `Osc`/`ModulationMatrix` (Synthesis), `SampleRateConverter` | |

### 2.6 Third party and licence findings in the closure

- `SignalProcessing.Build.cs` links UEOgg, Vorbis, VorbisFile, libOpus and UELibSampleRate. Only `Encoders/*` and `OggVorbisEncoder`/`OpusEncoder` include them; **none is in the port closure**. No `.tps` files under the fetched folders.
- No Eigen, fTetWild, LGPL or GPL code in the closure. **smbPitchShift** (Harmonix) is not referenced; the "pitch shift" op is 5.9's `TapDelayPitchShifter` (Epic code, in scope).
- `FloatArrayMath.ispc` and `ConvertDeinterleave.ispc` are Epic code; we use the scalar paths (no ISPC compiler dependency).
- Unity's Native Audio Plugin SDK header (`AudioPluginInterface.h`, `github.com/Unity-Technologies/NativeAudioPlugins`) is **MIT**; We vendor it unmodified with its LICENSE in the package's `Native~/third_party/unity/`.

---

## 3. Library and folders

```
native/systems/audiograph/
  include/ages/ages_audiograph.h         public C API (ours)
  CMakeLists.txt                         ages_add_system(audiograph ...) + the ages_ag_render tool
  src/                                   our code (MIT)
    ag_op.hpp                            op framework (ours contract)
    plugin.cpp                           ages_plugin_get, desc, API table, query keys
    graph_blob.cpp  plan.cpp             blob validation, plan (slots, order, bindings)
    instance.cpp  arena.cpp              instance table (fixed, atomic publish), arena layout
    queue.cpp                            SPSC command queue, pending-command list
    render.cpp                           render_range glue, events, meters, probes, channel conversion
    state.cpp                            state_save/state_load, per-node chunks, migration
    buffers.cpp                          buffer registry (atomic use counts)
    catalog.cpp  ops_core.cpp            catalogue queries; core op table (variables)
    amath.hpp/.cpp                       deterministic exp2/log2/pow/exp/log/tan/tanh (+ ages_core sin/cos)
    listener.cpp                         listener_relative
  epic/                                  derived code (EULA only)
    include/ag/trigger.hpp               Trigger (ours contract)
    graph/                               graph_algo, settings, render_loop, variable_ops, live-update fade (A)
    dsp/                                 SignalProcessing port (B)
    nodes/                               ops_fx.cpp + effect ops (B); ops_gen.cpp + generator/control ops (C)
  tests/                                 ctest sources and data (golden hashes, fixture blobs)
native/hosts/cli/scenarios_audiograph.c  swaptest scenario
native/tests/headers/                    check_audiograph_headers.sh (ours)
Packages/com.twest.ages.audiograph/      Unity binding, incl. Native~/ (the audio shim, ours)
```

- `ages_add_system` already compiles `epic/**` and gives include dirs `include/`, the system folder and `native/`. We add `target_include_directories(ages_audiograph_obj PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/epic/include)` so `#include "ag/trigger.hpp"` works.
- Internal namespace `ages::ag`; ported classes renamed (`Audio::FBiquadFilter` → `ages::ag::dsp::BiquadFilter`; `UE audio graph::FADSREnvelopeOperator` → an op in `ages::ag::ops`). No `F/T/E/U` prefixes.
- The whole DLL links `epic/`, so as a binary it is EULA-covered (ARCHITECTURE §1a). `src/` stays ours and never includes `epic/` except `ag/trigger.hpp`, `epic/graph/*.hpp` and the three op tables (allowed: "a system's `src/` may include its own `epic/` headers").

---

## 4. Data model

### 4.1 Graph blob (`AAGR`, version 1; full layout in the header)

`header → nodes → bindings → inputs → outputs → literals → literal data → order edges → variables → strings`, 8-aligned sections, FNV-1a-64 content hash. A node names its op by kind id (`ages_name_id` of the op name) and the op interface version the compiler saw; its inputs are bindings (default / edge / literal / graph input) in catalogue order. Graph outputs bind a source the same way. Variables and order edges carry variable semantics. Strings are for names only.

- **Validation at `graph_register`** (untrusted, fuzzed): magic, version, sizes and section bounds; every count against limits; every index (node, output, literal, input, string offset, enum id); op kinds exist with `op_version ≤` the library's; binding count ≤ op input count; edge type equals input type (no implicit casts; the compiler inserts `ages.convert.*` ops); constructor inputs bind literals or constructor graph inputs only; trigger inputs never bind a value type; literal types match; arrays fit `AGES_AG_MAX_ARRAY`; graph output roles are unique; `channels` equals the number of `ROLE_CHANNEL0..` outputs and matches `layout`; no cycle (edges + order edges).
- **Plan** (kept per registered graph): topological order (5.9 depth-first sort, ties by index), per node the input slot sources and output slot types, the runtime-owned slots (graph inputs, literals, variables), the list of trigger slots the runtime advances, watch outputs, and roles.

### 4.2 Values and slots

Every op input and output points at a **slot** in the instance arena. Slot layouts are fixed per type (`ag_op.hpp`): AUDIO `float[block_frames]`; TRIGGER `Trigger` (272 bytes); FLOAT/INT32/ENUM/BOOL 4 bytes; TIME double; BUFFER a 64-bit id; arrays a header plus `capacity` elements. Slot owners:
- **Op outputs**: written only by that op.
- **Graph inputs**: written only by the runtime when it applies commands at a block boundary.
- **Literals**: written at create (and at reset for trigger literals, which fire at frame 0 of the first block, as 5.9's literal triggers do).
- **Variables**: two slots each (current, delayed), written by `ages.var.set`.

Unbound inputs take the op's default as a literal slot. Edges are pointer sharing, exactly like 5.9's data references: the downstream op reads the upstream op's output slot directly. No copying per block.

### 4.3 Instance arena (one allocation per instance, position-independent)

| Region | Saved in state? |
|---|---|
| Instance header (frame clock, status, finish bookkeeping, seeds, probe table, dropped counter) | yes |
| Runtime slots (graph inputs, literals, variables) | yes |
| Op output slots | yes (triggers may hold future frames) |
| Op state blocks (each `state_align`-aligned, sized by `OpDesc::state_size`) | yes, per node |
| Overflow region (`block_frames × channels` floats + fill count) | yes |
| Pending-command list (sorted by frame; fixed capacity = command capacity) | yes |
| Command queue ring (SPSC) | entries not yet consumed: yes, as pending commands |
| Slot pointer tables (`OpContext.inputs/outputs`) | **no** (rebuilt after create, load and migration) |

Typical size: a 10-node graph with a 2 s delay at 48 kHz ≈ 400 KB, dominated by the delay line; the plate reverb adds ≈ 200 KB.

### 4.4 Buffers

`buffer_register(id, desc)`: interleaved f32 or s16 PCM, channels, rate, cue list; copied or retained. A fixed table keyed by host id. Wave players `buffer_acquire` on the audio thread when their BUFFER input changes (atomic use count, no lock) and release on change/stop/destroy. `buffer_unregister` and replacing an id fail with `AGES_ERR_STATE` while the use count is nonzero.

### 4.5 Roles (the 5.9 source interface, renamed)

| 5.9 interface member | Our role |
|---|---|
| `UE.Source.OnPlay` (trigger input) | `AGES_AG_ROLE_PLAY` |
| `UE.Source.OneShot` `OnFinished` (trigger output) | `AGES_AG_ROLE_FINISHED` → instance finishes; `AGES_AG_GRAPH_ONE_SHOT` |
| `UE.OutputFormat.Mono/Stereo/Quad/5.1/7.1` audio outputs | `layout` + `AGES_AG_ROLE_CHANNEL0 + n` |
| `UE.Spatialization` `Azimuth`, `Elevation`; `UE.Attenuation` `Distance` | `AGES_AG_ROLE_AZIMUTH`, `ELEVATION`, `DISTANCE` (filled by the binding from `listener_relative`) |

### 4.6 The compiler (ours, C#, in the Unity editor; §10.5)

Graph Toolkit document → flatten subgraphs and presets → resolve pages → lower input/output/literal nodes to graph vertices, bindings and literals → lower variables to var ops + order edges → node uid = FNV-1a-64 of the GTK node GUID (subgraph nodes: hash of the path of GUIDs) → type-check against the catalogue → emit the blob → `graph_register` dry run in the editor's library context → store bytes in the `AgesAudioGraph` asset. the port ships `tests/blob_builder.hpp` (C++) for native tests and fixture blobs; our validator compiles the same three sample documents and must produce byte-identical blobs.

---

## 5. The C ABI (`ages_audiograph.h`)

Follows ARCHITECTURE §2: one exported `ages_plugin_get`, table `ages_ag_api` starting with `size, version`, handles from `AGES_DEFINE_HANDLE`, append-only structs with `size, version` (hot-path arrays without headers, versioned by API minor), no unions, no bool/enum/size_t, explicit padding. 18 functions:

| Group | Functions | Marking |
|---|---|---|
| Graphs | `graph_register(id, blob, flags)`, `graph_unregister`, `graph_info`, `graph_vertices`, `graph_find_vertex` | MAIN / READ |
| Buffers | `buffer_register(id, desc)`, `buffer_unregister` | MAIN |
| Catalogue | `op_count`, `op_info`, `op_vertex`, `enum_entries` | READ |
| Instances | `instance_create(desc)`, `instance_destroy`, `instance_post(commands[])`, `instance_info` | MAIN / MAIN-FENCED / MAIN / READ |
| Render | `render_range(packet, begin, end)` | **AUDIO** |
| Upkeep | `collect` | MAIN |
| Helper | `listener_relative(queries[])` | READ (pure) |

**Design decision:** graphs and buffers use **host-chosen 64-bit ids** (as `hsm` assets and the animation blobs do), not library handles. They are host-owned assets re-registered under the same ids before `state_load` (ARCHITECTURE §3 step 4), so a handle would be meaningless across a swap. Instances are handles (`ages_ag_instance`), stable across swaps because ids are saved.

**RANGE batch rules (render_range).** Takes the context, a **const pointer** to a packet and two `uint32_t` (no by-value struct larger than 8 bytes: Burst rule BC1064). Items `[begin, end)` are rendered independently; an item writes only its own `out`, its own out fields and its own event slice. One instance must not appear twice in concurrently rendered items. Concatenation property: rendering n then m frames equals rendering n + m frames, bit for bit (the overflow carries the surplus of the last block). Events are bounded per item by `events_per_item`; a count of `events_per_item + 1` means some were dropped.

**Commands (instance_post).** `SET` (block-accurate at the block containing `at_frame`), `TRIGGER` (sample-accurate at `at_frame`), `RESET` (5.9 reset path on every op; PLAY fires again), `PROBE` (attach a probe slot to a node output; probe events report values or audio peak/RMS per call). `at_frame` is on the instance's own frame clock (`instance_info.frames_rendered`), so scheduling is independent of the host's callback size: a binding that wants "on the next beat" computes the frame itself. This is our addition; 5.9 applies parameters (including triggers) at frame 0 of the next block.

**Versioning.** API 1.0, state schema 1, graph blob version 1. Op interfaces version independently (`op_version`): inputs are only appended, and a blob with fewer bindings than the op has inputs fills the rest with defaults. Removing or reordering an op's vertices means a new op name. A library that drops an op kind or lowers its version makes old blobs fail with `AGES_ERR_VERSION`; the editor re-cooks.

**Query keys** (`desc->query`): `max_instances`, `max_graphs`, `max_buffers`, `max_block_frames`, `op_count`, `fence_reserve_frames` (recommended reserve for the swap fence, frames at 48 kHz; default 4096), `state_bytes_estimate` (for the swap UI).

---

## 6. Runtime internals

### 6.1 Op framework (`src/ag_op.hpp`, committed)

`OpDesc` = names and texts, `op_version`, `state_version`, vertex tables (name, display name, description, type, enum id, flags, default bits), and seven functions: `state_size` (MAIN, pure), `init` (MAIN), `execute` (AUDIO), `reset` (AUDIO, optional), `post_execute` (AUDIO, optional, reverse order), `migrate` (optional; returns false to start fresh), `state_holes` (MAIN, optional; the ranges of the state a restore does not need, §8.2). `Carver` measures and assigns sub-buffers with one code path. `OpContext` gives the state base, slot pointer tables, settings, the block's start frame an opaque runtime pointer for `buffer_acquire/release`, `string_at` and the per-node PRNG (`Rng`, xoshiro128** from `ages_core`), and `bound_inputs` (which inputs have a binding other than their default). A live update can wire or unwire an input of a node that keeps its state, so `execute` reads `bound_inputs` from the context rather than keeping what `init` saw.

How a 5.9 operator maps onto it (the porting recipe in COMMON.md):
- Constructor: `FOperatorSettings`, constructor inputs (`TInputConstructorVertex`, `GetOrCreateDefaultValue`) → `state_size` + `init` (read `create.inputs[i]`).
- Read references (`FFloatReadRef`, `FAudioBufferReadRef`, `FTriggerReadRef`) → `ctx.inputs[i]` cast to the slot type, read every block.
- Write references → `ctx.outputs[i]`.
- `Execute()`, `Reset(FResetParams)`, `PostExecute()` → the three functions, same bodies.
- Member DSP objects (`Audio::FBiquadFilter Filter;`) → the ported DSP struct embedded in the op state, with its buffers as `Rel<>` into the same state block.
- `TArray` members sized from constructor inputs → `Carver::take` at init; sized from reference inputs → a capacity chosen from the constructor values or the 5.9 maximum, and the runtime value clamped to it (e.g. grain delay "Max Grains" clamps to 64).

### 6.2 Plan order and per-block execution

Per block (5.9 `FGraphOperator` + `FGenerator` order):
1. Apply due commands: SETs whose `at_frame` falls in this block are written to graph input slots; TRIGGERs call `trigger_frame(at_frame − block_start)`; RESET runs every op's `reset` in plan order and re-fires literal and PLAY triggers; PROBE updates the probe table.
2. `execute` for every op in plan order. Ops advance their own trigger outputs first (5.9).
3. Read graph outputs: the FINISHED trigger's first frame sets the finish point; trigger outputs become TRIGGER events; watched outputs become VALUE events if changed; probes are sampled.
4. Interleave the graph's channel outputs into the overflow region, convert to the item's `out_channels` (`ChannelMap` port, WAVE order), copy what the call still needs, keep the rest.
5. `post_execute` in reverse plan order; the runtime advances the trigger slots it owns (graph inputs, literals).

**Finish (5.9 semantics):** the FINISHED trigger at frame f makes the instance output real audio up to f, silence after, status FINISHED; the next block is not executed. `frames_written` reports f within the call.

### 6.3 Trigger ownership

`Trigger` lives in slots. Op outputs: advanced by the owning op at the start of its `execute` (5.9 pattern, e.g. `TriggerOut->AdvanceBlock()` in the repeat node). Runtime-owned (graph inputs, trigger literals, variable copies): advanced in step 5. Capacity 64 pending frames per slot; overflow drops the latest frame and counts it (5.9 had no limit; no realistic graph schedules 64 triggers ahead of one slot).

### 6.4 Command queue

One SPSC ring per instance, `command_capacity` entries, allocated at create. Producer: the control thread (`instance_post`); consumer: the audio thread at block start, moving entries into the pending list sorted by `at_frame` (stable). Full ring → `AGES_ERR_BUFFER_TOO_SMALL` for that command; invalid entries are rejected at post time. `DROPPED` events report anything lost on the audio side.

### 6.5 Instance table and publication

Fixed table of `AGES_AG_MAX_INSTANCES` slots in the context (no reallocation). `instance_create` allocates and fully initialises the arena, then publishes the slot by storing its generation with release order; render looks handles up with acquire loads. `instance_destroy` is MAIN-FENCED for that instance (the binding removes it from the audio thread's voice list and waits for the acknowledgement first, §10.2). `instance_info` reads 64-bit counters with relaxed atomics.

### 6.6 Live graph update (`AGES_AG_REGISTER_LIVE_UPDATE`, M2)

On replace: the control thread builds the new plan, and for each live instance a new arena with fresh state (`init` per op) and a migration record, then posts an internal MIGRATE command. At its next block boundary the audio thread copies state per node with the same uid, kind, `state_version` and size (memcpy), calls `migrate` for a version change, leaves other nodes fresh (`NODE_RESET` event), carries the overflow, pending commands and graph-input values by input name id, switches arenas and pushes the old arena to a retire ring. Fresh nodes fade in over the 5.9 dynamic-operator fade time (ported `DynamicOperatorAudioFade`). `collect` frees retired arenas and old plans. This is what the editor's "edit while playing" uses (M4); it uses the same per-node records as `state_load` (§8.2).

### 6.7 Deterministic maths (`src/amath`, ours)

`ages_core` has only `sin/cos/atan2/sqrt`. Audio needs `exp`, `log`, `exp2`, `log2`, `pow` (dB and pitch conversions), `tan` (filter coefficients) and `tanh` (ladder, waveshaper, soft clip). We write them as polynomial/range-reduction functions accurate to ≤ 2 ulp in the ranges audio uses, with a ctest against `long double` libm references. Ported code calls `amath::` instead of `FMath::`/`std::`. glibc and the MinGW CRT differ in these functions, so this is what makes Linux and Windows output identical.

---

## 7. Threading

### 7.1 Who calls what

| Thread | Calls |
|---|---|
| Control (engine main thread) | MAIN, MAIN-FENCED, READ |
| Audio (engine mixer thread, or several in parallel) | AUDIO (`render_range`) only |
| Any | READ, `listener_relative` |

The library owns no threads. **No `parallel_for` is needed** (decision 8): MAIN work is light, and rendering is already the RANGE work. A bus that renders 64 voices in one call could fan out across items, but the engine's audio thread is the caller and owns that choice.

### 7.2 What AUDIO guarantees

No allocation (not even `mem_alloc(AGES_MEM_TEMP)`), no lock, no system call, no host callback (log and profile hooks included), no static mutable state, bounded time per frame. Enforced by `tests/test_realtime.cpp`: links the system objects with `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=aligned_alloc` and a host allocator that counts calls, renders every M1 graph for 10 s, and fails on any allocation, log or host call during `render_range`.

### 7.3 MAIN calls that are safe during AUDIO

`graph_register` (new id, or LIVE_UPDATE replace), `graph_unregister` (fails if used), `buffer_register/unregister` (fail if used), `instance_create`, `instance_post`, `collect`, every READ. The fixed tables, the atomic publication and the SPSC queue make these safe. MAIN-FENCED: `instance_destroy` (that instance), plugin `state_save`/`state_load` (whole context).

### 7.4 ARCHITECTURE extension

**`docs/ARCHITECTURE.md` §4, after the READ bullet:**
```diff
   - **RANGE**: job-safe over a disjoint index range. Read-only on shared data; writes only to its own range and to the caller's output view.
   - **READ**: concurrent with other READ and RANGE calls.
+  - **AUDIO** (real-time systems, e.g. `audiograph`): a RANGE entry that runs on the engine's audio thread,
+    concurrently with the control thread. No allocation, lock, system call or host callback. The system header
+    lists which MAIN calls stay safe while AUDIO calls are in flight; the others are **MAIN-FENCED**: the binding
+    first stops the audio thread from calling in (an audio fence, §3).
```
*Why:* Unity, Godot and every engine render audio on their own thread continuously; "MAIN never concurrent with any other call" cannot hold for audio without stopping playback.

**`docs/ARCHITECTURE.md` §3, swap table step 2:**
```diff
-| 2 | **Pause at a frame boundary**: run at the start of the frame, before scripts, after completing every `JobHandle` that touches the system. No call into the plugin may be in flight | binding | wait for the next frame |
+| 2 | **Pause at a frame boundary**: run at the start of the frame, before scripts, after completing every `JobHandle` that touches the system. No call into the plugin may be in flight, except AUDIO calls into the old image, which may continue until the binding's audio fence closes between steps 4 and 5 | binding | wait for the next frame |
```

**`native/include/ages/ages_loader.h`, the swap comment:**
```diff
-/* Hot swap, two phases. The caller guarantees no call into the plugin runs from
- * begin until commit/abort returns (all jobs completed, frame boundary).
+/* Hot swap, two phases. The caller guarantees no MAIN, READ or RANGE call into the
+ * plugin runs from begin until commit/abort returns (all jobs completed, frame
+ * boundary), and no AUDIO call runs during commit. begin and abort never touch the
+ * old context, so AUDIO calls into the old image may continue until the host
+ * fences its audio thread right before commit.
```
*Why safe today:* `ages_loader_swap_begin` (`native/loader/src/loader.cpp`) reads only the old image's static `desc`; it never calls into the old context, its allocator or its log.

---

## 8. Hot swap and state

### 8.1 The audio fence (binding side, our code; the top risk of the notes)

The fence lives in the permanent audio shim (`AudioPluginAgesGraph`, §10.2), never in the hot-swapped library. States: `RUNNING → PREROLL → FENCED → RUNNING`.

| # | Control thread (HotSwap) | Audio thread (every render entry point in the shim) |
|---|---|---|
| 1 | `swap_begin`, re-register graphs and buffers into the new context (old image keeps playing) | renders normally |
| 2 | set `PREROLL` with `R` reserve frames (`query("fence_reserve_frames")`, scaled to the output rate) | at its next callback per voice: render its normal output **plus R more frames** into the voice's reserve ring, then serve output from the reserve |
| 3 | wait ≥ 2 callback periods (all active voices pre-rolled), set `FENCED`, wait until the in-flight counter is 0 | while FENCED: no library calls; output comes from reserves |
| 4 | `swap_commit` (old `state_save` → new `state_load`; ≈ 21 ms for 64 synth voices with a plate reverb each, 11.7 MB), point the shim at the new table and context, set `RUNNING` | — |
| 5 | — | drain the remaining reserve first, then call the new image; output is **bit-identical** to a run without the swap, because the state was saved after the reserve was rendered |

- **Underrun:** if a reserve runs dry before RUNNING, the shim fades the last 64 reserve frames out and outputs silence; on resume it fades in over 64 frames (the graph then resumes where it was, late by the gap). It reports `swap_underrun_ms` in the swap record. With R = 4096 at 48 kHz the control thread has 85 ms.
- **Failure:** on a failed or aborted swap the shim is pointed back at the old table and context and set RUNNING; the old context was never touched, so the reserve drains and audio continues bit-exactly.
- **In-flight counter:** each shim entry increments an atomic counter, re-checks the state (if FENCED, decrements and serves the reserve), calls the library, decrements. The control thread waits for zero after setting FENCED (≤ one render's time).

**`Packages/com.twest.ages/Runtime/HotSwap.cs` diff**. Today `Swap()` calls `ReRegisterAssets` and then `swap_commit` with no hook for a participant to fence and, on failure, unfence:
```diff
+    /// <summary>Optional, for participants with an audio thread (AGES AUDIO calls).</summary>
+    public unsafe interface IHotSwapFence
+    {
+        /// <summary>Stop AUDIO calls into the current image (blocking, bounded). False aborts the swap.</summary>
+        bool Fence(string system);
+        /// <summary>Resume AUDIO calls into `ctx`/`api` (the new image after a commit, else the old one).</summary>
+        void Unfence(string system, void* ctx, void* api, bool swapped);
+    }
@@ public static SwapRecord Swap(string system, string path = null)
-                if (ok) r = AgesLoaderNative.ages_loader_swap_commit(pending, &report);
+                var fences = participants.OfType<IHotSwapFence>().ToList();
+                foreach (var f in fences) ok &= ok && f.Fence(system);
+                if (ok) r = AgesLoaderNative.ages_loader_swap_commit(pending, &report);
                 else
                 {
                     AgesLoaderNative.ages_loader_swap_abort(pending);
                     report.result = AgesAbiH.AGES_ERR_STATE;
                 }
+                handle.Refresh();
+                foreach (var f in fences) f.Unfence(system, handle.Context, handle.ApiPointer, r >= 0);
```
(`handle.ApiPointer` = the binding's cached `api` pointer; if `SystemHandle` does not expose it, the participant reads it from `ages_loader_get`.) The second `handle.Refresh()` already in `Swap()` stays.

### 8.2 State blob (`state_save` / `state_load`, schema 1)

| Chunk | Flags | Content |
|---|---|---|
| `AGCX` | required | context: instance count, next handle generation per slot |
| `AGIN` (one per instance, in handle-id order) | required | handle id, graph id + content hash, `instance_desc` copy, frame clock, status and finish bookkeeping, overflow region, pending commands (consumed ring entries included), graph-input slot values by input name id, probe table, per-node PRNG states (inside op state), then per-node records `{uid, op kind, op state_version, output slot bytes, state bytes less the ranges the op names as not needed}` |

- **Load** resolves each instance's graph by id (re-registered by the host before `state_load`); a missing graph or a different content hash makes the instance load **by node uid** (like a live update: same uid + kind + version + size → bytes copied; version change → `migrate`; otherwise fresh and logged). An op that cannot restore state therefore resets and **the swap logs it**, as the notes requires; the swap itself still succeeds.
- **State holes** (`OpDesc::state_holes`): an op names scratch buffers and history nothing can read again; save leaves them out and load zeroes them. The plate reverb drops its scratch and, while Delay (ms) is unbound (so the delay cannot change), its two-second pre-delay line: 600 KB becomes about 180 KB per instance. If a live update after a load binds Delay (ms), a longer delay reads silence for what was dropped. A test overwrites the holes with NaN while the op runs and requires the same output.
- Buffers and graphs are not in the blob (host-owned). Wave players store the buffer id and position, and re-acquire on load.
- Round trip: save → load into a fresh context → save is byte-identical; and the next 10 s of audio equal the unswapped run bit for bit (`swaptest audiograph`, `test_state`).

---

## 9. Axis and unit neutrality (`ages_space`)

- **Graphs are axis-free.** No op reads a position, direction or engine axis. Graph values are audio units: Hz, seconds, dB, semitones, linear gain, normalised pan, and listener-relative angles in degrees (5.9's convention: 0° right, 90° front, 180° left, 270° behind).
- **World lengths:** 5.9's ITD panner takes "Head Width" in **centimetres**. Our op takes it in **metres** (default 0.34 m, the 5.9 default of 34 cm), because a head is a physical size, not a host-unit position; the display name says "(m)". No other op has a length input.
- **The one place `ages_space` matters** is converting a world source position into those listener-relative angles. `listener_relative` does it from the host's declared `forward`, `right` and `up`, with any handedness: azimuth = `atan2(dot(d, forward), dot(d, right))` (0 at right, π/2 at front, counter-clockwise seen from `up`), elevation from `dot(d, up)`, distance in host units and metres (`meters_per_unit`). The binding feeds the results into `ROLE_AZIMUTH/ELEVATION/DISTANCE` inputs, converting radians to the graph's degrees. A space-invariance ctest runs the same scene in a Z-up right-handed centimetre space, a Y-up left-handed metre space (Unity) and a Y-up right-handed metre space (Godot) and requires equal results.
- 5.9's distance attenuation and spatialisation are engine features (AudioMixer), not graph ops: in Unity the `AudioSource` does them (§10.3).

---

## 10. Unity binding (`com.twest.ages.audiograph`, namespace `Ages.Audiograph`)

Depends on `com.twest.ages`. Generated code: `Runtime/Generated/AgesAudiograph.g.cs`. The library is EULA-covered, so the package carries the §1a notices and `LICENSE-UnrealEngine-EULA.md`; all C# and the shim are ours (MIT, published as source per EULA §4). No `EpicDerived/` folder: the op texts shown in the editor come from the library at runtime.

### 10.1 Two playback paths

| Path | For | How |
|---|---|---|
| **Voice** (`AgesAudioGraphSource` on an `AudioSource`) | positional sounds, anything that needs Unity's 3D rolloff, Doppler, mixer routing, reverb zones | `OnAudioFilterRead` on the audio thread calls the shim's `ages_ag_shim_render_voice(voice, data, frames, channels)`. The `AudioSource` plays a generated looping clip of 1.0 samples, so `data` arrives already carrying Unity's spatial gains per channel; the shim multiplies the graph's output into it. (Limit: spatializer plugins with HRTF filter that DC, so HRTF sources use the bus path plus `listener_relative`-driven ITD/pan ops.) |
| **Bus** (`AgesAudioGraphBus` + the native mixer effect "AGES Graph Bus" on an `AudioMixerGroup`) | many non-positional voices (music layers, UI, ambience beds); the 64-voice glitch test | The effect's process callback renders all voices assigned to that bus in **one** `render_range` call (AUDIO batch) with `AGES_AG_RENDER_MIX` into the group's buffer. |

Both paths go through the same shim, so the fence and the voice list live in one place.

### 10.2 The audio shim (`Packages/com.twest.ages.audiograph/Native~/`, C11, ours)

- A permanent native library named **`AudioPluginAgesGraph`** (Unity loads native audio plugins whose file name starts with `AudioPlugin` at startup; it is never swapped). Built by `scripts/build_ag_shim.sh` (We own it; same container, gcc + MinGW, `-static` on Windows) into `Plugins/{Linux,Windows}/x86_64/`. Includes Unity's MIT `AudioPluginInterface.h` (vendored unmodified). It lives outside `native/`, so the engine-neutral rule and `check_unloadable.sh` grep stay clean.
- It does **not** link `ages_audiograph`: C# hands it the current `ages_ag_api*` and context (`ages_ag_shim_bind`), and rebinds after every swap.
- Exports for C#: `bind`, `voice_add/voice_remove` (SPSC to the audio thread, acknowledged by a sequence counter so `instance_destroy` can follow safely), `render_voice`, `bus_assign`, `fence_preroll/fence_close/fence_open/fence_state`, `drain_events` (an SPSC ring audio → main: trigger, finished, value, meter and probe events, plus the voice id), `stats` (render µs per callback, underruns).
- **Second `DllImport`:** recorded in ARCHITECTURE §5 (commit "architecture: allow the permanent Unity audio shim as a second DllImport"). The shim is a second permanent native library by necessity: Unity must load audio plugins itself.

### 10.3 Components and assets

- **`AgesAudioGraphWorld`** (auto-created singleton per scene, `DontDestroyOnLoad` optional): opens the `audiograph` system (`SystemHandle<AgesAgApi>`), registers graphs and buffers lazily (ids from asset GUIDs, FNV-1a-64, collision-checked), owns the voice table, implements `IHotSwapParticipant` + `IHotSwapFence`, drains the shim's events once per frame (in `Update`, before scripts' `LateUpdate`) into C# events, calls `collect` once per frame, and pushes `ROLE_AZIMUTH/ELEVATION/DISTANCE` from `listener_relative` (batched for all positional voices, with the `AudioListener` pose) when a graph has those roles.
- **`AgesAudioGraphSource`** (MonoBehaviour, requires `AudioSource`): `graph`, `playOnEnable`, serialized input overrides (by name, typed), mode Voice/Bus (+ bus reference). C# API: `Play()`, `Stop()` (destroy after fence ack), `SetFloat/SetInt/SetBool/SetTime/SetEnum/SetBuffer(name, value)`, `Trigger(name)`, `TriggerAt(name, frame)`, `FramesRendered`, `IsFinished`; events `OnTrigger(string output)`, `OnFinished`, `OnValue(string output, value)` (main thread, next frame), plus `UnityEvent` hooks in the inspector.
- **`AgesAudioGraphBus`** (MonoBehaviour next to the mixer that holds the effect): which group, max voices, meter toggle.
- **`AgesAudioGraph`** (ScriptableObject, produced by the importer): blob bytes, graph id, cached interface (inputs/outputs with types, roles, defaults), the source document GUID.
- **`AgesAudioBuffer`** (ScriptableObject or runtime-only): wraps an `AudioClip`. At runtime `AudioClip.GetData` into a persistent `NativeArray<float>`, registered with `RETAIN`; s16 bake optional at import to halve memory. The validator warns for clips set to Streaming (GetData unsupported) and suggests "Decompress On Load".
- Sample-rate changes (`AudioSettings.OnAudioConfigurationChanged`): voices are recreated at the new rate (state is not carried across a rate change).

### 10.4 Import

- **Graphs:** a `ScriptedImporter` for `*.agesaudiograph` (the Graph Toolkit document) runs the compiler (§4.6) and produces the `AgesAudioGraph` sub-asset; errors show in the inspector with node highlights.
- **Audio:** any `AudioClip` can be dropped on a BUFFER input; the inspector converts it to an `AgesAudioBuffer` reference. No decoding in native code.

### 10.5 Editor tools (M4)

- **Graph editor** on Unity Graph Toolkit (6.6+): one generic `AgesOpNode` whose ports, types, defaults and tooltips come from `op_info/op_vertex/enum_entries` of the library loaded in the editor (node search grouped by `category`, variants under `base_name`); graph input/output nodes with roles; variables; subgraphs (other `.agesaudiograph` assets); literal editing per type; type-coloured wires; constructor inputs marked.
- **Live view:** play the graph in the editor through a preview voice; per-node probes (`CMD_PROBE`) show values and audio meters on nodes; output meters; edit-while-playing through `LIVE_UPDATE`.
- **Inspector** for `AgesAudioGraphSource`: typed input fields from the cached interface, trigger buttons, live output values in play mode.
- **Catalogue refresh** after a native hot swap (op strings are refetched).

### 10.6 Test sample (`Assets/AgesSamples/AudioGraph/Sample`, validators under the package's `Tests/` and the sample's `Editor/`; one launch runs them all: `Ages.Audiograph.Sample.ValidateEverything.Run`)

All content is ours and procedural (no third-party audio ships; a generated 1 s sine/noise "clip" stands in for samples):
1. **Synth pad**: sine + saw → ADSR → biquad → plate reverb; keyboard triggers notes (`TriggerAt` on the next block), sliders drive cutoff.
2. **Footsteps**: a one-shot graph (random pitch, wave player over generated clicks) on 20 moving `AudioSource`s with 3D rolloff (Voice path, DC-clip spatial gains).
3. **64-voice bus**: 64 drone voices on one "AGES Graph Bus" mixer group, with the shim's render µs and underrun counters on screen.
4. **Hot swap**: a button rebuilds the native library with a different filter default and swaps while the pad plays; the screen shows the swap record and `swap_underrun_ms` (target 0).

Batch-mode validators (`<Unity> -batchmode -executeMethod Ages.Audiograph.Tests.Validate…`) log `AGES-PASS`/`AGES-FAIL`: package compiles; generated bindings current (`gen_bindings.py --check`); compiler output equals the native fixture blobs byte for byte; the importer round-trips; offline render through the shim (no audio device: the validator calls `render_voice` itself) matches the native golden hash; fence protocol (pre-roll, close, commit, open) under a simulated audio thread with no underrun.

---

## 11. Tests (native)

| Test | Checks |
|---|---|
| `test_blob` + `fuzz_blob` | every validation rule; 100k mutated blobs (truncate, bit flips, huge counts, cycles) → `AGES_ERR_CORRUPT_DATA`/`VERSION`, never a crash (ASan+UBSan) |
| `test_render` | concatenation property (render 1, 7, 480, 1000, 4096-frame calls → identical output); finish semantics (frame-exact, one-block deferral); command timing (SET block-accurate, TRIGGER sample-accurate); channel conversion matrix |
| `test_realtime` | zero allocations, logs and host calls during render (§7.2) |
| `test_state` | save → load → save byte-identical; continue-after-load bit-identical; load into a changed graph carries nodes by uid |
| `test_concurrency` | control thread creates, posts, registers and destroys (with the fence-ack protocol) while two threads render (TSan build) |
| `test_amath` | ulp error vs `long double` references |
| `test_listener` | space invariance in three host spaces (§9) |
| `test_dsp_*` | each ported DSP class vs reference values computed from the 5.9 formulas (impulse and step responses, coefficient tables) |
| `test_ops_fx`, `test_ops_gen` | each op: defaults, trigger timing, reset restores the post-init state, state bytes round-trip, `migrate` where present |
| `ages_ag_render` + `golden_m1` | renders the M1 graphs (procedurally built) for 10 s at 48 kHz into WAV; SHA-256 of the samples equals `tests/data/golden_m1.txt` on Linux |
| `swaptest audiograph` | `scenarios_audiograph.c`: 32 instances of the M1 graphs with scripted commands; 5000 render calls of odd sizes, swap every 50 → MATCH |
| `bench_render` | 64 voices of the M1 synth graph (sine + ADSR + biquad + gain) at 48 kHz, block 480: report µs per 1024-frame callback (target < 10% of one core); plate reverb per voice reported separately. Over 2 ms it prints a warning and still passes (known gap 1) |
| `swap_refusal` | a hot swap to `ages_audiograph_schema2` (writes state schema 2, claims to read 1 but cannot) is refused at LOAD_STATE, and the swap back at PREFLIGHT; the old image keeps its context, generation and state bytes, renders on, and the loader log says why |
| headers, `readelf -d` NEEDED = libc/libm, `check_unloadable.sh`, MinGW build | as ARCHITECTURE §6 |

---

## 12. Licence, names and records

- Derived code only in `native/systems/audiograph/epic/` (headers under `epic/include/`). Each file starts with the §1a header (5.9.0, tag, commit, original paths) above Epic's notices, which are kept verbatim, including the 5.9 line "Use of this file is governed by the Unreal Engine End User License Agreement…". No MIT/SPDX on derived files. `src/`, tests, the shim and all C# are ours.
- Names: never "UE audio graph(s)", "Unreal", "Harmonix", "Quartz", "Sound Cue", "Audio Modulation" (as a product), "Wave Table Bank" (UE asset name) in package, namespace, class, op or UI names. Op names are ours (`ages.*`); display names are plain technical terms ("Biquad Filter", "ADSR Envelope", "Wave Player"). Docs may say "graph-audio-style" or "like UE's audio graph".
- `docs/SOURCES.md` has the first entry; each ported file is added (UE path, 5.9.0, tag, commit, what changed).

---

## 14. Third party

| Lib | Licence | Use |
|---|---|---|
| Unity Native Audio Plugin SDK header (`AudioPluginInterface.h`) | MIT | the shim only (Unity package `Native~/third_party/unity/`, with LICENSE) |
| xoshiro128** (via `ages_core`) | public domain | op PRNG |
| Ogg/Vorbis, Opus, libsamplerate | BSD-style | **not used** (decoders and encoders not ported) |
| Eigen, fTetWild | MPL-2.0 | **not used** |

---

## 15. Risks and decisions needed

**Decisions:**
1. AUDIO and MAIN-FENCED call classes, ARCHITECTURE §3/§4 and the `ages_loader.h` swap comment (§7.4): **approved**, committed on their own.
2. `IHotSwapFence` in `HotSwap.cs` (§8.1): **approved**; our first job.
3. The permanent Unity audio shim `AudioPluginAgesGraph` as a second `DllImport` (§10.2): **approved**, recorded in ARCHITECTURE §5.
4. Host-chosen 64-bit ids for graphs and buffers instead of library handles (§5): **approved**.
5. Seeded xoshiro128** instead of UE's `FRandomStream` (random sequences differ from UE): **approved**.
6. Unity's newer real-time audio API: open technical question; We answer it in spike S0 before building the Voice path. The Bus path does not depend on it.
7. MPL (Eigen/fTetWild): **not applicable** here (§2.6).

**Risks:**
1. **Real-time safety** of ported code: 5.9 nodes call `TArray::Add/SetNum` in places (grain delay, some trigger nodes, the wave player's decode buffers). Every such site becomes a capacity chosen at create; `test_realtime` is the gate.
2. **Hot swap on the audio thread** (§8.1): the fence is new code in a permanent DLL that cannot be hot-swapped itself; it gets a native unit test with a simulated audio thread before it is used in the editor.
3. **Determinism vs speed:** our `amath` and scalar paths cost perhaps 1.5–2× the ISPC/SSE paths. The 64-voice target has margin; SSE2 paths (still deterministic, no FMA) are a later optimisation.
4. **Node-set size:** ~190 op variants and 12k lines of DSP. B and C run in parallel; M1 needs only 11 ops.
5. **Editor is half the system** (M4). Graph Toolkit is young (6.6+); its API may shift between 6000.6 and 6000.7. The generic-node design keeps the GTK surface small.
6. **Spatialisation parity:** the DC-clip trick gives Unity's rolloff, panning and Doppler-on-the-clip, but HRTF spatializer plugins cannot process generated audio this way. Documented; HRTF users use the bus path with ITD/pan ops.
7. **Memory for long audio:** whole-PCM buffers (a 3-minute stereo track is ~69 MB as f32, ~35 MB as s16). Host-streamed buffers are a later API minor.
8. **Patents:** no flagged audio patents in SCOPE-ALL; plate reverb (Dattorro-style topology) and the ladder filter are long-published techniques. The freedom-to-operate review still applies (EULA has no patent licence, SCOPE-ALL §2.1).

**Known gaps:**
1. **Render cost of 64 voices with a reverb each** is near the target. `bench_render` measured a mean of 2.14 ms and a worst of 3.54 ms per 1024-frame callback in one release run. The item-95 speed work keeps every output bit-identical and cuts the render cost by about a third: user cycles 2.49 G to 1.67 G, and under the same machine load a mean of 2.67 ms to 1.74 ms and a worst of 4.30 ms to 3.29 ms. The fixes are DSP loops that kept their state in members, so every output store forced a reload: the biquad, the oscillators' phase and the plate's modulation phases. Also the fractional delay's per-sample modulo and a per-frame branchy copy in the output stage. The worst callback is about 1.5 times the median by construction: with 480-frame blocks (the default 100 blocks a second), every 7.5th 1024-frame callback renders three blocks instead of two. About a quarter of what remains is the plate reverb's delay lines moving through memory (about 170 KB of lines per voice). 5.9 has these late reflections both in this per-source node and in the plate reverb its submix effects use. With many voices the usual setup is one reverb on a bus.
2. **Host-set array inputs:** `AGES_AG_CMD_SET` on an array input returns `AGES_ERR_UNSUPPORTED`. `ages_ag_command` carries 64 bits, so arrays need an addition to the ABI (a host-registered array or a post call that copies elements).
3. **Random sequences differ from 5.9:** every op that draws random numbers (random, array shuffle and random get, noise, grain delay, the synth and trigger ops that randomise) uses our seeded xoshiro128** (`ages::ag::Rng`, decision 5) instead of `FRandomStream`, so a graph seeded the same way gives different values than in 5.9.

---
