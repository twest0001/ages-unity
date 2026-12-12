# Sources

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

**Porting rule:** AGES systems may port Unreal Engine 5.9+ source under the UE EULA (rules in `docs/ARCHITECTURE.md` §1a). Each track lists every ported file with its UE path, version, commit and what changed. **Virtual geometry** is AGES's own original code, contains no Unreal Engine code and never takes ported code.

This file is a log. Each section was written when that piece of work was done, so remarks such as "not yet built" describe that moment; the current state is in [`docs/STATUS.md`](STATUS.md). A "track" is one work package of a system and "the lead" is whoever designed that system (see [`docs/dev/README.md`](dev/README.md)).

## Virtual geometry

Virtual geometry uses only the public descriptions and permissively licensed independent work below.

Each track appends its own section. For every source, give the URL, its licence or status, and what was taken from it.

## Lead (design and contracts), 2026-12-10

The design was written from the lead's prior knowledge of the public material below. No documents were fetched during this step, and no code was copied. All identifiers, constants and data layouts are our own.

| Source | Licence / status | What we took |
|---|---|---|
| Brian Karis, Rune Stubbe, Graham Wihlidal, "A Deep Dive into UE virtual geometry Virtualized Geometry", SIGGRAPH 2021 Advances in Real-Time Rendering course. Slides: https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf | Public talk (description of the technique, no code) | Overall pipeline: ~128-triangle clusters; grouping clusters and simplifying with locked group boundaries; a DAG where parent error ≥ child error and the LOD cut is chosen per cluster from its own and its parent's projected error; two-pass HZB occlusion; compute software raster for small triangles plus hardware raster for large ones, both writing a 64-bit depth+ID visibility buffer; material resolve from the visibility buffer; streaming by groups/pages (future). |
| Epic Games, "UE virtual geometry Virtualized Geometry" user documentation, https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-virtualized-geometry-in-unreal-engine | Public user docs (behaviour only; text not copied; engine source pages linked from the docs are not followed) | Expected user-facing behaviour (fallback mesh, error threshold in pixels). No code. |
| Christopher A. Burns, Warren A. Hunt, "The Visibility Buffer: A Cache-Friendly Approach to Deferred Shading", JCGT 2(2), 2013. https://jcgt.org/published/0002/02/04/ | Academic paper | Storing triangle IDs per pixel and reconstructing attributes during shading. |
| Christoph Schied, Carsten Dachsbacher, "Deferred Attribute Interpolation for Memory-Efficient Deferred Shading", HPG 2015. https://cg.ivd.kit.edu/publications/2015/dais/DAIS.pdf | Academic paper | Analytic barycentrics and screen-space derivatives for the resolve. |
| Ned Greene, Michael Kass, Gavin Miller, "Hierarchical Z-Buffer Visibility", SIGGRAPH 1993 (link to add) | Academic paper | HZB pyramid and conservative box test. |
| Ulrich Haar, Sebastian Aaltonen, "GPU-Driven Rendering Pipelines", SIGGRAPH 2015 Advances course. https://advances.realtimerendering.com/s2015/aaltonenhaar_siggraph2015_combined_final_footer_220dpi.pdf | Public talk | Two-phase occlusion culling with last frame's depth, then a re-test of rejects against the current depth; cluster culling in compute with indirect draws. |
| Graham Wihlidal, "Optimizing the Graphics Pipeline with Compute", GDC 2016 (link to add) | Public talk | Compute triangle/cluster culling feeding indirect draws. |
| Michael Garland, Paul Heckbert, "Surface Simplification Using Quadric Error Metrics", SIGGRAPH 1997. https://www.cs.cmu.edu/~garland/Papers/quadrics.pdf | Academic paper | Quadric-error edge-collapse simplification (via meshoptimizer in Track A). |
| Zina H. Cigolle et al., "A Survey of Efficient Representations for Independent Unit Vectors", JCGT 3(2), 2014. https://jcgt.org/published/0003/02/01/ | Academic paper | Octahedral normal encoding (`VGPacking.EncodeOctNormal`). The decode (`VGDecodeOctNormal`) uses the optimised form published by Rune Stubbe in a public tweet and reproduced in K. Narkowicz, "Octahedron normal vector encoding", https://knarkowicz.wordpress.com/2014/04/16/octahedron-normal-vector-encoding/ (public blog, not engine source). |
| meshoptimizer by Arseny Kapoulkine. https://github.com/zeux/meshoptimizer | MIT | Planned for Track A: clusterizer (`meshopt_buildMeshlets`), simplifier with border locking, cluster partitioning; its `clusterlod` demo as a reference design for the DAG build. The MIT notice must be kept with any vendored code. Use a release where the demo is named `demo/clusterlod.h`; older tags name the same demo `demo/nanite.cpp`, so do not vendor a file with that name. |
| Bevy virtual geometry (meshlet) renderer, https://github.com/bevyengine/bevy (`crates/bevy_pbr/src/meshlet`), and J. Sams' blog posts on it (e.g. https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14/) | MIT OR Apache-2.0 | Confirmation that an independent design along these lines works on wgpu-class APIs (64-bit atomic vis buffer, two-pass occlusion, SW/HW split). No code taken in the lead step. The 0.15 blog post links to third-party reimplementations of unverified origin (clustered simulation, nanite-webgpu, Carrot, IrisVk with no licence, multires under GPL-3.0): do not follow those links. |
| Unity 6000.7 / URP 17.7 public scripting API and the URP/Core package source bundled with the editor (`Editor/Data/Resources/PackageManager/BuiltInPackages`, Unity Companion License), read only for API signatures | Unity licence | RenderGraph API names (`ImportBuffer`, `UseBufferRandomAccess`, `AddComputePass`), the `#pragma require int64bufferatomics` / `use_dxc` pragma names (confirmed in the editor binary), `ComputeShader.IsSupported`. |

## Architect (native libraries, hot-swap, `docs/ARCHITECTURE.md`), 2026-12-10

Written from the audited research docs (animation 625765c, rendering-world cb800a1, multiplayer f2f4064) and the architect's general knowledge of OS loaders and Unity's public APIs. No documents were fetched, no code was read or copied, and the physics research was not read. All identifiers, layouts and formats in `native/include/ages/*.h` are our own.

| Source | Licence / status | What we took |
|---|---|---|
| POSIX `dlopen`/`dlclose` (`RTLD_NOLOAD`), Win32 `LoadLibrary`/`FreeLibrary`/`GetModuleHandle` public documentation (general knowledge) | Public API docs | Loader shim design: shadow copies, unload confirmation |
| David Harel, "Statecharts: A Visual Formalism for Complex Systems", Science of Computer Programming 8(3), 1987 | Academic paper | Hierarchical states as the public basis of `hsm` |
| D. Blackman, S. Vigna, "Scrambled Linear Pseudorandom Number Generators" (xoshiro), ACM TOMS 2021 | Paper; reference code public domain | PRNG choice for `ages_core` (to be implemented from the paper) |
| FNV-1a hash (Fowler, Noll, Vo; public domain) | Public domain | `ages_name_id` |
| Godot 4 GDExtension, `WorkerThreadPool`, `RenderingDevice` user docs (general knowledge) | Public docs (MIT engine) | ABI fit check only (ARCHITECTURE §9) |

## Track A (builder)

| Source | Licence / status | What we took |
|---|---|---|
| meshoptimizer v1.3 (commit 9e1f07b), https://github.com/zeux/meshoptimizer | MIT, notice kept in `Packages/com.twest.virtualgeometry/Native~/meshoptimizer/LICENSE.md` | Vendored unmodified `src/`, built as the Editor-only plugin `vgmeshopt`: spatial cluster builder, attribute simplifier with vertex locks, position remap, cluster partitioner, sphere bounds. `src/meshoptimizer.h` for the C API. |
| meshoptimizer `demo/clusterlod.h`, same repository | MIT | Read as a reference for the DAG loop (partition, lock vertices shared between groups, simplify, re-split, stuck groups). Reimplemented independently in C#; no code copied. |

## Track B (culling)

| Source | Licence / status | What we took |
|---|---|---|
| Ned Greene, Michael Kass, Gavin Miller, "Hierarchical Z-Buffer Visibility", SIGGRAPH 1993 (as cited by the lead; not re-fetched) | Academic paper | Min-depth pyramid and testing a screen rect at the mip where it covers 2x2 texels. |
| Ulrich Haar, Sebastian Aaltonen, "GPU-Driven Rendering Pipelines", SIGGRAPH 2015 (as cited by the lead; not re-fetched) | Public talk | Two-phase occlusion: test against last frame, re-test rejects against this frame. |
| Unity 6000.7 / URP 17.7 public scripting API (RenderGraph compute passes, `SubmitRenderRequest`, `GeometryUtility`) | Unity licence | API usage only. |

No other documents or code were opened for Track B; all code was written for this project from `docs/DESIGN.md` and the contracts.

## Track C (raster and resolve)

All code was written from the design doc and general graphics knowledge; no documents were fetched and no code project was opened or copied.

| Source | Licence / status | What we took |
|---|---|---|
| Marc Olano, Trey Greer, "Triangle Scan Conversion using 2D Homogeneous Coordinates", Graphics Hardware 1997 (from prior knowledge) | Academic paper | Perspective-correct barycentrics from homogeneous edge functions in the resolve. |
| Juan Pineda, "A Parallel Algorithm for Polygon Rasterization", SIGGRAPH 1988 (from prior knowledge), and the top-left fill rule of the D3D/Vulkan rasterisation rules | Academic paper / public API behaviour | Edge-function scan in the compute rasteriser. |
| Unity 6000.7 URP 17.7 package source in `Library/PackageCache` (Unity Companion License), read for API signatures | Unity licence | RenderGraph calls, `IsRenderTargetProjectionMatrixFlipped`, lighting keywords, `InputData`, main-light attenuation under Forward+. |

## Research

Research notes on rendering, animation, multiplayer and physics (each with its own source list) are not part of this repository. Code that came out of that research records its sources in this file.

## Integration (lead), 2026-12-10

No new sources. The merge of tracks A, B and C used only the design, the contracts and the tracks' own code.

## Replay (system #8): lead design, 2026-12-10

**Unreal Engine source** (read in full where listed; nothing copied into the repo at this step). UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. `Engine/Build/Build.version` = 5.9.0, verified. Read from a local sparse checkout, outside the repo. Licence: Unreal Engine EULA. Ported code will go only to `native/systems/replay/epic/` (DESIGN §2.2, §13).

| UE path | What the design takes |
|---|---|
| `Engine/Source/Runtime/NetworkReplayStreaming/NetworkReplayStreaming/Public/NetworkReplayStreaming.h` | streamer interface, goto result (checkpoint + extra time), full/delta checkpoint types |
| `Engine/Source/Runtime/NetworkReplayStreaming/LocalFileNetworkReplayStreaming/{Public,Private}/LocalFileNetworkReplayStreaming.*` | chunked file with summary rewritten in place; checkpoint → next data chunk; replace-or-clear events; read validation; goto; buffer-ahead loading; request cache |
| `Engine/Source/Runtime/NetworkReplayStreaming/InMemoryNetworkReplayStreaming/{Public,Private}/InMemoryNetworkReplayStreaming.*` | rolling buffer trimmed by time, keeping ≥ 1 checkpoint |
| `Engine/Source/Runtime/Engine/{Public,Private}/ReplayTypes.*` | header fields, flags, version gates |
| `Engine/Source/Runtime/Engine/{Public,Private}/ReplayHelper.*` | frame envelope; checkpoint scheduling and the time-boxed checkpoint state machine; delta-checkpoint bookkeeping |
| `Engine/Source/Runtime/Engine/Private/DemoNetDriver.cpp`, `Classes/Engine/DemoNetDriver.h` | playback tick, buffering, goto/skip/jump-to-live tasks, checkpoint load ordering, fast-forward and its finalisation |
| `Engine/Source/Runtime/Engine/Public/{ReplaySubsystem.h,Net/ReplayResult.h,Net/ReplayPlaylistTracker.h,ReplayNetConnection.h}` | engine-side API surface only (stays engine-side in AGES) |

Three bounds gaps found in that code are listed in DESIGN §11.3, so the port doesn't carry them over.

**Unity packages** (Unity Companion License; read only for public API signatures and to decide what is public vs internal; no code copied). Tarballs come from `download.packages.unity.com` and were unpacked in a scratch folder outside the repo.

| Package | What we took |
|---|---|
| `com.unity.netcode.gameobjects` 3.2.1 | which capture points are public (`NetworkSpawnManager.SpawnedObjectsList`, `NetworkObject.PrefabIdHash`/`NetworkObjectId`/`OwnerClientId`, `NetworkVariableBase.WriteField`/`ReadField`, `NetworkTickSystem.Tick`, `NetworkTransform.GetSpaceRelativePosition/Rotation`, `NetworkTransport`, `CustomMessagingManager`, `NetworkPrefabsList`) vs internal (`NetworkMessageManager`, `INetworkHooks`, `UnifiedNetcodeTransport`) |
| `com.unity.netcode` 7.2.0 | public: `GhostInstance` (`ghostId`, `spawnTick`), `GhostType` (explicit `Hash128` conversion; guid fields internal), `NetworkTime.IsFirstTimeFullyPredictingTick`, `NetworkTick.SerializedData`, `HostMigrationData.Get/Set`, `GhostSimulationSystemGroup`; internal or "internal use only": `SnapshotData`, `WorldStateSave`, `TracingDataAccess`, ghost authoring `prefabId` |

**Planned third-party code** (approved by the replay lead for this system): **zstd 1.5.7**, https://github.com/facebook/zstd, used under its **BSD** licence option (dual BSD/GPL-2.0; the GPL option isn't taken). Only `lib/` (`common`, `compress`, `decompress`) is vendored to `native/third_party/zstd/` with its LICENSE, by track R1, which records the sha256.

Tracks R1–R4 add their own subsections below (Replay R1 … R4).


### Replay R1: container, streaming, memory ring, zstd (2026-12-10)

**Unreal Engine source read:** UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a read-only local checkout. Derived code is only in the six files below (three pairs); each carries the AGES derived-file header and is under the Unreal Engine EULA only.

| Ported files (`native/systems/replay/epic/`) | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `replay_header.hpp/.cpp` | `Engine/Public/ReplayTypes.h`, `Engine/Private/ReplayTypes.cpp` (`FNetworkDemoHeader` serialisation and version gates) | Our fields (`ages_replay_head_fixed`) and a CRC-checked fixed-size summary; magic and newer-version gates; every string and the `ages_space` validated. |
| `replay_container.hpp/.cpp` | `NetworkReplayStreaming/LocalFileNetworkReplayStreaming/{Public,Private}/LocalFileNetworkReplayStreaming.*` (`ReadReplayInfo`, `WriteReplayInfo`, `FlushStream`, `FlushCheckpointInternal`, `AddOrUpdateEvent`, `GotoTimeInMS`, `ConditionallyLoadNextChunk`) | AGRP byte layout; `FArchive` and file tasks became write ops and restartable byte-range reads; zstd; scan of unfinished files; bounds on every size, offset, count and index; binary search for goto. The request cache and the buffer-ahead timer are left to the player. |
| `replay_memory_store.hpp/.cpp` | `NetworkReplayStreaming/InMemoryNetworkReplayStreaming/{Public,Private}/InMemoryNetworkReplayStreaming.*` (checkpoint-aligned trimming, goto in a ring, `FInMemoryReplayStreamArchive`) | Keeps serialised chunks at their original offsets; trims to the newest FULL keyframe in front of the window; every read is range-checked (the original copies across chunk ends unchecked, DESIGN 11.3 #1); writes a standalone clip. |

**Third-party code:** zstd **1.5.7** in `native/third_party/zstd/`, unmodified `lib/common`, `lib/compress`, `lib/decompress` and headers, under its **BSD** licence option; sha256 and folder list in `AGES_VENDOR.md`.

Everything else of this track (`src/replay_util.cpp`, `src/replay_compress.cpp`, `src/replay_inspect.cpp`, `tests/`, CMake) is AGES's own code (MIT), written from the design documents.

### Replay R2: recorder, codec, hot-swap state (2026-12-10)

**Unreal Engine source read:** UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a read-only local checkout. Derived code is only in the four files below (two pairs); each carries the AGES derived-file header and is under the Unreal Engine EULA only.

| Ported files (`native/systems/replay/epic/`) | UE source (under `Engine/Source/Runtime/Engine/`) | What changed |
|---|---|---|
| `replay_frame.hpp/.cpp` | `Public/ReplayHelper.h`, `Private/ReplayHelper.cpp` (`FReplayHelper` demo frame writing and `ReadDemoFrame`) | Only the envelope idea is kept (time, level segment, then sized items): our fixed header and `kind, length, payload` records replace packets and export bunches; sizes, counts and time order are checked before use (DESIGN 11.3). |
| `replay_keyframe_policy.hpp/.cpp` | `Public/ReplayHelper.h`, `Private/ReplayHelper.cpp` (checkpoint interval, full/delta checkpoint bookkeeping, `SaveCheckpoint` state machine), `Public/ReplayTypes.h` (full/delta checkpoint kinds) | Works on our image of slots, not actors and connections: the delta set is the slots changed or despawned since the last keyframe; delta chains are bounded; the writer resumes by item count instead of a time budget. |

Everything else of this track (`src/replay_codec.*`, `src/replay_recorder.*`, `src/replay_state_rec.cpp`, `src/replay_plugin.cpp`, `src/replay_player_stub.cpp`, `native/hosts/cli/scenarios_replay.c`, `tests/`) is AGES's own code (MIT), written from the design documents.

### Replay R3: player, seek, fast-forward, interpolation (2026-12-10)

**Unreal Engine source read:** UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from the shared read-only checkout. Derived code is only in the one pair below; both files carry the AGES derived-file header and are under the Unreal Engine EULA only.

| Ported files (`native/systems/replay/epic/`) | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `replay_playback.hpp/.cpp` | `Engine/Private/DemoNetDriver.cpp`, `Engine/Classes/Engine/DemoNetDriver.h` (`TickDemoPlayback`, `ConditionallyProcessPlaybackPackets`, `FGotoTimeInSecondsTask`, `FJumpToLiveReplayTask`, `LoadCheckpoint` ordering, `SkipTimeInternal`, `FinalizeFastForward`), `NetworkReplayStreaming/NetworkReplayStreaming/Public/NetworkReplayStreaming.h` (goto result) | The queued tasks became one resumable state machine over an abstract source; actors, connections, packets and level handling are gone. Fast-forward is time-boxed by a host clock; delta chains are bounded; skipped events are dropped unless marked to be kept; a rebuild after a hot-swap reports nothing. |

Everything else of this track (`src/replay_player.*`, `src/replay_interp.*`, `src/replay_state_play.cpp`, `tests/`) is AGES's own code (MIT), written from the design documents.

### Replay R4: Unity package, netcode adapters, editor tools (2026-12-10)

**No Unreal Engine source was ported for this track**; the package holds no derived code (no `EpicDerived/` folder). The native library it ships in `Plugins/` is built from R1 to R3, whose ported files and licence are listed above.

Three Unreal Engine 5.9.0 files were read only to compare how recorded frames are timed and smoothed in slowed playback (nothing copied): `Engine/Private/ReplayHelper.cpp` (demo time advances by the world's delta), `Engine/Private/DemoNetDriver.cpp` and `Engine/Private/Components/CharacterMovementComponent.cpp` (replays force linear smoothing for characters). The NGO source stamps frames with game time for the same reason.

| Read for API signatures only (nothing copied) | Version | Licence |
|---|---|---|
| `com.unity.netcode.gameobjects` | 3.2.1 | Unity Companion License |
| `com.unity.netcode` (Netcode for Entities) | 7.2.0 | Unity Companion License |
| `com.twest.ages`, `com.twest.ages.editor` | this repository | MIT |

Everything in `Packages/com.twest.ages.replay/` (C#, UXML, USS, icons) is AGES's own code (MIT), written from `docs/systems/replay/DESIGN.md`, `EDITOR.md` and the contract headers.

### Replay merge review (lead), 2026-12-10

No new sources. The review fixes (MIT headers, `sample_channel` by pointer, the incompatible-state test, the package path lookup in `SystemPaths`, the ReplayTest test chaining) use only the design, the contracts and the tracks' own code.

## AGES Track A (native core, loader, CLI host, toolchain), 2026-12-10

All code in `native/core/`, `native/loader/`, `native/hosts/cli/`, `native/tests/`, `native/cmake/` and the three scripts is AGES's own (MIT). **No Unreal Engine source was read for this track** and none is included. Written from the contract headers, `docs/ARCHITECTURE.md` and general knowledge; no documents or code projects were fetched.

| Source | Licence / status | What we took |
|---|---|---|
| D. Blackman, S. Vigna, xoshiro128** 1.1 reference (https://prng.di.unimi.it/, from prior knowledge, not fetched) | Public domain | `ages::Rng`; the test's expected sequence for state {1,2,3,4} |
| splitmix64 (S. Vigna, from prior knowledge) | Public domain | Seeding `Rng`; hashing in `HashMap64` |
| CRC-32 (IEEE 802.3) and FNV-1a | Public standards / public domain | Blob checksum; test and CLI state hashes |
| Taylor series of sin, cos, atan; quaternion algebra | Textbook mathematics | `ages::dmath` |
| POSIX, glibc and Win32 public API behaviour (from prior knowledge) | Public API docs | Loader platform layer |

## AGES Track C (Unity binding, generator, packages, village sample), 2026-12-10

All code in `scripts/gen_bindings.py`, `Packages/com.twest.ages*/` and `Assets/AgesSamples/` is AGES's own (MIT). **No Unreal Engine source was read for this track**, nothing was copied from any `epic/` folder, and there is no `EpicDerived/` folder. The generated `.g.cs` files are mechanical translations of the AGES C headers.

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API, Burst, Collections and Mathematics packages shipped with the editor (read for API behaviour only) | Unity licence | `SharedStatic`, `delegate* unmanaged`, jobs, `PluginImporter`, `IPreprocessBuildWithReport`, UI Toolkit, PlayerLoop |
| The verbatim Unreal Engine EULA in `LICENSE-UnrealEngine-EULA.md`, sections 7, 8a, 21 and 22 | Legal text | The credit lines quoted in the About window and READMEs; the royalty and fork-notice summaries (draft wording) |
| FNV-1a (public domain) | Public domain | Name and tag ids, matching `ages_name_id` and `ages_tag_id` |


## AGES Track B (smart objects, state machine, tag matching), 2026-12-10

**This track read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (also the head of branch `release` in the clone, `Engine/Build/Build.version` 5.9.0), in a sparse clone outside the repository. Derived code is only in the four files below; each carries the AGES derived-file header and is under the Unreal Engine EULA only.

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `native/epic/tags/tag_match.hpp` | `Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h`, `.../Private/GameplayTagContainer.cpp` (`HasTag`, `HasAny`, `HasAll`, parent expansion) | Containers become up to two spans of `uint32` ids; the cached parent list becomes an `is_a` callback; id 0 is never contained; one three-clause (all / any / none) test where an empty clause passes. No allocation. |
| `native/epic/tags/tag_query.hpp` | `Source/Runtime/GameplayTags/Private/GameplayTagContainer.cpp` (`FQueryEvaluator`), `.../Classes/GameplayTagContainer.h` | Reads an untrusted `AGTQ` blob (layout in `ages_tags_defs.h`) instead of the in-engine token array: every length, index and nesting level (max 32) is checked and trailing or missing tokens are errors. Returns `ages_result`. |
| `native/systems/sobj/epic/slot_rules.hpp` | `Plugins/Runtime/SmartObjects/Source/SmartObjectsModule/Public/SmartObjectRuntime.h`, `.../Private/SmartObjectRuntime.cpp`, `.../Private/SmartObjectSubsystem.cpp` (claim, occupy, free, abort, find filtering) | Plain functions over a POD slot record; states are bit values so a query can combine them; the owner is a 64-bit claim id plus a host claimer value. Left out: claim priorities, world-condition preconditions, user tag filters, behaviour definitions, entrances, annotations. |
| `native/systems/hsm/epic/execution.hpp` | `Plugins/Runtime/StateTree/Source/StateTreeModule/Private/StateTreeExecutionContext.cpp` (state selection, transition triggering, enter/exit, completion), `.../Public/StateTreeTasksStatus.h`, `.../Private/StateTreeTasksStatus.cpp` | Flat validated tree and POD instance data (saved as bytes). Tasks are run by the host: enter/exit commands out, results in. Conditions compare one parameter with a constant; delayed transitions became a time-in-state trigger; child selection is in order or random from the instance's own PRNG; completion transitions compete by priority with all others (the original gives them none: a deliberate departure); each task activation is numbered and a result must quote the number. Left out: linked and sub-trees, global tasks, evaluators, property bindings, utility selection, schemas, debugging and async paths. |
| `native/epic/tags/include/ages/epic/ages_tags_defs.h` | `Runtime/GameplayTags/Classes/GameplayTagContainer.h`; `Runtime/GameplayTags/Private/GameplayTagsManager.cpp` (ConstructNetIndex); `GameplayAbilities/Public/GameplayCueSet.h` | Query expression type values and token stream layout (v0); net index ordering and InvalidTagNetIndex rule; cue tag → handler nearest-parent routing. Re-expressed as C blob layouts (AGTQ, AGTD, AGCR); our own FNV-1a dictionary hash instead of StrCrc32. No code copied. |

`native/include/ages/ages_tags.h` (AGES's own ABI header, MIT) and `ages_tags_defs.h` are copies, unchanged, of commit `ff56ceb` (`dev/port-ability`); the `ages_tags_defs.h` row above is copied from that track's entry so main's record is complete.

Everything else in this track is AGES's own code (MIT): both public headers, `systems/*/src/`, tests and CLI scenarios. That includes the sobj spatial hash, which is not a port: the engine's hash grid wrapper was read (`SmartObjectHashGrid.h/.cpp`), the grid it wraps (`THierarchicalHashGrid2D`) was not, and no code or layout was taken from either.

## Move lead (design and contracts, `docs/systems/move/DESIGN.md`), 2026-12-10

**This lead read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched file by file through the GitHub API into a local copy outside the repository. Fetched in full: `Engine/Plugins/Experimental/Mover/Source/Mover` (214 files) and `Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction` (52 files). Neither has a `.tps` file or third-party code; no MPL-2.0, GPL or LGPL code is involved.

Read for the design (under `Mover/`): `Private/MoveLibrary/{MovementUtils,AsyncMovementUtils,FloorQueryUtils,GroundMovementUtils,AirMovementUtils,BasedMovementUtils,MovementMixer}.cpp`, `Private/MovementModeStateMachine.cpp`, `Private/MoverDataModelTypes.cpp`, `Private/MoverSimulationTypes.cpp`, `Private/DefaultMovementSet/Modes/{AsyncWalkingMode,AsyncFallingMode,AsyncFlyingMode,AsyncNavWalkingMode}.cpp`, `Private/DefaultMovementSet/CharacterMoverComponent.cpp`, `Private/DefaultMovementSet/LayeredMoves/BasicLayeredMoves.cpp`, `Private/DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.cpp`, `Private/DefaultMovementSet/MovementModifiers/StanceModifier.cpp`, `Private/Backends/MoverNetworkPredictionLiaison.cpp`, and the matching `Public/` headers; the settings headers listed below. Under `NetworkPrediction/`: `Public/Services/NetworkPredictionService_{Rollback,Input,Smooth,Interpolate}.inl`, `Public/NetworkPredictionSettings.h`. Line counts in DESIGN §2 were measured on these files.

| Derived file | UE source (under `Engine/Plugins/Experimental/Mover/Source/Mover/`) | What changed |
|---|---|---|
| `native/systems/move/epic/include/ages/epic/ages_move_defs.h` | `Public/DefaultMovementSet/Settings/CommonLegacyMovementSettings.h`, `.../Settings/StanceSettings.h`, `.../Modes/{WalkingMode,FallingMode,FlyingMode,NavWalkingMode}.h` (the `Async*` counterparts declare the same fields), `.../LayeredMoves/{BasicLayeredMoves,LaunchMove,MultiJumpLayeredMove}.h`, `.../InstantMovementEffects/BasicInstantMovementEffects.h`, `.../MovementModifiers/{StanceModifier,InstancedStanceModifier}.h`, `Public/LayeredMove.h` (mix and finish modes), `Public/MoveLibrary/MovementUtilsTypes.h` | Settings and parameter fields become C structs with `size, version`, fixed-width types and explicit padding; UE defaults kept in comments in centimetres and degrees (the library converts to host units and radians); `UCurveFloat`/`UCurveVector` become curve ids; actor/component references become host body ids; names use our style. Epic's notice lines kept verbatim. |

Everything else from this lead is AGES's own code (MIT): `native/systems/move/include/ages/ages_move.h`, `native/systems/move/tests/contract_check.c`, `native/tests/headers/check_move_headers.sh` and `parse_move_headers.py`, and the docs under `docs/systems/move/`.

## Move Track A (runtime, `native/systems/move/src/`), 2026-12-10

**This track read no Unreal Engine source and ports none.** It works from `docs/systems/move/DESIGN.md`, the public headers and the AGES first-system code. Everything it wrote is AGES's own (MIT): `native/systems/move/CMakeLists.txt`, `src/**` except `src/net/`, `tests/core_*`, `native/hosts/cli/move_toyworld.h` and `scenarios_move.c`. No third-party code was added.

## Move Track B (ported simulation, `native/systems/move/epic/`), 2026-12-10

**This track read and ported Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy, only under `Engine/Plugins/Experimental/Mover/Source/Mover/`. No third-party code is involved. Every file below carries the derived-file header and Epic's notice lines; paths in the second column are under that `Mover/` folder.

| Derived file (under `native/systems/move/epic/`) | UE source |
|---|---|
| `sim/sim_state.hpp` | `Public/MoverDataModelTypes.h`, `Public/MoveLibrary/{FloorQueryUtils,BasedMovementUtils}.h`, `Public/{LayeredMove,MovementModifier,MovementModeStateMachine}.h` |
| `lib/lib.hpp` | `Public/MoveLibrary/{MovementUtils,AsyncMovementUtils,FloorQueryUtils,GroundMovementUtils,AirMovementUtils,BasedMovementUtils,MovementMixer}.h` |
| `lib/queries.cpp` | `Private/MoveLibrary/{AsyncMovementUtils,FloorQueryUtils}.cpp` (component moves, hit selection, pull-back) |
| `lib/movement.cpp` | `Private/MoveLibrary/{MovementUtils,AsyncMovementUtils}.cpp` |
| `lib/floor.cpp` | `Private/MoveLibrary/FloorQueryUtils.cpp` |
| `lib/ground.cpp` | `Private/MoveLibrary/GroundMovementUtils.cpp` |
| `lib/air.cpp` | `Private/MoveLibrary/AirMovementUtils.cpp` |
| `lib/based.cpp` | `Private/MoveLibrary/BasedMovementUtils.cpp` |
| `modes/modes.hpp` | `Public/{MovementMode,MoverSimulationTypes}.h`, `Public/MoveLibrary/MovementUtilsTypes.h` |
| `modes/{walking,falling,flying,nav_walking}.cpp` | `Private/DefaultMovementSet/Modes/Async{Walking,Falling,Flying,NavWalking}Mode.cpp` |
| `sim/internal.hpp` | `Public/{LayeredMove,MoveLibrary/MovementMixer,MovementModeStateMachine}.h` |
| `sim/moves.cpp` | `Private/{LayeredMove,LayeredMoveGroup}.cpp`, `Private/DefaultMovementSet/LayeredMoves/{BasicLayeredMoves,LaunchMove,MultiJumpLayeredMove}.cpp`, `Private/DefaultMovementSet/MovementModifiers/JumpToModifier.cpp` (jump-to timing), `Private/MoveLibrary/MovementMixer.cpp` |
| `sim/state_machine.cpp` | `Private/MovementModeStateMachine.cpp`, `Private/DefaultMovementSet/CharacterMoverComponent.cpp`, `.../InstantMovementEffects/BasicInstantMovementEffects.cpp`, `.../MovementModifiers/{StanceModifier,InstancedStanceModifier}.cpp` |
| `sim/sim.cpp` | the settings headers listed in the move lead's section (defaults), `Private/MoverTypes.cpp` (tags) |

How it differs from the originals, besides engine types and names:

- Component moves, floor tests and overlaps are host collision queries. Every axis comes from the host's space and every centimetre constant is converted to host units.
- The blackboard (last floor, last dynamic base, nav cache) is part of the state, so it rolls back. Commands replace the scheduled effect and move queues. Crouch and root motion come from the input.
- After a sweep, the position is taken from that sweep's own trace. The original uses the first start point, which differs only after a depenetration.
- Walking: after sliding, the position is the end of the last sweep. The original adds the last sweep's delta times the whole slide fraction, which can overshoot into the second wall.
- Walking: the floor is checked while standing still according to `floor_check_policy`. The 5.9 async mode has this commented out; a starting penetration is pushed out.
- Jump-to takes its timing from the jump-to modifier (step time over duration). The layered move in 5.9 adds the step time in seconds to a fraction.
- Teleport finds a free spot from overlap and penetration results; the engine's spot search is not ported.
- Nav walking: the sweep against other pawns is left out (a query cannot ask for characters only). The projection timer starts at 0 instead of a random offset. The search extent is twice the radius and half the height. A line query returns one hit, so projecting to the top or the closest surface is the same.
- If a sweep result is truncated and holds only overlaps the shape is moving out of, one of them is kept as the blocking hit, because the first real contact may have been cut off.
- Move durations are compared with a 0.001 ms tolerance, because they arrive as float seconds.

Kept as 5.9 does it, although it may surprise:

- Directional intent is not normalised when the velocity is turned towards it, so with the default turning boost a half-strength stick settles at about 0.67 m/s, not half of 8 m/s. Sliding along a wall is slow for the same reason (about 1.6 m/s at 45 degrees). Since track D this is kept only with `analog_speed_proportional` off; the default (on) is a departure, see track D below.
- With no move input type, walking and falling give zero horizontal velocity.
- Landing on a moving base does not subtract the base's velocity.

## Move Track C-net (prediction and networking, `native/systems/move/epic/np/`), 2026-12-10

Ported from Unreal Engine 5.9.0 (release tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`), read from a local copy. `NP/` is `Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction/`, `Mover/` is `Engine/Plugins/Experimental/Mover/Source/Mover/`.

| File | Original |
|---|---|
| `np/np.{hpp,cpp}` | `NP/Public/Services/NetworkPredictionService_{Input,Rollback,Interpolate}.inl`, `NP/Public/NetworkPredictionSettings.h`, `NP/Public/NetworkPredictionSerialization.h` (fixed-tick offset), `Mover/Private/MoverDataModelTypes.cpp` (`ShouldReconcile`, `Interpolate`, `NetSerialize` quantization, `Decay`) |

Also read, with nothing copied from them: `NP/Public/Services/NetworkPredictionService_Smooth.inl`, `NP/Public/{NetworkPredictionInstanceData,NetworkPredictionTickState}.h`, `NP/Private/NetworkPredictionWorldManager.cpp`, `Mover/Private/Backends/MoverNetworkPredictionLiaison.cpp`.

How it differs from the originals:

- Plain data and free functions that live in the world state, so a rollback, a save and a library swap carry them.
- Owner states and inputs go over the wire without loss, so a client that re-simulates reproduces the server bit for bit. The 5.9 quantization steps apply to proxy states only.
- While the input buffer is starved, the server repeats the last input with its move input scaled by 0.25 per faulted tick. Nothing in the two modules calls `Decay`; the amount is ours.
- Reconcile tolerance, teleport distance and the steps are converted from centimetres to host units.

The packet layout, validation and runtime glue (`native/systems/move/src/net/`), the tests and the `move_net` scenario are our own code.


## Move Track D-unity (Unity packages, sample, `Packages/com.twest.ages.move*`), 2026-12-10

All code in `Packages/com.twest.ages.move/` and `Packages/com.twest.ages.move.netcode/` outside `EpicDerived/`, and in `Assets/AgesSamples/Movement/`, is AGES's own (MIT). `Runtime/EpicDerived/Generated/AgesMoveDefs.g.cs` is the generator's mechanical translation of the derived `ages_move_defs.h` and carries that header's notice. Unity sources read: the public scripting API (`CapsulecastCommand`, `BoxcastCommand`, `RaycastCommand`, `OverlapCapsuleCommand`, `Physics.ComputePenetration`, `NavMesh.SamplePosition`, PlayerLoop) and Netcode for GameObjects' public API.

Two changes to derived files (both keep their headers and Epic's notices):

- `epic/lib/ground.cpp` (`step_over`): the floor after a step up is searched from where the step down ends, as `UGroundMovementUtils::TestMoveToStepOver` does in UE 5.9 (`GroundMovementUtils.cpp`, `FindFloor` from the component's location after the move, around line 319). The port searched from the raised start, so stairs were refused as unperchable with `perch_radius_threshold` 0.1 or more. Checked against the same 5.9.0 file as track B's row.
- `analog_speed_proportional` in `ages_move_common_settings` (`ages_move_defs.h`, `epic/lib/movement.cpp`, the three ground and air modes, `sim/sim.cpp`): a departure, default on. The turning blend uses the input's direction, so a partial stick settles at that fraction of top speed. Off gives the 5.9 rule exactly.
## Sky port lead (design and contracts, `docs/systems/sky/`), 2026-12-10

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Files were fetched one by one (blobs by SHA at that commit) into a local copy, outside the repository. The full list of files read is in `docs/systems/sky/DESIGN.md` §12: the sky atmosphere, height fog, volumetric fog, volumetric cloud, volumetric render target and local fog volume renderer code (`Source/Runtime/Renderer/Private/`), their shaders (`Shaders/Private/`), the four environment components and their scene proxies (`Source/Runtime/Engine/`), and `SkyAtmosphereCommonData.{h,cpp}`.

| File | Derived? | UE source (under `Engine/`) | What changed |
|---|---|---|---|
| `native/systems/sky/include/ages/ages_sky.h` | **No** (our code, MIT) | — | Our own C ABI. Field names, units and defaults *describe* UE's component properties and console variables (as values, converted to km / m / lux); no code or layout was copied. The GPU constant blocks are our own packing. |
| `native/systems/sky/epic/internal/ages/epic/ages_sky_epic.h` | **Yes** (EULA only) | `Source/Runtime/Engine/Public/Rendering/SkyAtmosphereCommonData.{h,cpp}`; `Source/Runtime/Renderer/Private/{SkyAtmosphereRendering,FogRendering,SceneCore,VolumetricFog,VolumetricCloudRendering,VolumetricRenderTarget,LocalFogVolumeRendering}.cpp`; `Source/Runtime/Engine/Private/Components/{SkyAtmosphere,ExponentialHeightFog,VolumetricCloud,LocalFogVolume}Component.cpp` | Declarations only: C functions and POD structs for the CPU algorithms the native track ports (`FAtmosphereSetup` fields, view data, fog constants, froxel grid, cloud shadow matrices, render-target view state, fog-volume packing). UObject/`FVector`/`FMatrix`/cvars replaced by plain values, `ages_space` and the quality block. |
| `native/tests/headers/check_sky_headers.sh`, `sky_headers_check.c` | No | — | Compile checks. |

**Not ported, by decision:** `Shaders/Private/Random.ush` (its `Random1-4.tps` list third-party noise with licences "None available", plus ashima webgl-noise), `FastMath.ush` (ShaderFastLibs, `FastMathThirdParty.tps`), `ColorMap.ush`, the engine blue-noise texture and the default cloud material (Epic content). Tracks write their own replacements (DESIGN §13).

## Sky Track A (native `ages_sky`), 2026-12-10

**This track read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. Derived code is only in `native/systems/sky/epic/`; each file carries the AGES derived-file header and is under the Unreal Engine EULA only. Paths below are under `Engine/Source/Runtime/`.

| Ported file (`native/systems/sky/epic/`) | UE source | What changed |
|---|---|---|
| `sky_atmosphere.c` | `Engine/Private/Rendering/SkyAtmosphereCommonData.cpp`, `Engine/Public/Rendering/SkyAtmosphereCommonData.h`, `Renderer/Private/SkyAtmosphereRendering.cpp` (common parameters, sun disc luminance, light preparation, LUT sizes) | Plain C without engine types or console variables; Rec.709 only; world positions in host units and axes (UE's Z-up literals run in UE coordinates converted with the host basis), so every host gets the same physical frame. |
| `sky_fog.c` | `Renderer/Private/FogRendering.cpp`, `SceneCore.cpp` (`FExponentialHeightFogSceneInfo`), `VolumetricFog.cpp`, `Froxel/FroxelGridUtils.cpp`, `RenderCore/Public/RenderUtils.h` (`CalculateGridZParams`), `Core/Public/Math/Halton.h` | Writes our constant blocks; parameters per metre converted to host units; heights along the host's up; no orthographic height adjustment, simple-fog or reduced shader-set paths; one directional light; Rec.709 luminance; the grid Z exponent is bounded. |
| `sky_clouds.c` | `Renderer/Private/VolumetricCloudRendering.cpp`, `VolumetricRenderTarget.cpp`, `Engine/Classes/Components/VolumetricCloudComponent.h`, `Engine/Private/Components/SkyLightComponent.cpp` (cloud AO defaults), `Core/Public/Math/OrthoMatrix.h` | Writes our constant block; light matrices built from the host basis in double precision, camera-relative, with an exact inverse; the render-target history is also dropped when resolution or mode changes; no material, empty-space skipping or debug paths. |
| `sky_local_fog.c` | `Renderer/Private/LocalFogVolumeRendering.{cpp,h}` (view sorting data, sort key), `Engine/Private/LocalFogVolumeSceneProxy.cpp`, `Engine/Classes/Components/LocalFogVolumeComponent.h`, `Core/Public/GenericPlatform/GenericPlatformMath.h` (`StoreHalf`) | Plain C; the volume's local frame is built from the host basis with local up as the third axis; a rotation's inverse is its transpose; priority and distance order kept (drawn from lowest priority and farthest, the cap keeps the other end). |
| `sky_defaults.c` | `Engine/Private/Components/{SkyAtmosphere,ExponentialHeightFog,VolumetricCloud,LocalFogVolume,DirectionalLight}Component.cpp` and their headers, `Engine/Public/Rendering/ExponentialHeightFogData.h`, console variables in `Renderer/Private/{SkyAtmosphereRendering,VolumetricFog,VolumetricCloudRendering,VolumetricRenderTarget,LocalFogVolumeRendering}.cpp` | Default values and clamps only, converted to km, m and lux. |
| `sky_epic_private.h` | As `sky_defaults.c`; `SkyAtmosphereRendering.cpp` (aerial-perspective start depth) | Declarations and small vector helpers shared inside the library. |

Also read to settle values and conventions, with no code taken: `Renderer/Private/{LightRendering.h,ScenePrivate.h,DeferredShadingRenderer.h,RendererUtils.cpp}`, `Renderer/Public/VolumeRendering.h`, `Engine/Public/{SceneView.h,SceneUtils.h,LightSceneProxy.h}`, `Core/Public/Math/Float16.h`. `Random.ush`, `FastMath.ush`, `ColorMap.ush` and third-party code were not read or ported.

Everything else in this track is AGES's own code (MIT): `native/systems/sky/src/`, `tests/`, `CMakeLists.txt` and `native/hosts/cli/scenarios_sky.c`. The cloud density model parameters, presets other than the desktop one, the state format and the ABI handling are ours. `tests/defaults_match_ue.cpp` cites the UE file and line of each default it checks.

## Sky track B (atmosphere and fog shaders), 2026-12-10

**Unreal Engine source read** under the EULA, all of it 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy (outside the repository). Under `Shaders/Private/`: `SkyAtmosphere.usf`, `SkyAtmosphereCommon.ush`, `ParticipatingMediaCommon.ush`, `HeightFogCommon.ush`, `HeightFogPixelShader.usf`, `HeightFogVertexShader.usf`, `VolumetricFog.usf`, `Froxel/FroxelGrid.ush`, `LocalFogVolumes/*`, `MonteCarlo.ush`, `SHCommon.ush`, and parts of `Common.ush` and `ReflectionEnvironmentShared.ush` (both fetched by this track; they are includes of ported files). Under `Source/Runtime/Renderer/Private/`, for the parameters those shaders take: `SkyAtmosphereRendering.cpp`, `FogRendering.cpp`, `VolumetricFog.cpp`, `LocalFogVolumeRendering.cpp`. `Random.ush` and `FastMath.ush` were not opened.

Derived files, all in `Packages/com.twest.ages.sky/Shaders/EpicDerived/Atmosphere/`, EULA only. Common to all of them: resources and constants come from our engine-neutral bindings, engine macros are gone, functions are renamed, and the up axis and units come from the constants.

| File | UE source (under `Engine/Shaders/Private/`) | What changed |
|---|---|---|
| `AgesSkyEpicCommon.hlsl` | `Common.ush`, `ReflectionEnvironmentShared.ush` | Only the functions used: ray/sphere intersection, froxel depth slice mapping, cubemap mip from roughness, one constant. |
| `AgesSkyParticipatingMedia.hlsl` | `ParticipatingMediaCommon.ush` | Phase functions and transmittance/extinction helpers only. |
| `AgesSkyAtmosphereCommon.hlsl` | `SkyAtmosphereCommon.ush`, parts of `SkyAtmosphere.usf` | Our own arc cosine and arc tangent; the 360-degree aerial perspective of capture views uses a basis built from the up axis. |
| `AgesSkyAtmosphereIntegrate.hlsl` | `SkyAtmosphere.usf` (integration) | One ray struct instead of compile-time switches; shadows and cloud occlusion through engine hooks; virtual shadow maps, separate Mie/Rayleigh outputs and cloud depth tracing removed; interleaved gradient noise. |
| `AgesSkyAtmosphereLuts.hlsl` | `SkyAtmosphere.usf` (LUT kernels); `SkyAtmosphereRendering.cpp` (sphere sample buffer) | Fixed group sizes; sphere directions generated in the kernel with our hash; holdout removed. |
| `AgesSkyAtmosphereSky.hlsl` | `SkyAtmosphere.usf` (sky and aerial perspective passes) | Split into a sky function and an aerial perspective function; MSAA depth, holdout, alpha propagation, cloud depth and debug passes removed. |
| `AgesSkyHeightFogCommon.hlsl` | `HeightFogCommon.ush` | Heights along the up axis; project settings became constants or a macro; mobile, planar reflection, vertex fog, holdout and higher-order froxel filtering removed. |
| `AgesSkyFogComposite.hlsl` | `HeightFogPixelShader.usf` | Position from the depth buffer; also callable for transparent materials; light shafts, water, cloud compositing, screen-space scattering and alpha propagation removed. |
| `AgesSkyVolumetricFog.hlsl` | `VolumetricFog.usf`, `Froxel/FroxelGrid.ush`, `HeightFogCommon.ush` (history UV) | Froxels registered to pixels by the grid pixel size; both atmosphere lights; shadows, cloud shadows, sky light and local lights through hooks; history fix-up loads texels; UE dynamic GI, ray tracing, DFAO, light functions, volumetric lightmap, virtual shadow maps, UE many-light, rect lights, mobile and the rasterised shadowed-light pass removed (comments mark where the lighting paths were); smaller divide guard for per-host-unit extinction. |
| `AgesSkyLocalFogCommon.hlsl` | `LocalFogVolumes/LocalFogVolumeCommon.ush`, `VolumetricFog.usf` (local fog voxelisation); `LocalFogVolumeRendering.cpp` (record packing) | Records from a structured buffer with our own unpacking; lights from the constants and the sky light hook. |
| `AgesSkyLocalFog.hlsl` | `LocalFogVolumes/LocalFogVolumeTiledCulling.usf`, `LocalFogVolumeSplat.usf` | Tile planes from view rays; HZB culling and half resolution removed; the splat leaves the volumetric fog range to volumetric fog (a macro restores UE's behaviour). |

Our own code (MIT, not derived): everything in `ShaderLibrary/` that this track wrote (bindings and hooks, common conventions, PCG and interleaved gradient noise, arc cosine / arc tangent / reciprocal fits made for this project, the froxel conservative depth kernel, the generated constants), `Editor/ShaderChecks/`, `scripts/gen_sky_hlsl.py`, `scripts/check_sky_shaders.sh` and `scripts/check_sky_axes.sh`.

## Sky track C (cloud shaders), 2026-12-10

**Unreal Engine source read** under the EULA, all of it 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy (outside the repository). Under `Shaders/Private/`: `VolumetricCloud.usf`, `VolumetricCloudCommon.ush`, `VolumetricCloudMaterialPixelCommon.ush`, `VolumetricRenderTarget.usf`, `BlueNoise.ush`, `BlueNoiseCommon.ush`, `MonteCarlo.ush`; under `Source/Runtime/Renderer/Private/`, for the parameters those shaders take: `VolumetricCloudRendering.cpp`, `VolumetricRenderTarget.cpp`. `Random.ush` and `FastMath.ush` were not opened, and no texture of the engine is used.

Derived files, all in `Packages/com.twest.ages.sky/Shaders/EpicDerived/Clouds/`, EULA only. Common to all of them: our constants and bindings, camera-relative host positions, up axis and units from the constants, our hashes and blue noise, functions renamed.

| File | UE source (under `Engine/Shaders/Private/`) | What changed |
|---|---|---|
| `AgesSkyCloudLayer.hlsl` | `VolumetricCloudMaterialPixelCommon.ush`, `VolumetricCloud.usf` (layer spheres, scene depth) | Layer in host units; ray/sphere form that keeps precision at planet radius. |
| `AgesSkyCloudShadowData.hlsl`, `AgesSkyCloudShadowSample.hlsl` | `VolumetricCloudCommon.ush` | Our uv convention; also provides the two cloud hooks of the sky kernels. |
| `AgesSkyCloudTracing.hlsl` | `VolumetricCloud.usf` (`MainCommon`), `VolumetricCloudMaterialPixelCommon.ush` | A compute kernel; the AGES cloud model in place of the material; min/max scene depth taken from the full resolution buffer; second light is a runtime branch; one aerial perspective volume with the nearer of the two start distances; fog through the fog composite; local lights and empty space skipping through the two files below. Holdout, virtual shadow maps and debug views removed. |
| `AgesSkyCloudShadows.hlsl` | `VolumetricCloud.usf` (shadow trace, filter, temporal), `MonteCarlo.ush` (uniform hemisphere) | Compute kernels; a half resolution trace samples the texel the temporal pass writes; last frame's light frame is kept in a GPU buffer. |
| `AgesSkyCloudReconstruct.hlsl` | `VolumetricRenderTarget.usf` (reconstruction) | A compute kernel; reprojection at the distance along the unjittered ray; the fogged side output for translucent surfaces removed. AGES addition (merge): a fresh traced sample is blended into the reprojected history, clamped to the traced neighbourhood (`AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION`, DESIGN §14.10). |
| `AgesSkyCloudCompose.hlsl` | `VolumetricRenderTarget.usf` (composition) | Upsampling mode from the constants; late fog through the fog composite; water, MSAA, holdout and stereo removed. |
| `AgesSkyCloudLocalLights.hlsl` | `VolumetricCloud.usf` (`CLOUD_SAMPLE_LOCAL_LIGHTS`) | The light list, falloff, cone and opaque shadows come from the engine's local light hook instead of the forward light grid. |
| `AgesSkyCloudEmptySpaceSkipping.hlsl` | `VolumetricCloud.usf` (`SHADER_EMPTY_SPACE_SKIPPING_CS`); `VolumetricCloudRendering.cpp` (its settings and their defaults) | The cloud model's conservative density in place of the material output; settings are defines; a barrier after every reduction step. The tracer skips whole steps from its first sample, where the original counts the steps from the camera. |

Our own code (MIT, not derived): everything in `ShaderLibrary/Clouds/` (cloud resource declarations, the cloud density model, GPU noise generation, blue noise lookup) and `Editor/NoiseGen/` (CPU noise generation and its validator), and the textures in `Textures/`, which that code generates. Methods come from publications: Perlin, "Improving Noise" (SIGGRAPH 2002); Worley, "A Cellular Texture Basis Function" (SIGGRAPH 1996); Schneider, "The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn" (SIGGRAPH 2015); Ulichney, "The void-and-cluster method" (1993).

## Sky track D (Unity package `com.twest.ages.sky`), 2026-12-10

No Unreal Engine source was read and none was ported. The merge added `Runtime/Rendering/SkyLocalLights.cs` and the local light hook in `Shaders/Unity/AgesSkyUnityHooks.hlsl` (URP's attenuation; our code). Everything this track wrote (`Packages/com.twest.ages.sky/` outside the `EpicDerived/` folders, `ShaderLibrary/`, `Editor/ShaderChecks/` and `Editor/NoiseGen/`, and `Assets/AgesSamples/Sky/`) is our own code (MIT). The `.shader` and `.compute` adapters in `Shaders/Unity/` include the derived files of tracks B and C and are built against them. The binaries in `Plugins/` are built from `native/systems/sky/` and link its `epic/` folder (see `NOTICE.md` in the package).

## Audio graph lead (`audiograph` design and contracts), 2026-12-10

**This step read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched file by file through the GitHub API into a local copy (outside the repository). Read in full or in part:
- `Engine/Plugins/Runtime/<audio-graph>/Source/GraphCore/**` (operator interface, graph operator, operator builder, graph algorithms, operator settings, literals, vertices, variables, dynamic operator fade)
- `Engine/Plugins/Runtime/<audio-graph>/Source/Generator/Private/Generator.cpp` (render, overflow and finish logic)
- `Engine/Plugins/Runtime/<audio-graph>/Source/StandardNodes/**` (node list, vertices and DSP dependencies only; no node body was ported in this step)
- `Engine/Source/Runtime/SignalProcessing/**` (include closure of the nodes; `SignalProcessing.Build.cs` for third-party links)
- `Engine/Plugins/Runtime/<audio-graph>/Source/Frontend/{Public,Private}/`: `Trigger.h/.cpp`, `Time.h`, `Primitives.h/.cpp`, `FrontendDocument.h`, `FrontendGraphBuilder.h/.cpp`, `FrontendGraph.h/.cpp`, `FrontendLiteral.h`, `InputNode.h/.cpp`, `OutputNode.h/.cpp`, `LiteralNode.h`, `Enum.h`, `ArrayNodes.h`, `FrontendDataTypeTraits.h`, `ParameterPack.h`, `FrontendDocumentVersioning.h`
- `Engine/Plugins/Runtime/<audio-graph>/Source/Engine/{Private/WavePlayerNode.cpp, Public/Wave.h, Private/Wave.cpp, Private/WaveTablePlayerNode.cpp, Public/WaveTable.h}`

Derived code is in one file; it carries the AGES derived-file header and is under the Unreal Engine EULA only.

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `native/systems/audiograph/epic/include/ag/trigger.hpp` | `Plugins/Runtime/<audio-graph>/Source/Frontend/Public/Trigger.h`, `.../Private/Trigger.cpp` | `FTrigger` becomes the POD `ages::ag::Trigger`: a fixed array of 64 pending frames instead of a `TArray` (no allocation on the audio thread; overflow drops the latest frame and counts it), no operator settings object (block size stored), no data-type registration; the same advance, look-ahead and `ExecuteBlock` semantics. |

Our own (MIT): `native/systems/audiograph/include/ages/ages_audiograph.h` (all identifiers, the `AAGR` blob layout and every struct are ours), `native/systems/audiograph/src/ag_op.hpp` (op framework; its function-pointer shape follows 5.9's `IOperator` execute/post-execute/reset functions, no code copied), `native/tests/headers/{audiograph_headers_check.c,audiograph_internal_check.cpp,check_audiograph_headers.sh}`, and `docs/systems/audiograph/**`.

Other sources:

| Source | Licence / status | What we took |
|---|---|---|
| Unity Native Audio Plugin SDK, https://github.com/Unity-Technologies/NativeAudioPlugins (`NativeCode/AudioPluginInterface.h`) | MIT | Nothing yet. Track D vendors the header unmodified, with its LICENSE, for the audio shim, and records the commit here. |
| xoshiro128** (Blackman, Vigna), via `ages_core` | Public domain | Op PRNG (replaces `FRandomStream`). |

No GPL/LGPL/MPL code is in the port closure; `SignalProcessing`'s Ogg/Vorbis, Opus and libsamplerate links are used only by encoders, which are not ported. smbPitchShift, Oodle and Bink were not read.

## Audio graph track B (DSP library and effect ops), 2026-12-10

**This track read and ported Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Two more folders (`Runtime/Core/Private/Math`, `Runtime/AudioMixerCore/Public`) were also read. Every file below is under `native/systems/audiograph/epic/`, carries the derived-file header and is under the Unreal Engine EULA only. All ported types live in `ages::ag::dsp` with our naming.

### DSP (`epic/dsp/`)

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `dsp_math.hpp` | `Source/Runtime/SignalProcessing/Public/DSP/Dsp.h`, `Private/Dsp.cpp` | Only the helpers in use; transcendental maths through `amath`; the two eases are POD structs. |
| `array_math.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/{FloatArrayMath,BufferVectorOperations}.h`, `Private/{FloatArrayMath,BufferVectorOperations}.cpp` | Only the functions in use, scalar, keeping the 5.9 four-lane order for ramps and sums; pointer + count. |
| `ring_buffer.hpp` | `Source/Runtime/SignalProcessing/Public/DSP/{Dsp,AlignedBuffer}.h` | `TCircularAudioBuffer<float>` over a `Rel<float>`; no atomics; fixed capacity. |
| `noise.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/Noise.h`, `Private/Noise.cpp` | `FRandomStream` replaced by xoshiro128**; the caller seeds. |
| `perlin_noise.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/PerlinNoise.h`, `Private/PerlinNoise.cpp`; `Source/Runtime/Core/Private/Math/UnrealMath.cpp` (`PerlinNoise1D` and its helpers) | Pointer + count. Based on Ken Perlin's improved noise (`Engine/Shaders/Private/Random3.tps`). |
| `sine_wave_table_osc.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/SineWaveTableOsc.h`, `Private/SineWaveTableOsc.cpp` | Constexpr table; no virtuals; the phase wrap loop is one remainder. |
| `midi_note_quantizer.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/MidiNoteQuantizer.h`, `Private/MidiNoteQuantizer.cpp` | Constexpr scale tables. |
| `volume_fader.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/VolumeFader.h`, `Private/VolumeFader.cpp` | POD with `init()`. |
| `delay.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/Delay.h`, `Private/Delay.cpp` | Buffer carved from op state for the whole length (no resize); reset fade fixed at 64 samples; NaN and out-of-range delays clamped. |
| `integer_delay.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/IntegerDelay.h`, `Private/IntegerDelay.cpp` | `FAlignedBlockBuffer` replaced by a ring with the same output and peek contents. |
| `multichannel_buffer.hpp` | `Source/Runtime/SignalProcessing/Public/DSP/MultichannelBuffer.h`, `Private/MultichannelBuffer.cpp` | A channel-pointer view; slice and shift only. |
| `linear_resampler.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/MultichannelLinearResampler.h`, `Private/MultichannelLinearResampler.cpp` | POD; work buffer carved at init; reads and bad ratios guarded. |
| `channel_map.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/ChannelMap.h`, `Private/ChannelMap.cpp`; `Source/Runtime/AudioMixerCore/Public/AudioDefines.h` (mono upmix constants) | No Vorbis-order maps; the 7.1 matrix is the Windows (WAVE order) one on every platform; writes a caller array. |
| `filter.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/Filter.h`, `Private/Filter.cpp` | No virtual functions or modulation matrix; up to 8 channels without allocation; own `sinh` helper; response plotting not ported. |
| `interpolated_one_pole.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/InterpolatedOnePole.h`, `Private/InterpolatedOnePole.cpp` | Scalar, one coefficient step per frame for any channel count; response plotting not ported. |
| `buffer_one_pole_lpf.hpp` | `Source/Runtime/SignalProcessing/Public/DSP/BufferOnePoleLPF.h`, `Private/BufferOnePoleLPF.cpp` | POD; pointer + count. |
| `long_delay_apf.hpp` | `Source/Runtime/SignalProcessing/Public/DSP/LongDelayAPF.h`, `Private/LongDelayAPF.cpp` | A per-sample ring instead of block buffers, same output. |
| `dynamic_delay_apf.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/{DynamicDelayAPF,LinearInterpFractionalDelay}.h`, `Private/{DynamicDelayAPF,LinearInterpFractionalDelay}.cpp` | Buffers carved from op state; the fractional delay is folded in as a sample history; minimum delay at least 2. |
| `late_reflections_fast.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/LateReflectionsFast.h`, `Private/LateReflectionsFast.cpp` | POD structs; all delay lines carved at init; same delays, taps and processing order. |
| `envelope_follower.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/EnvelopeFollower.h`, `Private/EnvelopeFollower.cpp` | POD structs, up to 8 channels; detector writes the output, then smoothing in place; scalar true peak; the FIR mean square is not ported. |
| `dynamics_processor.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/DynamicsProcessor.h`, `Private/DynamicsProcessor.cpp` | POD with up to 8 channels fixed at init; lookahead lines carved for 100 ms; block processing only. |
| `linkwitz_riley_band_splitter.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/LinkwitzRileyBandSplitter.h`, `Private/LinkwitzRileyBandSplitter.cpp`; `Source/Runtime/SignalProcessing/Public/DSP/VariablePoleFilter.h`, `Private/VariablePoleFilter.cpp` | Fixed arrays (5 bands, 4 biquads); planar band outputs; per-frame chain instead of work buffers. |
| `dynamic_state_variable_filter.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/DynamicStateVariableFilter.h`, `Private/DynamicStateVariableFilter.cpp` | POD, up to 8 channels; init computes the coefficient of the initial 1000 Hz and the slope of the initial ratio (5.9 leaves both until a value changes). |
| `bit_crusher.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/BitCrusher.h`, `Private/BitCrusher.cpp` | POD; init sets the reciprocal step too. |
| `wave_shaper.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/WaveShaper.h`, `Private/WaveShaper.cpp` | POD; arctangent through `amath::atan`; block processing only. |
| `flanger.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/Flanger.h`, `Private/Flanger.cpp`; `Source/Runtime/SignalProcessing/Public/DSP/Dsp.h` (`FSinOsc2DRotation`) | Delay line of 0.1 s instead of 5 s (delay never exceeds 40 ms); scalar LFO value through `amath::sin`. |
| `grain_envelope.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/GrainEnvelope.h` | Pointer + count; the upper lookup index stays in the table. |
| `tap_delay_pitch_shifter.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/TapDelayPitchShifter.h`, `Private/TapDelayPitchShifter.cpp` | POD over the ported delay; wrap and remainder written with `floorf`. |
| `grain_delay.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/GrainDelay.h`, `Private/GrainDelay.cpp` | Fixed grain pool of 100; no Reset (a reset rebuilds the state). |

### Effect ops (`epic/nodes/`)

Vertex names, descriptions, defaults and ranges come from the 5.9 node; op names are ours.

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `fx_filter_biquad.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/BasicFilters.cpp` (biquad operator and filter type enum) | Op functions over a POD state; reset rebuilds the state as construction does. |
| `fx_delay.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/DelayNode.cpp` | Time and audio-rate delay time as two ops from one template; buffer carved for Max Delay Time. |
| `fx_reverb_plate.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/PlateReverbNode.cpp` | Bypass flag starts false; reset rebuilds the state. |
| `fx_filter_simple.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/BasicFilters.cpp` (ladder, state variable, one-pole operators) | Op functions over a POD state; reset rebuilds the state. |
| `fx_filter_band_split.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/BandsplitterNode.cpp` | Mono and stereo, 2 to 4 bands, from one template. |
| `fx_dynamics.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/CompressorNode.cpp`, `LimiterNode.cpp`, `EnvelopeFollowerNode.cpp`, `DynamicFilterNode.cpp`; `.../Public/EnvelopeFollowerTypes.h` | Sidechain use comes from the bound inputs; the compressor applies Analog Mode (5.9 drops it). |
| `fx_delays.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/StereoDelayNode.cpp`, `DopplerPitchShiftNode.cpp` | Op functions over a POD state; delay lines carved at init. |
| `fx_delay_grain.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/GrainDelayNode.cpp` | At most 64 grains; per-node seeded random numbers. The 5.9 block segmentation and double pitch offset are kept. |
| `fx_reverb_diffuser.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/DiffuserNode.cpp` | All-pass lines carved for the depth set at construction. |
| `fx_modulation.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/FlangerNode.cpp`, `RingModNode.cpp` | Op functions; the ring modulator has no state. |
| `fx_distort.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/BitcrusherNode.cpp`, `WaveShaperNode.cpp` | A Type outside the enum is Sine. |
| `fx_subharmonizer.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/SubharmonizerNode.cpp` | Output filters use the clamped Subharmonic. The 5.9 way of retuning them after a change is kept. |
| `fx_spatial.cpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes/Private/MidSideNodes.cpp`, `StereoPannerNode.cpp`, `ITDPannerNode.cpp` | Head Width in metres; fixes for stale side gain, panning-law changes and the ITD panner's comparisons. The mirrored linear pan law is kept. |
| `ops_fx.cpp`, `fx_ops.hpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes` (node registration) | Constant op tables. |
| `fx_common.hpp` | `Plugins/Runtime/<audio-graph>/Source/StandardNodes` (shared operator plumbing) | Vertex table builders, slot accessors and the state template. |

Our own (MIT): `native/systems/audiograph/tests/test_dsp_b1.cpp`, `test_dsp_b2.cpp`, `test_dsp_b3.cpp`, `test_ops_fx_m1.cpp`, `test_ops_fx_m2.cpp`.

## Audio graph track A (runtime), 2026-12-10

All derived from Unreal Engine 5.9.0, release tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Under the Unreal Engine EULA, not the AGES licence. Paths in the first column are under `native/systems/audiograph/epic/graph/`.

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `graph_algo.{hpp,cpp}` | `Source/Runtime/SignalProcessing/Public/DSP/DirectedGraphAlgo.h`, `Private/DirectedGraphAlgo.cpp` (depth-first topological sort) | Iterative over edge arrays from the host allocator; ties by ascending index; a cycle is an error. Only the sort. |
| `variable_ops.{hpp,cpp}` | `Plugins/Runtime/<audio-graph>/Source/GraphCore/{Public/VariableNodes.h,Private/VariableNodes.cpp,Public/Variable.h}` | Set, get and delayed-get ops over typed slots for the ten value types; the execution plan aliases the variable's storage instead of passing data references. |
| `settings.{hpp,cpp}` | `Plugins/Runtime/<audio-graph>/Source/GraphCore/{Public/OperatorSettings.h,Private/OperatorSettings.cpp}` | Only the block size from sample rate and block rate, rounded to the alignment and clamped. |
| `render_loop.hpp` | `Plugins/Runtime/<audio-graph>/Source/Generator/Private/Generator.cpp` (`OnGenerateAudio`, `FillWithBuffer`) | Serve the previous block's rest, then whole blocks; finish defers to the block boundary; a fixed overflow block and read position instead of a growing array. |
| `fade.hpp` | `Plugins/Runtime/<audio-graph>/Source/GraphCore/Private/DynamicOperatorAudioFade.cpp` | Only the one-block fade-in, in place, for nodes new in a live update. |

Our own (MIT): the rest of `native/systems/audiograph/src/`, `tests/` (except `test_dsp_*` and `test_ops_*`) and `tools/`.

## Audio graph track C (generator, control and player ops), 2026-12-10

**This track read and ported Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Every file below is under `native/systems/audiograph/epic/nodes/`, carries the derived-file header and is under the Unreal Engine EULA only. In the table, `MSN/` is `Plugins/Runtime/<audio-graph>/Source/StandardNodes/`.

| Ported file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `gen_common.hpp`, `gen_ops.hpp`, `ops_gen.cpp` | `MSN/` (operator plumbing and node registration) | Slot accessors and constant op tables. |
| `gen_osc.cpp` | `MSN/Private/OscillatorNodes.cpp`, `Oscillators.h`; `Source/Runtime/SignalProcessing/Public/DSP/Dsp.h` (`FSinOsc2DRotation`); `Source/Runtime/Core/Public/Math/UnrealMathUtility.h` (`FastAsin`) | One POD state for the five oscillators; Type is a constructor input; the rotator's four lanes are scalar code over `amath`. |
| `gen_env.cpp` | `MSN/Private/ADSREnvelopeNode.cpp`, `ADEnvelopeNode.cpp` | POD state; the ADSR On Attack and On Release outputs copy their inputs. The 5.9 frame arithmetic is kept, including the ADSR decay overshoot after a trigger away from frame 0. A looping audio AD writes the loop frame. |
| `gen_math.cpp` | `MSN/Private/MathNodes.cpp` | One table entry per registered (operator, type) pair; int32 overflow and `INT32_MIN / -1` defined; `amath` power and log. |
| `gen_mix.cpp` | `MSN/Private/MixerNode.cpp` | Mono and stereo, 2 to 8 inputs; unconnected inputs are silent slots. |
| `gen_wave.cpp` | `Plugins/Runtime/<audio-graph>/Source/Engine/Private/WavePlayerNode.cpp`; `Source/Runtime/Engine/Classes/Sound/SoundWaveProxyPlayer.h`, `Private/SoundWaveProxyPlayer.cpp`; `Source/Runtime/SignalProcessing/Public/DSP/RuntimeResampler.h`, `Private/RuntimeResampler.cpp` (event frames) | The compressed-wave reader is a reader over a registered PCM buffer; resampling through the track B port of the multichannel linear resampler; a trigger on the last frame of a block renders that frame; the cue label is a name id. |
| `gen_trigger.cpp` | `MSN/Private/Trigger{Accumulator,Any,Coin,Compare,Control,Counter,Delay,Once,OnThreshold,OnValueChange,Pipe,Repeat,Route,Select,Sequence,Toggle}Node.cpp`, `DebugTriggerOnNanNode.cpp`; `MSN/Public/Trigger{Accumulator,Compare}Node.h` | One table entry per registered type and arity; POD state; 64 triggers per block and 512 pending pipe triggers; Trigger Chance draws from `ages::ag::Rng`. |
| `gen_oscillators.hpp` | `MSN/Private/Oscillators.h`; `Source/Runtime/Core/Public/Math/UnrealMathUtility.h` (`FastAsin`) | The generator templates as block functions shared by the oscillator and super oscillator ops. |
| `gen_synth.cpp` | `MSN/Private/SuperOscillatorNode.cpp`, `AdditiveSynthNode.cpp` | POD state with up to 16 voices and the track B limiter; voice entropy from `ages::ag::Rng`; sinusoid count limited to the harmonic array's capacity. |
| `gen_control.cpp` | `MSN/Private/CrossfadeNode.cpp`, `SwitchAndRampNode.cpp`, `InterpToNode.cpp`, `SampleAndHoldNode.cpp`, `ValueNode.cpp`; `MSN/Public/ValueNode.h` | Float and audio crossfades of 2 to 8 inputs; float, int32, bool and string values; POD state. |
| `gen_noise.cpp` | `MSN/Private/NoiseNode.cpp`, `LowFrequencyNoiseNode.cpp`, `PerlinNoiseNode.cpp` | Seeds go to `ages::ag::Rng` (per node when -1), so sequences differ from 5.9; the Perlin clock is a frame count in state. |
| `gen_range.cpp` | `MSN/Private/ClampNode.cpp`, `MinNode.cpp`, `MaxNode.cpp`, `AbsoluteValueNodes.cpp`, `MapRangeNode.cpp` | Stateless op functions; the audio Map Range stays always clamped, as 5.9. |
| `gen_convert.cpp` | `MSN/Private/ConversionNodes.cpp`, `DecibelsToLinearGain.cpp`, `LinearGainToDecibels.cpp`, `BPMToSecondsNode.cpp`, `FreqToMIDINode.cpp`, `MIDIToFreqNode.cpp`, `SemitoneToFreqMultiplierNode.cpp`, `FreqMultiplierToSemitoneNode.cpp`, `FilterQToBandwidthNode.cpp`, `LinearToLogFrequencyNode.cpp` | One-input converters compute every block. |
| `gen_music.cpp` | `MSN/Private/MidiNoteQuantizerNode.cpp`, `MidiScaleToArrayNode.cpp` | Uses the track B quantizer port; the sorted scale lives in op state. |
| `gen_array.cpp` | `Plugins/Runtime/<audio-graph>/Source/Frontend/` `Public/ArrayNodes.h`, `ArrayRandomNode.h`, `ArrayShuffleNode.h`, `Private/ArrayNodes.cpp`, `ArrayRandomNode.cpp`, `ArrayShuffleNode.cpp` | float, int32, bool, time and buffer arrays with fixed capacities; no state shared between nodes; `ages::ag::Rng`. |
| `gen_random.cpp` | `MSN/Public/RandomNode.h` | `FRandomStream` not ported: `ages::ag::Rng`, seeded per node, so sequences differ from 5.9. |

## AGES phys lead (rigid-body physics design and contracts), 2026-12-10

**This step read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched file by file through the GitHub API into a local copy, outside the repository. Branch `release` (5.8) was not used.

Read under `Engine/Source/Runtime/` for the design (`docs/systems/phys/DESIGN.md`):
- `Experimental/RigidPhysics/**`: all 73 files, for API shape only. No code was taken.
- `Experimental/ChaosCore/Public/**`, `Private/**`.
- `Experimental/ChaosSpatialPartitions/Public/**`, `Private/**`.
- The rigid subset of `Experimental/Chaos` (295 files):
  - `Public/Chaos/` and `Private/Chaos/` folders `Collision/`, `Evolution/`, `Island/`, `Joint/`, `Math/` and `Particle/`;
  - the shape, convex, mesh, height-field, GJK, EPA, SAT, mass-property, particle, evolution, material, filter and joint headers and sources named in DESIGN §2;
  - `TaskDispatcherEvolution.h`, `ParallelFor.h`, `ObjectState.h`, `ParticleUtilities.h`.
- `PhysicsCore`:
  - `Public/{PhysicalMaterials/PhysicalMaterial.h, Chaos/ChaosPhysicalMaterial.h, BodySetupEnums.h, BodySetupCore.h, BodyInstanceCore.h, PhysicsSettingsCore.h, PhysicsSettingsEnums.h, Chaos/ChaosConstraintSettings.h, SQVisitor.h, SceneQueryCommonParams.h, CollisionShape.h, PhysicsInterfaceTypesCore.h}`;
  - `Private/{PhysicalMaterial,ChaosPhysicalMaterial,ChaosConstraintSettings}.cpp`.

The only derived files from this step are the five internal contract headers below. Each carries the AGES derived-file header and Epic's notices, and is under the Unreal Engine EULA only.

| Ported file | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `native/systems/phys/epic/include/ages/phys/math.hpp` | `Experimental/ChaosCore/Public/Chaos/{Real,Vector,Rotation,Transform,AABB,Matrix}.h` | Scalar double `Vec3`, `Rotation3`, `RigidTransform3`, `AABB3` and `Matrix33`, keeping UE's conventions (quaternion product order, transform composition, safe-normal tolerances). No SIMD and no UE Core types. Function bodies are left for Track A. |
| `native/systems/phys/epic/include/ages/phys/geometry.hpp` | `Experimental/Chaos/Public/Chaos/{ImplicitObjectType,ImplicitObject,ImplicitObjectScaled,Sphere,Box,Capsule,Convex,TriangleMeshImplicitObject,HeightField,MassProperties,GeometryQueries}.h`, `Collision/{ContactPoint,ContactPointsMiscShapes}.h`, `Private/Chaos/CollisionOneShotManifolds*.h` | The implicit-object class tree becomes the tagged `GeomRef` (shape type codes kept), with scale on the reference. Queries and manifold generation are free functions. Contact points go to a caller-owned `ManifoldSink`. GJK warm-start data is a POD. |
| `native/systems/phys/epic/include/ages/phys/spatial.hpp` | `Experimental/ChaosSpatialPartitions/Public/ChaosSpatialPartitions/{ISpatialPartition,SpatialClassification,SpatialHandle,QueryData,Visitors}.h`, `Collections/DefaultSpatialPartitionCollection.h`, `Library/{DynamicAabbTree,StaticAabbTree}.h` | The virtual interface and collection become one concrete class over an opaque implementation. Visitors are function pointers. `collect_pairs` was added, with id-ordered output for the broadphase. |
| `native/systems/phys/epic/include/ages/phys/joint_settings.hpp` | `Experimental/Chaos/Public/Chaos/PBDJointConstraintTypes.h` | `FPBDJointSettings` and `FPBDJointSolverSettings` field for field, with 5.9 defaults and `Sanitize`. Enums are plain `int32` types. No `TVec2`/`FReal` templates. |
| `native/systems/phys/epic/include/ages/phys/solver.hpp` | `Experimental/Chaos/Public/Chaos/Evolution/{SolverBody,SolverBodyContainer,SolverConstraintContainer,IterationSettings}.h`, `Island/IslandManager.h` (`FPBDIslandConstraint`) | Solver body state is kept as in 5.9 (float solver reals). The virtual `FConstraintContainerSolver` becomes the `ConstraintContainerOps` function table, so collisions (Track B) and joints (Track C) plug in without virtuals. |

Everything else from this step is AGES's own code (MIT), not derived:
- `native/systems/phys/include/ages/ages_phys.h`. Its 5.9 default values (material, sleep, joint) are documented facts, and its layouts are our own.
- `native/systems/phys/src/units.hpp`.
- The header checks in `native/tests/headers/`.
- The docs.

The character query types in `ages_phys.h` copy the layout of our own `ages_move.h` (move API 1.0), not UE's.

Not read: `Runtime/Core/Public/Math/*`. They are pre-approved for Track A to read for semantics if needed.

## AGES phys Track A (collision layer), 2026-12-10

Unreal Engine 5.9.0, release tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy. Every ported file is under `native/systems/phys/epic/core/`, carries the derived-file header and Epic's notices, and is under the Unreal Engine EULA only. UE paths below are under `Engine/Source/Runtime/Experimental/` unless they start with `Core/`.

| Ported files (under `epic/core/`) | UE source | What changed |
|---|---|---|
| `math/math.cpp` | `ChaosCore/Public/Chaos/{Vector,Rotation,Transform,AABB,Raycasts}.h`, `ChaosCore/Private/{Rotation.cpp,Chaos/AABB.cpp}`; `Core/Public/Math/{Quat,TransformNonVectorized}.h` for semantics | Scalar double code with deterministic square root and trig. No SIMD, no UE core types. |
| `shapes/{geom.cpp,mass.hpp,mass.cpp}` | `Chaos/Public/Chaos/{ImplicitObject,Sphere,Box,Capsule,ImplicitObjectScaled,MassProperties}.h`, `Chaos/Private/Chaos/MassProperties.cpp` | Free functions over the tagged `GeomRef`. |
| `gjk/*` | `Chaos/Public/Chaos/{GJK,EPA,Simplex,GJKShape,Sphere,Capsule,Box,Convex,Triangle}.h` | One non-template `SupportShape`. The cast is conservative advancement on the core distance. EPA uses fixed storage. A flat Minkowski difference gets its own normal. |
| `queries/*` | `Chaos/Public/Chaos/{GeometryQueries,Convex,TriangleMeshImplicitObject,HeightField}.h`, `Chaos/Private/Chaos/GeometryQueries.cpp`, `ChaosCore/{Public/Chaos/Raycasts.h,Private/Chaos/Raycasts.cpp,Private/Chaos/CoreCapsule.cpp}` | One switch on the shape type. Meshes and height fields go through one triangle source. Sweeps keep the most-opposing-face rule on edges. |
| `contacts/{manifold.hpp,manifold.cpp}` | `Chaos/Private/Chaos/CollisionOneShotManifolds*.cpp`, `CollisionResolution.cpp` (pair dispatch), `Collision/{ContactPointsMiscShapes,CapsuleConvexContactPoint,SphereConvexContactPoint,GJKContactPointSwept}.cpp` | One face-clipping builder for box, convex, triangle and capsule pairs, writing to a `ManifoldSink`. |
| `contacts/{mesh_contacts.hpp,mesh_contacts.cpp}` | `Chaos/Private/Chaos/Collision/MeshContactGenerator.cpp`, `Chaos/Public/Chaos/Collision/{MeshContactGenerator,ContactTriangles}.h` | No edge or vertex hash maps: each triangle carries its neighbour normals and convex-edge bits. Duplicates are removed by position, then at most four points per normal direction. |
| `convex/*`, `cook/cook_convex.cpp` | `Chaos/Public/Chaos/{CollisionConvexMesh,Convex,ConvexStructureData,ConvexHalfEdgeStructureData}.h`, `Chaos/Private/Chaos/{CollisionConvexMesh,MassProperties}.cpp` | Quickhull over indexed triangles, furthest point first. A merged face is its triangles' boundary, so faces share edges (5.9 takes a 2D hull per face). Mass comes from the unmerged triangle hull, as in 5.9. The default margin is 0. |
| `cook/cook_mesh.cpp`, `mesh/*` | `Chaos/Public/Chaos/{TriangleMeshImplicitObject,TriangleMesh}.h`, `Chaos/Private/Chaos/{TriangleMeshImplicitObject,TriangleMesh}.cpp` | Median-split BVH and edge adjacency in a pointer-free blob. |
| `cook/cook_heightfield.cpp`, `heightfield/*` | `Chaos/Public/Chaos/HeightField.h`, `Chaos/Private/Chaos/HeightField.cpp` | 16-bit heights and a min/max quadtree. The host basis is stored as a grid-to-shape rotation, columns mirrored when that basis is left-handed in grid order. |
| `cook/{blob.hpp,cook.hpp,validate.cpp}` | `Chaos/Public/Chaos/{Convex,TriangleMeshImplicitObject,HeightField,MassProperties}.h` | Our blob layout (DESIGN 4.1) in place of UE serialisation. The validator checks every offset, count, index and the hash. |
| `spatial/spatial.cpp` | `ChaosSpatialPartitions/{Public/ChaosSpatialPartitions/ISpatialPartition.h,Collections/DefaultSpatialPartitionCollection.h,Library/DynamicAabbTree.h,Library/StaticAabbTree.h}` | One balanced AABB tree per category, no virtuals; `collect_pairs` is bounded and sorted by id without scratch. |

AGES's own code in this step (MIT): `native/systems/phys/common/{dmath64,sort}.hpp`, and the tests `native/systems/phys/tests/{core_*,fuzz_blobs}.cpp` and `core_common.hpp`.

## AGES phys Track B (solver and evolution), 2026-12-10

**This step read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy.

| Ported file | UE source (under `Engine/Source/Runtime/Experimental/Chaos/`) | What changed |
|---|---|---|
| `native/systems/phys/epic/solver/assets.cpp` | `Public/Chaos/{ImplicitObject,MassProperties}.h` | A bridge from the plugin glue to the collision layer's cook, blob and mass-property calls. |
| `native/systems/phys/epic/solver/evolution.{hpp,cpp}` | `Public/Chaos/PBDRigidsEvolutionGBF.h`, `Private/Chaos/PBDRigidsEvolutionGBF.cpp` (`AdvanceOneTimeStepImpl`) | The step order as free functions over the world's body columns. No task graph, resimulation, callbacks or object disable. |
| `native/systems/phys/epic/solver/integrate.cpp` | `Private/Chaos/PBDRigidsEvolutionGBF.cpp` (`Integrate`, `ApplyKinematicTargets`), `Private/Chaos/Utilities.cpp` (gyroscopic torque), `Public/Chaos/Rotation.h` (`CalculateAngularVelocity`) | Particle views become body columns. Gravity is one world vector. No bounds inflation from velocity (5.9 default 0). |
| `native/systems/phys/epic/solver/midphase.cpp` | `Private/Chaos/Collision/{SpatialAccelerationBroadPhase,CollisionDetector,ParticlePairMidPhase,PBDCollisionConstraint}.cpp`, `Public/Chaos/Collision/CollisionFilter*.h`, `PhysicalMaterials.h` | One flat pair list per step instead of per-particle midphase objects. At most 8 manifold points are kept, ordered in the host's right/forward/up frame so results don't depend on the axis convention. Margins, manifold restore, saved friction points and material combine are 5.9's. |
| `native/systems/phys/epic/solver/constraint.hpp`, `collision_state.{hpp,cpp}` | `Public/Chaos/Collision/{PBDCollisionConstraint,ManifoldPoint}.h`, `Private/Chaos/Collision/CollisionConstraintAllocator.cpp` | A pooled flat record per pair in key order; no allocator epochs, pruning or split impulse. Contact events come from a touching flag on the record. |
| `native/systems/phys/epic/solver/islands.cpp` | `Private/Chaos/Island/IslandManager.cpp` (island levels, `UpdateSleep`), `Private/Chaos/PBDRigidsEvolutionGBF.cpp` | Union-find over each substep's contacts and joints instead of the persistent island graph, so only sleep counters carry over. Every awake island is its own solver group. |
| `native/systems/phys/epic/solver/contact_solver.hpp` | `Public/Chaos/Collision/PBDCollisionSolver.h`, `Public/Chaos/Evolution/SolverBody.h` | Scalar solver only; hard contacts (no soft contacts, split impulse, 1D friction or averaged restitution, all off by default). |
| `native/systems/phys/epic/solver/solve.cpp` | `Private/Chaos/Collision/PBDCollisionContainerSolver.cpp`, `Private/Chaos/Evolution/SolverBodyContainer.cpp`, `Private/Chaos/MassConditioning.cpp` | Group solve over `ConstraintContainerOps`. The fallback tangent basis comes from the host's axes. Initial-overlap preservation is off; overlaps are pushed out at the world's maximum depenetration speed (0 = at once). |

## AGES phys Track C (joints, scene queries, character query, CCD), 2026-12-10

**This step read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy.

| Ported file | UE source (under `Engine/Source/Runtime/Experimental/Chaos/`) | What changed |
|---|---|---|
| `native/systems/phys/epic/joint/cached_solver.{hpp,cpp}` | `Public/Chaos/Joint/PBDJointCachedSolverGaussSeidel.h`, `Private/Chaos/Joint/PBDJointCachedSolverGaussSeidel.cpp` | Scalar only (the SIMD paths are removed), settings field names follow `joint_settings.hpp`, console variables are constants, deterministic trig. |
| `native/systems/phys/epic/joint/joint_utilities.{hpp,cpp}` | `Public/Chaos/PBDJointConstraintUtilities.h`, `Private/Chaos/PBDJointConstraintUtilities.cpp` | Free functions. The solver-settings override values are dropped. Only what the cached solver and the container use. |
| `native/systems/phys/epic/joint/joint_math.hpp` | `Public/Chaos/{PBDJointConstraintTypes.h,Joint/PBDJointCachedSolverGaussSeidel.h}` (constants, constraint solver body) | A small maths and solver-body layer in the shape the two ports above expect, over AGES's own maths and trig. |
| `native/systems/phys/epic/joint/joint_container.cpp` | `Private/Chaos/Joint/PBDJointContainerSolver.cpp`, `Private/Chaos/PBDJointConstraints.cpp` (solver settings constructor, `SetSolverResults`, `ApplyPlasticityLimits`) | One solver per island group behind `ConstraintContainerOps`. Cached solver only; the non-linear solver is not ported, so the linear-solver flag has no effect. A world or static parent is a local immovable body. The violation test measures joint-frame error, because the 5.9 cached solver reports none. Reported impulses are read before projection, which can otherwise flip their sign. |
| `native/systems/phys/epic/joint/joint_settings.cpp` | `Private/Chaos/PBDJointConstraints.cpp` (`FPBDJointSettings::Sanitize`) | Same rules. |
| `native/systems/phys/epic/ccd/ccd.{hpp,cpp}` | `Public/Chaos/CCDUtilities.h`, `Private/Chaos/CCDUtilities.cpp` (`ApplyCCD`, `ApplyIslandSweptConstraints2`, `UpdateParticleSweptConstraints`, `ProjectCCD`, `DeltaExceedsThreshold`) | Two free functions over the world, serial. The rewind runs before the midphase, so the normal narrowphase builds the manifolds at the rewound poses. One global time-of-impact order instead of islands. Only the default single iteration without CCD impulses. |

Read for query semantics only, no code taken: `PhysicsCore/Public/{SQVisitor.h,SceneQueryCommonParams.h,CollisionShape.h,PhysicsInterfaceTypesCore.h}`.

Contact transfer (`contact_transfer_scale`) is compiled out in 5.9.0 (`#if 0` in `PBDRigidsEvolutionGBF::TransferJointConstraintCollisions`), so it is stored but has no effect.

AGES's own code (MIT), not derived: `native/systems/phys/src/{query.hpp,query.cpp,char_query.cpp,joints_api.hpp,joints_api.cpp}` and the `query_*`, `char_query_*`, `joint_*` and `ccd_*` tests. The character-query behaviour follows our own move-system design.

## AGES phys Track D (Unity package `com.twest.ages.physics`), 2026-12-10

No C# was ported from Unreal Engine, so the package has no `EpicDerived/` folder. All C# in `Packages/com.twest.ages.physics/` (runtime, editor, tests, samples) and the generated `Runtime/Generated/AgesPhys.g.cs` is AGES's own code (MIT). It calls the native library only through `ages_phys.h`. The package ships `LICENSE-UnrealEngine-EULA.md` because it loads `ages_phys`, which contains derived code.

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API (Burst, Collections, Jobs, `TerrainData`, PhysX colliders, Editor UI Toolkit) | Unity licence | API usage only: components, the PhysX mirror and Convert tools, the Burst query batch, inspectors and windows. |

## Integration (phys merge onto main), 2026-12-10

No new sources. The merge of phys tracks A–D used only the design, the contracts and the tracks' own code.

## Geometry processing (`geom`): lead design, 2026-12-10

**The lead read Unreal Engine source** under the EULA, to map it for porting; **no code was ported or copied in this step**. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Files were fetched one by one by blob SHA through the GitHub REST API into a local copy.

The contract `native/systems/geom/include/ages/ages_geom.h` is our own code (MIT). Its option fields mirror the meaning and default values of UE settings (for example `FMeshBoolean`, `FMeshPlaneCut`, `FRemesher`, the simplifier and xatlas chart options), but no names, layouts or code were copied. There is no derived header.

| What was read | UE path (under `Engine/`) | Why |
|---|---|---|
| GeometryCore module (headers and sources in the include closure) | `Source/Runtime/GeometryCore/{Public,Private}/…`, `GeometryCore.Build.cs` | Port map, closures, threading and determinism audit, facing convention (`VectorUtil::Normal`, `TriSolidAngle`) |
| DynamicMesh plugin module (closure) | `Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/{Public,Private}/…`, `DynamicMesh.Build.cs` | Same; simplifier, remesher, plane cut, hole fillers, UV editor, solvers |
| GeometryAlgorithms plugin module (closure) | `Plugins/Runtime/GeometryProcessing/Source/GeometryAlgorithms/{Public,Private}/…`, `GeometryAlgorithms.Build.cs` | CDT (and its Clipper2 path, which is cut), MikkT and xatlas wrappers |
| Third-party notices | `Source/Runtime/GeometryCore/{Predicates,GTEngine,geometry3Sharp,geometry3cpp}.tps`; `Plugins/Runtime/GeometryProcessing/{GTEngine,WildMagic,fTetWild,geometry3Sharp,geometry3cpp}.tps`; `…/GeometryAlgorithms/Private/ThirdParty/{fTetWild/fTetWild,clipper/Clipper2,xatlas/Xatlas}.tps` | Licences of embedded code (DESIGN §11.2) |

About 340 files were fetched in all. The planned port list (`port-files.tsv`, in working notes that are not published) has 266 files (track A 141, B 65, C 60, of which xatlas's 3 are vendored from upstream instead), with line counts. `GeometryScripting` was not read.

Third party planned by the design (each track records the exact version it vendors):

| Library | Upstream | Licence | Use |
|---|---|---|---|
| Eigen 3.4.0 | https://gitlab.com/libeigen/eigen (tag `3.4.0`) | MPL-2.0 (allowed unmodified, in `third_party/`, with a NOTICE entry); built with `EIGEN_MPL2_ONLY` | Track C solvers |
| xatlas | https://github.com/jpcy/xatlas (commit pinned by Track C) | MIT | Track C unwrap and pack (UE's copy is not used) |
| MikkTSpace | https://github.com/mmikk/MikkTSpace (commit pinned by Track C) | zlib-style | Track C tangents |
| Shewchuk's robust predicates | Ported as UE's lightly adapted copy (`Source/Runtime/GeometryCore/Private/CompGeom/ThirdParty/Predicates.{cpp,inl}`) | Public domain, plus Epic's changes under the EULA | Track A, in `epic/` with both notices |
| geometry3cpp / geometry3Sharp (R. Schmidt) | Origin of much of GeometryCore per the `.tps` files | Boost | Not vendored; we port Epic's 5.9 code |
| Clipper2, fTetWild, GTEngine, WildMagic | — | Boost / MPL-2.0 / Boost / Boost | Not used in 1.0 |

Track sections (geom A, B, C, D) follow below as the tracks port files.

### geom Track A: core, 2026-12-10

**This track read and ported Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. The 143 ported files are under `native/systems/geom/epic/`; each carries the AGES derived-file header, which names its UE path, and is under the Unreal Engine EULA only.

Changes made to every file: the header, and the namespace `UE::Geometry` → `ages::geom`. Changes in the code are marked `// AGES:` where they are made; deleted blocks are listed here.

Paths below are relative to `native/systems/geom/epic/`.

| Ported file | What changed |
|---|---|
| `DynamicMesh/Private/MeshConstraintsUtil.cpp` | Removed everything that needs `GroupTopology`: the include, its helper, the `FMeshBoundaryTopology` code and `SetBoundaryConstraintsWithProjection`. |
| `DynamicMesh/Public/MeshConstraintsUtil.h` | `SetBoundaryConstraintsWithProjection` removed (needs `GroupTopology`). |
| `DynamicMesh/Private/MeshRefinerBase.cpp`, `DynamicMesh/Public/MeshRefinerBase.h` | Change tracker (undo) removed: include, member, `SetMeshChangeTracker`, and the save-before-modify bodies, which stay as empty subclass hooks. |
| `DynamicMesh/Private/QueueRemesher.cpp` | `<iostream>` include removed; `std::less` → `TLess`. |
| `GeometryCore/Private/CompGeom/ThirdParty/Predicates.cpp`, `GeometryCore/Private/CompGeom/ThirdParty/Predicates.inl`, `GeometryCore/Private/CompGeom/ThirdParty/ShewchukPredicatesInterface.h` | Epic copyright line added (UE ships these without a notice). Shewchuk's predicates are public domain; Epic's changes are under the EULA. |
| `GeometryCore/Private/DynamicMesh/DynamicMesh3.cpp` | `FAutoConsoleCommand` blocks compiled out. |
| `GeometryCore/Private/DynamicMesh/DynamicMeshAttributeSet.cpp` | Skin weights, bones, morph targets and sculpt layers compiled out (`AGES_GEOM_SKIN`, never defined); FArchive serialisation removed; serialisation-only includes cut; `CheckValidity` loops over all normal layers instead of calling `PrimaryNormals()->` on a mesh without normals (a null call). |
| `GeometryCore/Private/DynamicMesh/DynamicMeshOverlay.cpp` | FArchive serialisation removed; `SplitBowties` sorts the vertices found in parallel, so new element ids do not depend on timing. |
| `GeometryCore/Private/DynamicMesh/DynamicBoneAttribute.cpp`, `GeometryCore/Public/DynamicMesh/DynamicBoneAttribute.h` | Skin weights, bones, morph targets and sculpt layers compiled out (`AGES_GEOM_SKIN`, never defined); FArchive serialisation removed. |
| `GeometryCore/Private/DynamicMesh/DynamicMeshSculptLayers.cpp`, `GeometryCore/Public/DynamicMesh/DynamicMeshSculptLayers.h`, `GeometryCore/Private/DynamicMesh/MeshTransforms.cpp`, `GeometryCore/Private/DynamicMeshEditor.cpp` | Skin weights, bones, morph targets and sculpt layers compiled out (`AGES_GEOM_SKIN`, never defined). |
| `GeometryCore/Public/DynamicMesh/DynamicVertexSkinWeightsAttribute.h` | Skin weights, bones, morph targets and sculpt layers compiled out (`AGES_GEOM_SKIN`, never defined); FArchive serialisation removed; `BoneWeights.h` include cut. |
| `GeometryCore/Private/DynamicMesh/MeshNormals.cpp` | Atomic float add uses a compare-exchange loop (C++17); the overlay normal accumulation is forced serial for determinism. |
| `GeometryCore/Private/IndexUtil.cpp` | Tables made `constexpr` (no static initialisers). |
| `GeometryCore/Private/Util/ProgressCancel.cpp`, `GeometryCore/Public/Util/ProgressCancel.h` | Optional `ProgressOut` host word and `PublishProgress` (relaxed atomic stores, never decreasing). |
| `GeometryCore/Private/Util/SmallListSet.cpp` | FArchive serialisation removed; custom-version include cut. |
| `GeometryCore/Public/Async/ParallelTransformReduce.h` | `TIndexedContainerIterator` overloads compiled out. |
| `GeometryCore/Public/CompGeom/ExactPredicates.h` | Forward declarations of unused `UE::Math` vector templates removed; namespace fix. |
| `GeometryCore/Public/Curve/CurveUtil.h` | `typename` added for GCC/Clang. |
| `GeometryCore/Public/DynamicMesh/DynamicAttribute.h` | FArchive serialisation removed; serialisation-only include cut. |
| `GeometryCore/Public/DynamicMesh/DynamicMesh3.h` | `friend struct StateAccess` for state save/load (`src/state.cpp`); FArchive serialisation removed (with its bulk-serialise trait). |
| `GeometryCore/Public/DynamicMesh/DynamicMeshAttributeSet.h` | `friend struct StateAccess` for state save/load (`src/state.cpp`); skin weights, bones, morph targets and sculpt layers compiled out (`AGES_GEOM_SKIN`, never defined); FArchive serialisation removed. |
| `GeometryCore/Public/DynamicMesh/DynamicMeshOverlay.h`, `GeometryCore/Public/DynamicMesh/DynamicMeshTriangleAttribute.h`, `GeometryCore/Public/Util/RefCountVector.h`, `GeometryCore/Public/Util/SmallListSet.h` | `friend struct StateAccess` for state save/load (`src/state.cpp`); FArchive serialisation removed. |
| `GeometryCore/Public/DynamicMesh/DynamicVertexAttribute.h` | FArchive serialisation removed. |
| `GeometryCore/Public/IndexTypes.h` | FArchive serialisation removed. |
| `GeometryCore/Public/IntVectorTypes.h`, `GeometryCore/Public/VectorTypes.h` | `<sstream>`, the stream operators and `FArchive` serialisation compiled out. |
| `GeometryCore/Public/Polyline.h` | `Geometry::DistanceSquared` → `ages::geom::DistanceSquared`. |
| `GeometryCore/Public/Util/DynamicVector.h` | FArchive serialisation removed; `Resize` value-initialises grown elements, so uninitialised memory cannot reach state blobs. |
| `GeometryCore/Public/Util/GridIndexing3.h` | `ToGrid` clamps the case where a tiny negative coordinate rounds up to the wrap distance (undefined cast). |

The other 103 files have no change beyond the header and namespace:

- `DynamicMesh/Private/`: `MeshWeights.cpp`, `Remesher.cpp`
- `DynamicMesh/Private/Polygroups/`: `PolygroupSet.cpp`, `PolygroupUtil.cpp`
- `DynamicMesh/Public/`: `MeshConstraints.h`, `MeshWeights.h`, `QueueRemesher.h`, `Remesher.h`
- `DynamicMesh/Public/Polygroups/`: `PolygroupSet.h`, `PolygroupUtil.h`
- `GeometryCore/Private/`: `EdgeLoop.cpp`, `EdgeSpan.cpp`, `MathUtil.cpp`, `MeshBoundaryLoops.cpp`, `MeshRegionBoundaryLoops.cpp`, `OrientedBoxTypes.cpp`
- `GeometryCore/Private/CompGeom/`: `ExactPredicates.cpp`, `PolygonTriangulation.cpp`
- `GeometryCore/Private/DynamicMesh/`: `DynamicMesh3_Edits.cpp`, `DynamicMesh3_Queries.cpp`, `MeshIndexMappings.cpp`, `MeshIndexUtil.cpp`
- `GeometryCore/Private/Generators/`: `DiscMeshGenerator.cpp`, `RectangleMeshGenerator.cpp`, `SweepGenerator.cpp`
- `GeometryCore/Private/Selections/`: `MeshConnectedComponents.cpp`, `MeshEdgeSelection.cpp`, `MeshFaceSelection.cpp`, `MeshVertexSelection.cpp`
- `GeometryCore/Public/`: `BoxTypes.h`, `DynamicMeshEditor.h`, `DynamicSubmesh3.h`, `EdgeLoop.h`, `EdgeSpan.h`, `FrameTypes.h`, `GeometryBase.h`, `GeometryTypes.h`, `IntBoxTypes.h`, `LineTypes.h`, `MathUtil.h`, `MatrixTypes.h`, `MeshAdapter.h`, `MeshBoundaryLoops.h`, `MeshQueries.h`, `MeshRegionBoundaryLoops.h`, `OrientedBoxTypes.h`, `PlaneTypes.h`, `Polygon2.h`, `Polyline3.h`, `Quaternion.h`, `SegmentTypes.h`, `TransformTypes.h`, `TriangleTypes.h`, `VectorUtil.h`, `VertexConnectedComponents.h`
- `GeometryCore/Public/CompGeom/`: `PolygonTriangulation.h`
- `GeometryCore/Public/Curve/`: `DynamicGraph.h`
- `GeometryCore/Public/Distance/`: `DistLine3Segment3.h`, `DistLine3Triangle3.h`, `DistPoint3Triangle3.h`, `DistSegment3Triangle3.h`, `DistTriangle3Triangle3.h`
- `GeometryCore/Public/DynamicMesh/`: `DynamicMeshAABBTree3.h`, `InfoTypes.h`, `MeshIndexMappings.h`, `MeshIndexUtil.h`, `MeshNormals.h`, `MeshTransforms.h`
- `GeometryCore/Public/Generators/`: `BoxSphereGenerator.h`, `CapsuleGenerator.h`, `DiscMeshGenerator.h`, `GridBoxMeshGenerator.h`, `MeshShapeGenerator.h`, `MinimalBoxMeshGenerator.h`, `RectangleMeshGenerator.h`, `SphereGenerator.h`, `SweepGenerator.h`
- `GeometryCore/Public/Intersection/`: `IntersectionUtil.h`, `Intersector1.h`, `IntrLine2Line2.h`, `IntrLine2Triangle2.h`, `IntrRay3AxisAlignedBox3.h`, `IntrRay3Triangle3.h`, `IntrSegment2Segment2.h`, `IntrSegment2Triangle2.h`, `IntrTriangle2Triangle2.h`, `IntrTriangle3Triangle3.h`
- `GeometryCore/Public/Selections/`: `MeshConnectedComponents.h`, `MeshEdgeSelection.h`, `MeshFaceSelection.h`, `MeshVertexSelection.h`
- `GeometryCore/Public/Spatial/`: `FastWinding.h`, `MeshAABBTree3.h`, `PointHashGrid3.h`, `SpatialInterfaces.h`
- `GeometryCore/Public/Util/`: `BufferUtil.h`, `CompactMaps.h`, `IndexPriorityQueue.h`, `IndexUtil.h`, `IteratorUtil.h`, `MeshCaches.h`, `SizedDisjointSet.h`, `SparseIndexCollectionTypes.h`

Behaviour that differs from UE without an edit to these files:

- They compile against `native/portcore` (AGES's own, MIT; no code from UE's `Core` module is copied into it) instead of UE's `Core`: containers relocate elements bytewise, `FMemStack` marks do nothing, allocation failure traps, and each `ParallelFor` call site is replaced by a serial loop or a host `parallel_for` with ordered merge.
- The build includes them as system headers and silences some warnings per file (`systems/geom/CMakeLists.txt`).
- Self-intersection checks use our own coplanar triangle-pair test in `src/spatial.cpp`, because the ported pair test reports false positives on coplanar triangles.
- The "any hit" ray query returns the nearest hit (`src/spatial.cpp`).

No third-party library is vendored by this track.

### geom Track B: solids and voxels, 2026-12-10

**This track read and ported Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. The 85 ported files (65 for the first pass, 20 for the smooth hole fill) are under `native/systems/geom/epic/`; each carries the AGES derived-file header, which names its UE path, and is under the Unreal Engine EULA only.

Changes made to every file: the header, and the namespace `UE::Geometry` → `ages::geom`. Changes in the code are marked `// AGES:` (or `// AGES-UNITS:`) where they are made; deleted blocks are listed here.

Paths below are relative to `native/systems/geom/epic/`.

| Ported file | What changed |
|---|---|
| `GeometryAlgorithms/Private/ConstrainedDelaunay2.cpp`, `GeometryAlgorithms/Public/ConstrainedDelaunay2.h` | `AddWithIntersectionResolution` and the `Curve/PolygonIntersectionUtils.h` include removed (the only path to Clipper2). |
| `DynamicMesh/Private/Polygroups/GroupSetAdapter.cpp` | Layer names are built with `FName(base, number)` (portcore's `FName` has no `SetNumber`). |
| `DynamicMesh/Private/Operations/RepairOrientation.cpp` | The in/out-facing areas were summed under a lock in thread-timing order; each triangle now records its vote and the votes are summed in order. |
| `GeometryCore/Private/CompGeom/ConvexHull3.cpp` | `TSparseSet` → `TSet`. |
| `GeometryCore/Private/DynamicMesh/Operations/MergeCoincidentMeshEdges.cpp` | Frees the equivalence sets of skipped edges (UE leaks them). |
| `GeometryCore/Private/Operations/MeshBoolean.cpp`, `GeometryCore/Private/Operations/MeshSelfUnion.cpp` | GCC-only `-Warray-bounds` pragma (false positive). |
| `GeometryCore/Public/Generators/MarchingCubes.h` | `bParallelCompute` defaults to false: the parallel paths number vertices in thread-timing order. |
| `GeometryCore/Public/Implicit/Morphology.h` | The implicit field and iso value are measured in grid cells, so marching cubes' absolute root-finding tolerances do not depend on the mesh's scale; the SDF passes receive `CancelF`. |
| `GeometryCore/Public/Implicit/SparseNarrowBandMeshSDF.h` | Block locks removed: blocks are allocated serially, the flood fill collects the cells that leave each block and writes them on one thread, and the scattered triangle lists are sorted. New `ExplicitOrigin`, `ExplicitDims` and `MinFarValue` sample a caller-defined grid. The raster loops poll `CancelF`. Float-to-int conversions are clamped for geometry far outside the grid. Bit-array combine operations replaced by a visited test. |
| `GeometryCore/Public/Implicit/SweepingMeshSDF.h` | One vector widening made explicit. |
| `GeometryCore/Public/Spatial/BlockedDenseGrid3.h` | Bit-array OR replaced by a loop. |
| `DynamicMesh/Public/Operations/SmoothHoleFiller.h`, `DynamicMesh/Private/Operations/SmoothHoleFiller.cpp` | The smoothing solve runs on a centred copy scaled so that the target edge length is 0.5 (UE's result depends on the size of the model). A solve that fails or moves a vertex further than the region's size leaves the region unsmoothed. The target edge length has a floor that bounds the triangle count, remeshing stops at that bound, and a loop with no length keeps the simple fill. New `Progress` (cancel) and `bAutoFillPrimaryColors`. Unused `OffsetMeshRegion` and change-tracker includes removed. |
| `DynamicMesh/Public/SubRegionRemesher.h` | `SaveActiveROI` and the change tracker include removed. |
| `DynamicMesh/Private/Operations/IntrinsicTriangulationMesh.cpp` | `TQueue` → `TArray` with a read position; the Delaunay flip count is bounded. |
| `DynamicMesh/Private/Solvers/Internal/ConstrainedMeshSmoothers.h`, `ConstrainedMeshDeformationSolver.cpp`, `ConstrainedMeshDeformationSolver.h` | `LU` → `LDLT` (the systems are symmetric); unused typedefs removed; a missing `override` added. |
| `DynamicMesh/Private/Solvers/Internal/ConstrainedPoissonSolver.h`, `LaplacianOperators.cpp` | `std::vector` → `TArray`; the dummy time logger takes no log device. |
| `GeometryCore/Public/Util/UniqueIndexSet.h` | `begin`/`end` return `auto` (portcore's `TArray` has no `RangedForConstIteratorType`). |

The other 52 files have no change beyond the header and namespace:

- `DynamicMesh/Private/`: `FaceGroupUtil.cpp`
- `DynamicMesh/Private/Operations/`: `MeshPlaneCut.cpp`, `MinimalHoleFiller.cpp`, `PlanarHoleFiller.cpp`, `SimpleHoleFiller.cpp`
- `DynamicMesh/Public/`: `FaceGroupUtil.h`
- `DynamicMesh/Public/Operations/`: `HoleFillUtil.h`, `HoleFiller.h`, `MeshPlaneCut.h`, `MeshRegionOperator.h`, `MinimalHoleFiller.h`, `PlanarHoleFiller.h`, `RepairOrientation.h`, `SimpleHoleFiller.h`
- `DynamicMesh/Public/Polygroups/`: `GroupSetAdapter.h`
- `GeometryCore/Private/CompGeom/`: `Delaunay2.cpp`
- `GeometryCore/Private/DynamicMesh/`: `MeshAdapterUtil.cpp`
- `GeometryCore/Private/DynamicMesh/Operations/`: `SplitAttributeWelder.cpp`
- `GeometryCore/Private/Generators/`: `MarchingCubes.cpp`
- `GeometryCore/Private/Implicit/`: `SDFCalculationUtils.cpp`
- `GeometryCore/Private/Operations/`: `EmbedSurfacePath.cpp`, `LocalPlanarSimplify.cpp`, `MeshMeshCut.cpp`
- `GeometryCore/Private/Spatial/`: `SparseDynamicOctree3.cpp`, `ZOrderCurvePoints.cpp`
- `GeometryCore/Public/CompGeom/`: `ConvexHull3.h`, `Delaunay2.h`
- `GeometryCore/Public/Curve/`: `DynamicGraph2.h`, `GeneralPolygon2.h`, `PlanarComplex.h`
- `GeometryCore/Public/DynamicMesh/`: `DynamicPointSet3.h`, `MeshAdapterUtil.h`
- `GeometryCore/Public/DynamicMesh/Operations/`: `MergeCoincidentMeshEdges.h`, `SplitAttributeWelder.h`
- `GeometryCore/Public/`: `HalfspaceTypes.h`, `PointSetAdapter.h`
- `GeometryCore/Public/Implicit/`: `CachingMeshSDF.h`, `GridInterpolant.h`, `ImplicitFunctions.h`, `SDFCalculationUtils.h`, `Solidify.h`
- `GeometryCore/Public/Operations/`: `EmbedSurfacePath.h`, `LocalPlanarSimplify.h`, `MeshBoolean.h`, `MeshMeshCut.h`, `MeshSelfUnion.h`
- `GeometryCore/Public/Spatial/`: `BlockedLayout3.h`, `DenseGrid3.h`, `MeshWindingNumberGrid.h`, `SparseDynamicOctree3.h`, `SparseGrid3.h`, `ZOrderCurvePoints.h`

Behaviour that differs from UE without an edit to these files (`src/ops_solid.cpp`, `src/ops_voxel.cpp`, our code):

- After a union, difference or intersection of closed inputs, short gaps left along the cut are filled with the minimal-area hole filler (the job of the "fill holes" option in UE's editor tool).
- "0 = default" cell sizes and extents follow the mesh's size; derived grids are clamped with a warning or refused.

The smooth fill also ported these with the header and namespace only: `DynamicMesh/Private/Operations/{IntrinsicCorrespondenceUtils,MeshGeodesicSurfaceTracer}.cpp`, `DynamicMesh/Private/Solvers/ConstrainedMeshSmoother.cpp`, `DynamicMesh/Private/Solvers/Internal/{ConstrainedMeshSmoothers.cpp,LaplacianOperators.h}`, `DynamicMesh/Public/Operations/{IntrinsicCorrespondenceUtils,IntrinsicTriangulationMesh,MeshGeodesicSurfaceTracer}.h`, `DynamicMesh/Public/Solvers/ConstrainedMeshSmoother.h`, `GeometryCore/Private/Util/UniqueIndexSet.cpp`. It restored the intrinsic Delaunay (IDT) Laplacian that Track C had removed from `LaplacianMatrixAssembly.h`, `MeshLaplacian.h` and `MeshLaplacian.cpp`.

No third-party library is vendored by this track.

## Geometry processing: Track C (surface ops)

### Vendored third party (unmodified, `native/third_party/`)

| Library | Upstream version | Licence | Use |
|---|---|---|---|
| Eigen | https://gitlab.com/libeigen/eigen tag `3.4.0`, commit `3147391d946bb4b6c68edd901f2add6ac1f31f8c` (`Eigen/` only) | MPL-2.0 (some files BSD, Apache-2.0, MINPACK); built with `EIGEN_MPL2_ONLY` | Attribute-quadric 3x3 LDLT, UV solvers |
| xatlas | https://github.com/jpcy/xatlas commit `f700c7790aaa030e794b52ba7791a05c085faf0c` | MIT | Atlas unwrap and packing |
| MikkTSpace | https://github.com/mmikk/MikkTSpace commit `3e895b49d05ea07e4c2133156cfa94369e19e409` | zlib-style | Tangents |

**xatlas against Unreal Engine's copy** (`Engine/Plugins/Runtime/GeometryProcessing/Source/GeometryAlgorithms/Private/ThirdParty/xatlas`, 5.9.0, read but not used): `xatlas.h` is identical. `xatlas.cpp` differs only in warning pragmas and the include path, `XA_MULTITHREADED 0` (we pass the same macro), renamed `ignore`/`bIgnore` locals and two unused variables. No behaviour difference to carry over.

**Sanitizer builds** (`AGES_SANITIZE`): three UBSan checks are off for vendored sources only, set in their `ages.cmake`, with the sources unchanged: `shift` and `float-cast-overflow` for `mikktspace.c` (a 32-bit shift by 32 in the tangent sort; NaN to int on coincident points, then clamped), `function` for `xatlas.cpp` under clang (OpenNL destructor call).

**Eigen link spike** (`native/tests/eigen_spike/`): links like a system library (`-nostdlib++ -z defs`, portcore stubs); NEEDED is libc and libm; no `std::` or `__cxa_` symbols beyond the weak `__cxa_finalize`. `SparseLU` and `SparseQR` do not link (they use `std::string`), so they are not used.

### Ported files, Track C

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, under the EULA. Every file has the AGES derived-file header naming its UE path and the namespace `UE::Geometry` → `ages::geom`; code changes are marked `// AGES:`. Paths are relative to `native/systems/geom/epic/`.

| Ported file | What changed |
|---|---|
| `GeometryCore/Public/QuadricError.h` | Header and namespace only. |
| `GeometryCore/Public/DynamicMesh/MeshTangents.h`, `GeometryCore/Private/DynamicMesh/MeshTangents.cpp` | Degenerate triangle lists sorted (deterministic in parallel); `CopyToOverlays` can share elements only between identical values; a triangle with an unset normal uses its face normal; per-triangle scratch arrays zeroed. |
| `DynamicMesh/Public/MeshSimplification.h`, `DynamicMesh/Private/MeshSimplification.cpp` | `typename` added; `MAX_FLT` → `MAX_flt`; `ON_SCOPE_EXIT` replaced by a local scope object; a removed triangle is read through `GetTrianglesBuffer()` (`GetTriangle()` asserts on it in debug builds). |
| `DynamicMesh/Public/MeshSimplificationQuadrics.h` | `typename` added. |
| `DynamicMesh/Private/MeshSimplificationQuadrics.cpp` | Header and namespace only. |
| `DynamicMesh/Public/ProjectionTargets.h`, `DynamicMesh/Private/ProjectionTargets.cpp` | Header and namespace only. Not listed in `port-files.tsv`: simplify and remesh need `FMeshProjectionTarget` to reproject onto the input. |
| `GeometryAlgorithms/Public/DynamicMeshMikkTWrapper.h`, `GeometryAlgorithms/Private/DynamicMeshMikkTWrapper.cpp` | Calls upstream MikkTSpace; a failed run is reported; the `m_bIgnoreDegenerates` field of UE's copy is not set (upstream has none and behaves as false). |
| `DynamicMesh/Private/Solvers/Internal/MatrixBase.h`, `MatrixSolver.h`, `MatrixSolver.cpp` | Solver types: `SparseLU` and `SparseQR` removed (they cannot link here); the direct solver is `SimplicialLDLT`; BiCGSTAB and PCG unchanged. The debug name function removed. |
| `DynamicMesh/Private/Solvers/Internal/MeshUVSolver.cpp` | Least-squares conformal: pinned vertices eliminated (rows and columns) so the system is symmetric and solved by `SimplicialLDLT`; no QR fallback. `std::vector` → `TArray`. Spectral conformal uses `SimplicialLDLT` through the power method. |
| `DynamicMesh/Private/Solvers/Internal/PowerMethodSolver.cpp` | `SimplicialLDLT` only; the default random seed instead of a new one. |
| `DynamicMesh/Private/Solvers/Internal/SparseMatrix.h`, `SparseMatrix.cpp` | `std::vector` → `TArray`. |
| `DynamicMesh/Private/Solvers/Internal/DenseMatrix.cpp` | Template instantiations spelled for portcore's `TArray`. |
| `DynamicMesh/Public/Solvers/LaplacianMatrixAssembly.h`, `MeshLaplacian.h`, `Private/Solvers/MeshLaplacian.cpp` | One task batch. (The intrinsic Delaunay variants, first removed, were restored by Track B for the smooth hole fill.) |
| `DynamicMesh/Public/Solvers/PrecomputedMeshWeightData.h` | One task batch. |
| `DynamicMesh/Private/Parameterization/DynamicMeshUVEditor.cpp` | `ON_SCOPE_EXIT` replaced by a local scope object. |
| `DynamicMesh/Private/Polygroups/PolygroupsGenerator.cpp` | `ParallelForWithExistingTaskContext` → `ParallelFor` with one context per component; a zero-area mesh gets one seed per component (it divided 0 by 0). |
| `GeometryCore/Private/Parameterization/UVPacking.cpp`, `UVSpaceAllocator.h`, `UVSpaceAllocator.cpp` | MD5 of a chart raster replaced by two FNV-1a hashes (a lookup hint only); no speculative parallel search; the debug `ToString` removed; `FPlatformMemory` → `FMemory`. |
| `GeometryCore/Private/CompGeom/ConvexHull2.cpp` | `Algo::Unique` written out. |
| `GeometryCore/Public/Sampling/SphericalFibonacci.h` | Defines the golden ratio constant portcore lacks. |
| `GeometryAlgorithms/Public/XAtlasWrapper.h`, `GeometryAlgorithms/Private/XAtlasWrapper.cpp` | Uses upstream xatlas with allocation and printing routed to the host; `ComputeAtlas` replaces `ComputeUVs` (texel output, input UVs, cancel, a single atlas page, errors returned instead of asserts). |
| `DynamicMesh/Private/Parameterization/{MeshRegionGraph,MeshUVPacking,PatchBasedMeshUVGenerator}.cpp`, `DynamicMesh/Private/Solvers/{MeshParameterizationSolvers,PrecomputedMeshWeightData}.cpp`, `GeometryCore/Private/Clustering/FaceNormalClustering.cpp`, and these headers: `DynamicMesh/Private/Solvers/Internal/{DenseMatrix,MeshUVSolver,PowerMethodSolver}.h`, `DynamicMesh/Public/Parameterization/{DynamicMeshUVEditor,MeshRegionGraph,MeshUVPacking,PatchBasedMeshUVGenerator}.h`, `DynamicMesh/Public/Polygroups/PolygroupsGenerator.h`, `DynamicMesh/Public/Solvers/{ConstrainedMeshSolver,MeshLinearization,MeshParameterizationSolvers}.h`, `GeometryCore/Public/Clustering/FaceNormalClustering.h`, `GeometryCore/Public/CompGeom/ConvexHull2.h`, `GeometryCore/Public/Curve/DynamicGraph3.h`, `GeometryCore/Public/Parameterization/{IncrementalMeshDijkstra,MeshDijkstra,MeshLocalParam,UVPacking}.h`, `GeometryCore/Public/Sampling/NormalHistogram.h`, `GeometryCore/Public/Solvers/MatrixInterfaces.h`, `GeometryCore/Public/Util/ElementLinearization.h` | Header and namespace only. |

## VSM port lead (design and contracts), 2026-12-10

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (`Engine/Build/Build.version` checked: 5.9.0). Fetched through the GitHub REST API into a local copy (outside the repo). Branch `release` (5.8.4) was not used.

**Read** (for the design in `docs/systems/vsm/DESIGN.md`):
- `Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/`: `VirtualShadowMapArray.cpp/.h`, `VirtualShadowMapCacheManager.cpp/.h`, `VirtualShadowMapClipmap.cpp/.h`, `VirtualShadowMapProjection.cpp/.h`, `VirtualShadowMapShaders.h`
- `Engine/Source/Runtime/Renderer/Private/`: `Shadows/ShadowSceneRenderer.cpp/.h`, `Shadows/ShadowScene.cpp/.h`, `ShadowSetup.cpp`, `ShadowRendering.cpp`, `InstanceCulling/InstanceCullingLoadBalancer.h`
- `Engine/Shaders/Private/VirtualShadowMaps/` (all 40 files)
- `Engine/Shaders/Shared/`: `VirtualShadowMapDefinitions.h`, `VGDefinitions.h`, `SceneCullingDefinitions.h`, `LightDefinitions.h`
- `Engine/Shaders/Private/`: `WaveOpUtil.ush`, `ThreadGroupPrefixSum.ush`, `MortonCode.ush`, `BitPacking.ush`, `ComputeShaderUtils.ush`, `ShadowDepthCommon.ush`, `ShadowDepthPixelShader.usf`, `ShadowDepthVertexShader.usf`, `ShadowProjectionCommon.ush`, `InstanceCulling/InstanceCullingLoadBalancer.ush`, `<virtual-geometry>/{VGHZBCull.ush, VGWritePixel.ush, VGRasterizer.ush, VGCullingCommon.ush, VGRasterizationCommon.ush}` (reference only)

**Copied:** nothing. The contracts written in this step are our own code and contain no Epic code: `native/systems/vsm/include/ages/ages_vsm.h`, `Packages/com.twest.ages.shadows/Shaders/Contract/AgesVsmGpu.hlsl`, `Packages/com.twest.ages.shadows/Runtime/Contracts/*.cs`, and `Runtime/Generated/AgesVsm.g.cs` (generated from the header). They expose two UE layouts only as **opaque sizes**, so the bytes are produced and read only inside `epic/` / `EpicDerived/` code: the 368-byte projection record (UE `VSM_PSD_STRIDE`) and the 512-byte frame-constants blob. They also reuse UE's public VSM geometry numbers: 128-texel pages, 128 x 128 pages, 8 mips, 8192 single-page maps, and a 4-page raster window. Ports happen in the VSM tracks, each listing its files below under `## VSM Track A/B/D`.

## VSM Track A (native library, `native/systems/vsm/`), 2026-12-10

**This track read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. Derived code is only in `native/systems/vsm/epic/`; each file there carries the AGES derived-file header and Epic's notice and is under the Unreal Engine EULA only.

File names below are under `Engine/Source/Runtime/Renderer/Private/` unless they start with `Engine/`; `VSM/` is short for `VirtualShadowMaps/VirtualShadowMap`. Everywhere in these files, engine types and containers became plain C++ over the host allocator, matrices are row-vector doubles in the host's world units, centimetre constants are rescaled by the configured metres per unit, console variables became `ages_vsm_config` fields or fixed defaults, and render-graph, RHI and threading code was left out.

| Ported file (`epic/`) | UE source | What changed |
|---|---|---|
| `vsm_gpu_layout.h` | `VSM/Array.h`, `VSM/Clipmap.cpp`, `Engine/Shaders/Shared/VirtualShadowMapDefinitions.h` | The 368-byte projection record in C++ member order; the frame-constants blob written under HLSL cbuffer packing rules, with a word-offset table; flag and bit-packing helpers. |
| `vsm_setup.h` | `VSM/Clipmap.h`, `Shadows/ShadowSceneRenderer.cpp` | Per-frame setup inputs as one POD; resolution bias interpolation for moving lights. |
| `vsm_clipmap.h`, `vsm_clipmap.cpp` | `VSM/Clipmap.cpp`, `.h` | Level range, page snapping, panning offsets and projection records for one (view, light) pair. The first-level number is shifted for host units; orthographic views use a rescaled minimum bias. |
| `vsm_local.h`, `vsm_local.cpp` | `Shadows/ShadowSceneRenderer.cpp`, `ShadowSetup.cpp`, `Engine/Shaders/Shared/VirtualShadowMapDefinitions.h` | Spot and point light maps, mip estimate, local-light resolution bias and distant-light mode. The spot light view basis is AGES's own (the engine's spot proxy was not read). |
| `vsm_cache.h`, `vsm_cache.cpp` | `VSM/CacheManager.cpp`, `.h` | Entries keyed by (light, view) in a sorted list; clipmap guard band and keep-page offsets; local map reuse; HZB metadata; dynamic resolution from host-supplied feedback. |
| `vsm_invalidation.h`, `vsm_invalidation.cpp` | `VSM/CacheManager.cpp`, `.h` | Casters replace primitives. Events are captured on the main thread, then expanded to work items by range calls that give the same output for any split; the radius test applies to every cause. Also the change between dynamic and static caching. |
| `vsm_cache_frame.h`, `vsm_cache_frame.cpp` | `VSM/CacheManager.cpp`, `Shadows/ShadowSceneRenderer.cpp` | Entry referencing, distant-light refresh order, id handout with retention of unreferenced entries, next data, and the mark after rendering. |
| `vsm_load_balancer.h` | `InstanceCulling/InstanceCullingLoadBalancer.h` | Only the split of an instance range into batches of at most one thread group. |
| `vsm_mobility.h` | `Shadows/ShadowScene.cpp` | Only the per-light moved-recently ramp. |
| `vsm_array.h`, `vsm_array.cpp` | `VSM/Array.cpp`, `.h`, `Engine/Shaders/Shared/VirtualShadowMapDefinitions.h` | Physical pool and page-table sizes, shadow-map id allocation, resource description, raster views and frame constants. No textures or buffers are created: the host does that from the description. |

`vsm_math.h`, `vsm_types.h` and everything else under `native/systems/vsm/` (`src/`, `tests/`, `CMakeLists.txt`) and `native/hosts/cli/scenarios_vsm.c` are AGES's own code (MIT).

## VSM Track B (GPU kernels and page pipeline, `com.twest.ages.shadows`), 2026-12-10

**This track read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository (a few single files were added to that cache from the same commit). Derived code is only in `Shaders/EpicDerived/` and `Runtime/Gpu/EpicDerived/`; each file there carries the AGES derived-file header and Epic's notice and is under the Unreal Engine EULA only.

File names below are under `Engine/Shaders/Private/` unless they start with `Engine/`; `VSM/` is short for `VirtualShadowMaps/VirtualShadowMap` and `R/` for `Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMap`. Everywhere in these files, symbols were renamed to `AgesVsm…`, Unity macros were kept out of the shaders (resources are declared through `AGES_VSM_*` binding macros), the engine's view and uniform structures became `_AgesVsmConstants` and `_AgesVsmViewConstants`, and centimetre constants are rescaled to host units.

| Ported file | UE source | What changed |
|---|---|---|
| `EpicDerived/Common/AgesVsmDefinitions.hlsl` | `Engine/Shaders/Shared/VirtualShadowMapDefinitions.h` | Sizes come from the contract header; only the values the kernels use. |
| `EpicDerived/Common/AgesVsmHandle.hlsl` | `VSM/Handle.ush` | Renamed. |
| `EpicDerived/Common/AgesVsmPageAccessCommon.hlsl` | `VSM/PageAccessCommon.ush` | Page-table and flag encoding and virtual-to-physical translation, without Unity or engine macros. |
| `EpicDerived/Common/AgesVsmProjectionStructs.hlsl` | `VSM/ProjectionStructs.ush`, `R/Array.h` | The 368-byte record decoded in the C++ member order the native library writes. |
| `EpicDerived/Common/AgesVsmWaveOps.hlsl` | `WaveOpUtil.ush` | Wave forms with a plain atomic fallback. |
| `EpicDerived/Common/AgesVsmStats.hlsl` | `VSM/Stats.ush` | Counters only. |
| `EpicDerived/Common/AgesVsmPerPageDispatch.hlsl` | `VSM/PerPageDispatch.ush` | Renamed. |
| `EpicDerived/Common/AgesVsmRandom.hlsl` | `RandomPCG.ush`, `RandomInterleavedGradientNoise.ush`, `MonteCarlo.ush` | Only the functions the projection needs; a hashed Hammersley set replaces the blue-noise textures. |
| `EpicDerived/AgesVsmUniforms.hlsl` | `R/Array.h` | The uniform block as 128 words with accessors, in the native library's table. |
| `EpicDerived/PhysicalPageManagement.hlsl` | `VSM/PhysicalPageManagement.usf`, `VSM/CopyStats.usf`, `ThreadGroupPrefixSum.ush`, `ReductionCommon.ush` | Allocator, LRU lists, cache update, initialise, merge, dirty flags, feedback, per-page HZB (one slice, from the static slice when there is one). Page rect bounds moved to the table kernels. |
| `EpicDerived/PageManagement.hlsl` | `VSM/PageManagement.usf` | Hierarchical flags, rect bounds and mapped-mip propagation. |
| `EpicDerived/PageMarking.hlsl` | `VSM/PageMarking.usf`, `VSM/PageMarking.ush`, `VSM/ProjectionCommon.ush`, `VSM/ProjectionDirectional.ush`, `VSM/ProjectionSpot.ush` (backface test only) | Pixel and coarse-page marking. Local lights walk an id list until a light grid exists; a zero normal means no normal. |
| `EpicDerived/CacheInvalidation.hlsl` | `VSM/CacheInvalidation.ush`, `VSM/CacheLoadBalancer.usf`, `VSM/PageOverlap.ush`, `<virtual-geometry>/VGHZBCull.ush` (box cull and screen rect) | One group per invalidation item instead of the load balancer; no HZB occlusion. |
| `EpicDerived/SmrtCommon.hlsl`, `SmrtRayCast.hlsl` | `VSM/SMRTCommon.ush`, `VSM/SMRTTemplate.ush` | The ray-cast template became a macro over the ray state type. |
| `EpicDerived/ProjectionDirectional.hlsl` | `VSM/Projection.usf`, `VSM/ProjectionDirectional.ush`, `VSM/ProjectionCommon.ush`, `VSM/ScreenRayTrace.ush`, `VSM/ProjectionFilter.ush` | Directional clipmaps with SMRT or one biased sample; the normal is rebuilt from depth where the camera has none. |
| `EpicDerived/ProjectionLocal.hlsl` | `VSM/Projection.usf`, `VSM/ProjectionSpot.ush`, `VSM/ProjectionCommon.ush`, `VSM/SMRTCommon.ush` | Spot and point lights, up to four into one mask; point rays that may cross cube faces keep a state per face. |
| `EpicDerived/Raster/AgesVsmHzbTest.hlsl` | `VSM/PageOverlap.ush`, `<virtual-geometry>/VGHZBCull.ush` | Box test against this frame's per-page HZB, for the mesh casters. UE's previous-frame two-pass occlusion is not ported. |
| `EpicDerived/PrefilteredDistant.hlsl` | `VSM/PageManagement.usf`, `VSM/PhysicalPageManagement.usf` | Prefiltered distant shadows: secondary page requests, filterable pages, separable blur with history, borders and coarse-level merge. Borders are gathered again after the merge, which the original leaves out. |
| `EpicDerived/Common/AgesVsmFilterable.hlsl` | `VSM/ProjectionCommon.ush`, `VirtualShadowMapDefinitions.h` | Sampling of the filterable pool. |
| `Runtime/Gpu/EpicDerived/AgesVsmPrefilteredDistant.cs` | `R/Array.cpp`, `R/Clipmap.cpp`, `R/CacheManager.cpp` | Pools, depth ranges per level and passes. Off by default; cached pages are kept, where the original redraws the light each frame. |
| `EpicDerived/Common/AgesVsmReceiverMask.hlsl` | `VSM/PageMarking.ush`, `VSM/PageManagement.usf`, `VSM/PageOverlap.ush` | Receiver mask bits: marking address, mip reduction and the 8 x 8 intersection. The marking, hierarchy, propagation, overlap, history and debug uses are in the files that call it. |
| `EpicDerived/Common/AgesVsmFootprint.hlsl` | `VSM/ProjectionCommon.ush` | Pixel footprint on a local map, shared by marking and projection. |
| `EpicDerived/DebugView.hlsl` | `VSM/FalseColor.ush`, `VSM/Debug.usf`, `VSM/Projection.usf`, `Visualization.ush` | Debug views of one directional light as colour with coverage. A single hard sample for the shading term; the static/dynamic, page age and pool views are our additions. |
| `Runtime/Gpu/EpicDerived/AgesVsmPageStages.cs` | `R/Array.cpp`, `R/CacheManager.cpp`, `R/Projection.cpp` | Pass order, per-page dispatch bins, light id lists and tuning defaults over Unity command buffers. |
| `Runtime/Gpu/EpicDerived/AgesVsmViewData.cs` | `Engine/Source/Runtime/Engine/Private/SceneView.cpp`, `VSM/ProjectionCommon.ush`, `R/Array.cpp` | Per-camera constants from Unity's matrices: pixel size, screen ray scale, marking defaults. |

Not ported yet: two-pass occlusion culling, water, translucency, hair, first person, depth-of-field bias, PCSS, subsurface and transmission.

`Shaders/AgesShadowsLocal.hlsl`, `AgesVsmBindings.hlsl`, `AgesVsmPageAccess.hlsl`, `AgesVsmViewConstants.hlsl`, `Shaders/Tests/` (the `Casters/` folder belongs to Track D), the rest of `Runtime/Gpu/` including the `.compute` adapters, and `Tests/Gpu/` are AGES's own code (MIT).

## VSM Track C (Unity binding, URP integration, editor tools), 2026-12-10

All C# in `Packages/com.twest.ages.shadows/` under `Runtime/{Native,Components,Settings,Feature}` and `Editor/`, the shaders in `Runtime/Feature/Resources/` and `Assets/AgesVsmTest/` is AGES's own (MIT): nothing copied or ported from Unreal Engine. Written from `docs/systems/vsm/` (design, contracts, editor brief), `docs/EDITOR-UX.md` and the Unity 6000.7 URP 17.7 package source (read for API behaviour only).

## VSM Track D (caster backends, `com.twest.ages.shadows`), 2026-12-10

**This track read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. Derived code is only in `Packages/com.twest.ages.shadows/Shaders/EpicDerived/Raster/`; each file there carries the AGES derived-file header and Epic's notice and is under the Unreal Engine EULA only. Nothing under `Engine/Shaders/Private/<virtual-geometry>/` was read for this track.

UE paths are under `Engine/Shaders/Private/`.

| Ported file (`Shaders/EpicDerived/Raster/`) | UE source | What changed |
|---|---|---|
| `AgesVsmPageOverlap.hlsl` | `VirtualShadowMaps/VirtualShadowMapPageOverlap.ush`, `VirtualShadowMaps/VirtualShadowMapPageCacheCommon.ush` | The page-flag overlap test of a page rect, the flag mask for rendering and the detail-geometry rule. Receiver-mask and HZB tests left out; the rect mip level comes from AGES's own helper. |
| `AgesVsmBuildPerPageDrawCommands.hlsl` | `VirtualShadowMaps/VirtualShadowMapBuildPerPageDrawCommands.usf` | Cull, output-space allocation and instance-list kernels. One flat list of (instance, draw) items instead of the instance load balancer (`InstanceCullingLoadBalancer.ush` is not ported); one command per 4 x 4 page raster window instead of one 16k viewport; no world position offset, receiver mask, HZB or dirty-page marking. |
| `AgesVsmShadowDepth.hlsl` | `ShadowDepthVertexShader.usf`, `ShadowDepthPixelShader.usf`, `ShadowDepthCommon.ush` | Only the virtual-shadow-map paths for opaque meshes. The target is a 4 x 4 page window; the virtual address is interpolated from clip space; pages not uncached this frame are skipped per pixel. |

Everything else this track added is AGES's own code (MIT): `Casters/`, `Casters.Clusters/`, `Shaders/Tests/Casters/` and `Tests/Casters/`. The cluster rasteriser reads the Virtual Geometry package's buffers and includes its `VGCommon.hlsl`; it copies no code from it and ports none from the engine.

## Ability port lead (tags and ability contracts, `docs/systems/ability/`), 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (`Engine/Build/Build.version` 5.9.0). Fetched through the GitHub REST API into a local copy outside the repo. The `release` branch is 5.8.4, so it was not used. Folders read: `Engine/Plugins/Runtime/GameplayAbilities` (runtime module and its `Private/Tests`), `Engine/Source/Runtime/GameplayTags`, `Engine/Source/Runtime/GameplayTasks`. The ability tracks may port the UE tests named in `docs/systems/ability/DESIGN.md` §10 (lead decision; an exception to ARCHITECTURE §8's "skip *Tests*").

| Derived file (EULA only) | UE originals | What was taken / changed |
|---|---|---|
| `native/epic/tags/include/ages/epic/ages_tags_defs.h` | `Runtime/GameplayTags/Classes/GameplayTagContainer.h`; `Runtime/GameplayTags/Private/GameplayTagsManager.cpp` (ConstructNetIndex); `GameplayAbilities/Public/GameplayCueSet.h` | Query expression type values and token stream layout (v0); net index ordering and InvalidTagNetIndex rule; cue tag → handler nearest-parent routing. Re-expressed as C blob layouts (AGTQ, AGTD, AGCR); our own FNV-1a dictionary hash instead of StrCrc32. No code copied. |
| `native/systems/ability/epic/include/ages/epic/ages_ability_defs.h` | `GameplayAbilities/Public/GameplayEffect.h`, `GameplayEffectTypes.h`, `GameplayEffectComponents/*.h`, `GameplayAbilitySpec.h`, `Abilities/GameplayAbility.h`, `Abilities/GameplayAbilityTypes.h`, `Abilities/GameplayAbilityTriggerType.h`, `Abilities/GameplayAbilityTargetTypes.h` | Enum values of every policy (mod ops, magnitude kinds, duration, period inhibition, stacking, expiration, cancel mode, removal policies, cue events, instancing, net execution/security, replication, triggers, activation modes, generic replicated events) and the field sets of effects, modifiers, magnitudes, cues, effect queries, conditional effects, granted abilities and abilities, flattened into cooked C layouts. AGES additions are marked in the file (built-in on-activate effects, auto commit/end, host behaviour id). |

Own files of this step (AGES licence, no UE code): `native/include/ages/ages_tags.h`, `ages_ability.h`, `ages_ability_calc.h`, `scripts/check_ability_headers.sh`, `docs/systems/ability/**`.

## Ability track A-core (tags library, effects and attributes), 2026-12-10

**This track read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from local copies, outside the repository. Derived code is only in the files below; each carries the AGES derived-file header and Epic's notice and is under the Unreal Engine EULA only. `GA/` is `Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/`, `GT/` is `Engine/Source/Runtime/GameplayTags/`.

| Derived file | UE originals | What changed |
|---|---|---|
| `native/epic/tags/src/count_container.cpp` | `GT/Private/GameplayTagContainer.cpp`; `GA/Private/GameplayEffectTypes.cpp`, `GA/Public/GameplayEffectTypes.h` (`FGameplayTagCountContainer`) | Sorted id arrays in host memory; changes are returned for the caller to announce instead of delegates; counts saturate at the int32 limit. |
| `native/epic/tags/src/dictionary.cpp` | `GT/Private/GameplayTagsManager.cpp` (net index order, parents); `GA/Private/GameplayCueSet.cpp` (cue routing) | A validated binary dictionary built from a name list; cue routing is a sorted table of tag to handler index. |
| `native/epic/tags/src/query.cpp` | `GT/Private/GameplayTagContainer.cpp`, `GT/Classes/GameplayTagContainer.h` (`FGameplayTagQuery`, `FQueryEvaluator`) | Builds, validates and describes the token stream; every length and index of an untrusted blob is checked. |
| `native/epic/tags/tag_query.hpp` (extended; Track B's row) | as above | Added exact matching of the explicit tag set. |
| `native/systems/ability/epic/src/active_effects.cpp` | `GA/Private/GameplayEffect.cpp` (apply, execute, periodic, duration, removal, add and remove side effects), `GA/Private/AbilitySystemComponent.cpp` (`ApplyGameplayEffectSpecToSelf`), `GA/Private/GameplayEffectComponents/*.cpp` | Plain functions over handle-addressed data; effect components are fields of the definition; timers are absolute times advanced per actor with a catch-up cap; side effects that reach other actors or the host are deferred out of parallel ranges. Ability grants and cancels are hooks for track B, prediction hooks for track C. |
| `native/systems/ability/epic/src/aggregator.{cpp,hpp}` | `GA/Private/GameplayEffectAggregator.cpp`, `GA/Public/GameplayEffectAggregator.h`; `ComputeStackedModifierMagnitude` | Same channel evaluation and operator order; no dependency delegates (the owner refreshes dependents). |
| `native/systems/ability/epic/src/effect_spec.cpp` | `GA/Private/GameplayEffect.cpp` (spec initialisation, capture, magnitude and duration calculation, linked specs) | Custom classes become calc programs; captures are slots resolved when assets are linked. |
| `native/systems/ability/epic/src/stacking.cpp` | `GA/Private/GameplayEffect.cpp` (stack lookup, overflow, the stacking branch of apply) | Same policies over the C definition. |
| `native/systems/ability/epic/src/effect_query.cpp` | `GA/Private/GameplayEffect.cpp` (`FGameplayEffectQuery::Matches`) | Queries are compiled blobs; effect source and delegates are not ported. |
| `native/systems/ability/epic/src/tag_reqs.{cpp,hpp}` | `GA/Private/GameplayEffectTypes.cpp` (`FGameplayTagRequirements`) | Over id spans. |
| `native/systems/ability/epic/src/defs_validate.cpp` | `IsDataValid` of `UGameplayEffect`, its components and `UGameplayAbility` | Validates untrusted blobs and resolves ids at link time. |
| `native/systems/ability/epic/src/effects_state.cpp` | `GA/Public/GameplayEffect.h` (`FActiveGameplayEffect`), `GameplayEffect.cpp` (replication add/change, start time) | Our own save and replication records; aggregators and tag counts are rebuilt. |
| `native/systems/ability/epic/src/{effects_internal,linked}.hpp` | `GA/Public/GameplayEffect.h` (container, spec and capture definitions) | Declarations for the files above. |
| `native/systems/ability/epic/cli/arena_assets.c` | `GA/Public/GameplayEffect.h` (effect and modifier defaults) | Authored test content in the derived layouts. |
| `native/systems/ability/epic/tests/effects_golden.cpp`, `effect_builder.hpp` | `GA/Private/Tests/GameplayEffectTests.cpp` | `Test_InstantDamage`, `InstantDamageRemap`, `ManaBuff`, `AttributeAggregators`, `PeriodicDamage`, `StackLimit`, `StackOverflowNotTriggeredOnFirstApplication`, `SetByCallerStackingDuration` and the effects-API part of `Test_GameplayCues`, over the C API; worlds are stepped in 0.1 s frames. |
| `native/systems/ability/epic/tests/tags_golden.cpp` | `GA/Private/Tests/GameplayTagCountContainerTests.cpp`, `GameplayTagQueryTests.cpp`; `GT/Private/Tests/GameplayTagQueryTests.cpp`, `GameplayTagTests.cpp` | Same expectations; the random requirement scenarios are enumerated; container filter functions are not ported. |

Everything else this track wrote is AGES's own (MIT): `native/systems/ability/src/` (except the other tracks' files), `tests/`, `cli/`, `native/systems/tags/`, `native/hosts/cli/scenarios_ability.c` and the CMake files. Curve tables use the cubic Hermite form of unweighted animation curve keys, from textbook mathematics; the calc programs are our own design.

## Ability track B (abilities, grants, cues), 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy (outside the repo). Paths below are under `Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/`.

| Derived file (EULA only) | UE originals | What was taken / changed |
|---|---|---|
| `native/systems/ability/epic/src/ability_rules.hpp`, `ability_rules.cpp` | `Private/Abilities/GameplayAbility.cpp` (CanActivateAbility, ShouldActivateAbility, DoesAbilitySatisfyTagRequirements, CheckCooldown, CheckCost, CommitCheck, CommitAbility, GetCooldownTimeRemainingAndDuration); `Private/AbilitySystemComponent.cpp` (CanApplyAttributeModifiers) | Order of the activation checks, tag requirement rules, cooldown and cost checks, commit order. Rewritten over cooked definitions and actor tag containers. |
| `native/systems/ability/epic/src/abilities.cpp` | `Private/AbilitySystemComponent_Abilities.cpp` (GiveAbility, GiveAbilityAndActivateOnce, ClearAbility, SetRemoveAbilityOnEnd, TryActivateAbility, InternalTryActivateAbility, NotifyAbilityEnded, CancelAbilities, HandleGameplayEvent, TriggerAbilityFromGameplayEvent, MonitoredTagChanged, HasNetworkAuthorityToActivateTriggeredAbility, AbilityLocalInputPressed/Released, GetActivatableGameplayAbilitySpecsByAllMatchingTags); `Private/Abilities/GameplayAbility.cpp` (PreActivate, EndAbility, CancelAbility); `Private/GameplayEffectComponents/AbilitiesGameplayEffectComponent.cpp` | Grant and activation lifecycle, scope lock and pending removal, net policy gates, triggers, input, effect-granted abilities. The ability's own code is replaced by the cooked on-activate effects, auto commit and auto end. |
| `native/systems/ability/epic/tests/abl_flow_golden.cpp` | `Private/Tests/AbilitySystemComponentTests.cpp` (Test_ActivateAbilityFlow, Test_FailedAbilityFlow); `Private/Tests/GameplayEffectTests.cpp` (Test_GameplayCues, direct API part) | The same steps and expected values against the C API. |

Own files of this track (AGES licence): `src/abilities_api.cpp`, `src/abilities_iface.hpp`, `src/grants.*`, `src/cues.cpp`, `tests/abl_*`, `hosts/cli/scenarios_ability_abilities*`. The hero_arena values are our own.

## Ability track C (prediction and replication), 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy (outside the repo). Paths below are under `Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/`.

| Derived file (EULA only) | UE originals | What was taken / changed |
|---|---|---|
| `native/systems/ability/epic/src/prediction.cpp` | `Private/GameplayPrediction.cpp`, `Public/GameplayPrediction.h` (FPredictionKey, FPredictionKeyDelegates, FReplicatedPredictionKeyMap); `Private/AbilitySystemComponent_Abilities.cpp` (InternalServerTryActivateAbility, ServerEndAbility, ServerCancelAbility, ReplicateEndOrCancelAbility) | Key generation (wrap in [1, 32767]), dependent keys, reject and catch-up propagation (DepChainBehavior 1), the 32-entry acknowledgement ring, who may activate, cancel and end. The global delegate map became a list of dependency edges the caller acts on. Changed: a key more than 128 behind the newest acknowledgement counts as caught up (the original's default is to drop it, which would leave predicted copies behind). |
| `native/systems/ability/epic/tests/net_prediction_golden.cpp` | `Private/Tests/PredictionKeyTests.cpp` | The key tests, against the functions above. |
| `Packages/com.twest.ages.netcode/Runtime/EpicDerived/PredictionKey.cs` | `Public/GameplayPrediction.h`, `Private/GameplayPrediction.cpp` | FPredictionKey fields and generation and the acknowledgement ring, in C#. Shared with the other netcode systems. |

Server behaviour that differs from the original, in `src/net.cpp` (own code): the server acknowledges a key only when the activation succeeded, so replicated state cannot arrive before the failure message that undoes the prediction.

Own files of this track (AGES licence): `src/net*`, `tests/net_*`, `hosts/cli/scenarios_ability_net.c`, the rest of `Packages/com.twest.ages.netcode`, `Packages/com.twest.ages.ability.netcode`, `Assets/AgesSamples/AbilityArena/Net`. The replicated state format is our own and is documented at the top of `src/net_state.cpp`.

## Ability track D (Unity package), 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Paths below are under `Packages/com.twest.ages.ability/Runtime/EpicDerived/`. No UE source file was copied; these are the C# authoring side of the layouts in the ability and tags `ages_*_defs.h` headers listed above.

| Derived file (EULA only) | UE originals | What was taken / changed |
|---|---|---|
| `EffectDefinition.cs`, `AbilityDefinition.cs` | `GameplayAbilities/Public/GameplayEffect.h`, `GameplayEffectComponents/*.h`, `Abilities/GameplayAbility.h`, `GameplayAbilityTypes.h`, `GameplayAbilityTriggerType.h` | The policy names and values and the field sets a designer authors, as ScriptableObjects with a flatter layout. |
| `EffectCooker.cs`, `AbilityCooker.cs`, `TagQueryCooker.cs` | the same headers; `Runtime/GameplayTags/Classes/GameplayTagContainer.h` | Writes the cooked blob layouts. |
| `Generated/AgesAbilityDefs.g.cs`, `Generated/AgesTagsDefs.g.cs` | (generated by `scripts/gen_bindings.py` from the derived headers) | Mechanical C# translation, with the header's notice copied in. |

Own files of this track (MIT): the rest of `Packages/com.twest.ages.ability`, `Assets/AgesSamples/AbilityArena`, `Packages/com.twest.ages/Runtime/TagRegistry.cs`.

- 2026-12-10, lead: the original scaffold had **empty** folders named `EpicDerived` (in `Editor/Builder/` and `Shaders/Core/`), plus an unused empty `Shaders/` tree. They held no files and were never tracked by git. They were deleted so no folder suggests Epic-derived content. No Epic code has been seen or used.

## Animation lead (design and contracts), 2026-12-10

Read, not copied: no Unreal Engine code is in the lead's commits. The headers (`native/include/ages/ages_anim_types.h`, `native/systems/{anim,retarget,motion}/include/ages/*.h`) are our own. The settings structs that mirror the field lists and defaults of the 5.9 settings types (names translated, axes/units converted) were in the retarget and motion headers at first; since 2026-12-11 they are in the derived `ages_retarget_defs.h` and `ages_motion_defs.h` (see "Animation derived headers" below). Source for every read: **Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, a local sparse checkout (`Engine/Build/Build.version` 5.9.0 checked).

| UE path (under `Engine/`) | What the lead took (design input only) |
|---|---|
| `Plugins/Experimental/FullBodyIK/Source/PBIK/**` | Solver structure, settings and defaults (`FPBIKSolverSettings`, `FRootPrePullSettings`, `FPBIKBoneSetting`, effector settings), unit assumptions |
| `Plugins/Animation/IKRig/Source/IKRig/**` (runtime) | Rig processor flow, goal spaces, solver settings (FBIK, limb, pole, body mover, set transform, stretch limb), retarget processor phases, all retarget op settings and defaults, chain mapping |
| `Plugins/Animation/IKRig/Source/IKRigEditor/…/IKRigAutoCharacterizer.*`, `IKRigAutoFBIK.*`, `IKRetargeterPoseGenerator.*` | Template list, scoring threshold, auto-align methods (lead-approved editor read) |
| `Source/Runtime/Engine/{Private,Classes}/Animation/AnimNode_Inertialization.*`, `AnimNode_DeadBlending.*`, `AnimInertializationRequest.h` | Inertialization/dead-blend algorithms, request semantics, settings and defaults |
| `Plugins/Animation/PoseSearch/Source/Runtime/**` | Index layout, channels and flags, search modes and defaults, costs and biases, MM node settings; nanoflann/Eigen dependencies (hence our own KD-tree and PCA) |
| `Plugins/Animation/BlendStack/Source/Runtime/**` | Blend stack role in MM |
| `Plugins/Animation/MotionWarping/Source/MotionWarping/**` | Root-motion modifier windows, skew-warp settings, rotation modes |
| `Plugins/Animation/AnimationWarping/Source/Runtime/**` | Orientation/stride warping settings and defaults; Z-up site counts |
| `Plugins/Animation/AnimationLocomotionLibrary/Source/Runtime/**`, `Plugins/Experimental/Animation/MotionTrajectory/Source/**` | Distance matching stepping; trajectory types |
| `Source/Runtime/AnimationCore/**`, `Source/Runtime/Engine/Public/{BonePose,AnimationRuntime}.h`, `ReferenceSkeleton.h` | Two-bone/FABRIK/CCD IK; pose conventions |

| Third-party (planned, Track A) | Licence | Use |
|---|---|---|
| ACL v2.1.0, https://github.com/nfrechette/acl | MIT | clip compression in animcore |
| RTM (the commit ACL v2.1.0 pins), https://github.com/nfrechette/rtm | MIT | ACL's maths |

## Animation track A (animcore and anim runtime), 2026-12-10

No Unreal Engine code is in `native/systems/anim/**` or `native/hosts/cli/scenarios_anim.c`; both are our own (MIT). No UE source file was copied or translated, so there is no `epic/` folder in this track.

Vendored, unmodified, headers and licence only (tests, tools and docs stripped):

| Folder | Upstream | Version | Commit | Licence |
|---|---|---|---|---|
| `native/third_party/acl/` | https://github.com/nfrechette/acl | tag `v2.1.0` | `414689d5cff4286a7898487a46dc5e48005d38da` | MIT |
| `native/third_party/rtm/` | https://github.com/nfrechette/rtm | tag `v2.2.0` | `d7982f2b2524feeb322f424b29cf43df30b5d5b7` | MIT |

`animcore/src/cxx_shim.cpp` (ours) supplies the global `operator delete` and `__cxa_pure_virtual` that ACL's virtual destructors reference, so the plugin does not link libstdc++.

## Animation track C (`ages_motion`)

All Epic sources: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Derived files are in `native/systems/motion/epic/` and carry the EULA header.

### Inertialization and dead blending

| UE path (under `Engine/`) | Into | What changed |
|---|---|---|
| `Source/Runtime/Engine/Private/Animation/AnimNode_Inertialization.cpp`, `Classes/Animation/AnimNode_Inertialization.h`, `AnimInertializationRequest.h` | `epic/inertial/inertialization.*` | Anim node and UObject layer removed: flat per-instance block, handles and ABI requests instead of graph messages. Per-bone duration factors instead of blend profiles, filtered-bone mask. The space is chosen by the request (no automatic attach-parent or component-turn detection); teleports are the host's `RESET` flag. Root-motion-delta inertialization dropped (the ABI has no root motion here). Floats, deterministic maths, 1e-4 cm thresholds scaled by `meters_per_unit`. A lone interrupted request keeps 5.9's deficit rule. |
| `Source/Runtime/Engine/Private/Animation/AnimNode_DeadBlending.cpp`, `Classes/Animation/AnimNode_DeadBlending.h` | `epic/inertial/dead_blending.cpp` | Same restructuring. Velocity clamps in host units/s and rad/s. World-space requests rebase the root snapshots (5.9 has no spaces here). 5.9's curve extrapolation quirk (negative velocities clip to 1e-8) is kept. |
| `Source/Runtime/Engine/Private/AlphaBlend.cpp` (`AlphaToBlendOption`), `Source/Runtime/Core/Public/Math/UnrealMathUtility.h` (`InvExpApprox`, `Interp*`, `SmoothStep`) | `epic/blend_ease.hpp` | Selected by `AGES_EASE_*`; custom curves dropped; deterministic pow/sin. |

### Pose search, mirroring and blend stack

| UE path (under `Engine/`) | Into | What changed |
|---|---|---|
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchSchema.cpp`, `PoseSearchFeatureChannel_{Trajectory,Pose,Group,Padding,Position,Velocity,Heading,Phase,Curve,Distance,FilterCrashingLegs}.cpp` | `epic/mm/schema.*` | UObject channels become a flat leaf-channel table cooked from the ABI descriptors; trajectory and pose channels expand to leaves; up-axis stripping through `Space`; pose-channel headings use the space's forward and right axes; phase and distance take their data from clip events when present. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Position,Velocity,Heading,Trajectory,Pose,Curve,Distance,FilterCrashingLegs}.cpp`, `PoseSearchFeatureVectorHelper.cpp`, `PoseSearchAssetIndexer.cpp` (sample position, rotation, velocity) | `epic/mm/features.*` | One extraction path for cooking and queries, fed by a sampler callback. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetIndexer.cpp`, `PoseSearchAssetSampler.cpp`, `PoseSearchFeatureChannel_Phase.cpp`, `PoseSearchDerivedData.cpp` (valid ranges, deviation, weights) | `epic/mm/build/indexer.*` | Cook path only. `ClipView` instead of animation assets; exclude and block ranges and cost addends from clip events; no duplicate-pose pruning. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDatabase.cpp` (search), `PoseSearchIndex.cpp` (cost and filters) | `epic/mm/search.*` | Brute force, PCA and KD-tree with exact re-rank, VP-tree; caller-owned scratch, no allocation; ties go to the earlier database and pose. The KD-tree and PCA themselves are our own code. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Public/PoseSearch/VPTree.h` | `epic/mm/vptree.*` | Flat node array stored in the database blob; bounded depth, explicit stack. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchLibrary.cpp`, `PoseSearchContext.cpp`, `PoseSearchHistory.cpp`, `PoseSearchDatabase.cpp` (non-selectable poses), `PoseSearchFeatureChannel_Trajectory.cpp` (speed ratio) | `epic/mm/update.*` | Query building, pose-jump window, reselection history and play rate. History and trajectory come through the same sampler callback. |
| `Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp` (`MirrorPose`, `MirrorVector`, `MirrorQuat`), `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchMirrorDataCache.cpp` | `epic/mm/mirror.*` | Bone pairs and mirror axis from the schema; no mirror data table asset. |
| `Plugins/Animation/BlendStack/Source/Runtime/Private/AnimNode_BlendStack.cpp` | `epic/blendstack/blend_stack.hpp` | Player list and blend weights only; no anim graph, sync groups or per-bone blend profiles. |

### Root-motion warping

| UE path (under `Engine/`) | Into | What changed |
|---|---|---|
| `Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier.cpp`, `RootMotionModifier_SkewWarp.cpp`, `Public/RootMotionModifier.h` | `epic/warp/root_motion_modifier.*` | Flat per-window state instead of modifier objects and the warping component; windows and settings from clip events; all axes through `Space`. No mesh offset (the root is at the feet). "Ignore vertical" keeps the animation's own vertical motion. The skew is written as the ratios its two shear angles cancel to. Rate-limited rotation steps from the animation's rotation (5.9 drops it from that step). Clip weight blends between the input and the warped delta. A scale-only mode scales the translation. |

### Orientation and stride warping

| UE path (under `Engine/`) | Into | What changed |
|---|---|---|
| `Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_OrientationWarping.cpp` | `epic/posewarp/pose_warp.*` | Anim node layer removed; local pose in and out. Manual and graph modes; the locomotion direction and root-motion velocity come from the input. No target-time prediction (there is no animation asset here). The IK foot root is derived from the skeleton. Weight is the node alpha. |
| `Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_StrideWarping.cpp` | `epic/posewarp/pose_warp.*` | Same restructuring. Stride direction is normalised after orienting to the floor. No scale input clamping or interpolation beyond the min and max. |
| `Source/Runtime/AnimGraphRuntime/Private/BoneControllers/BoneControllerSolvers.cpp` (`FIKFootPelvisPullDownSolver`), `Source/Runtime/Engine/Classes/Engine/SpringInterpolator.h` (RK4 spring) | `epic/posewarp/pose_warp.cpp` | Default settings only; the 60 Hz and 4-step limits are 5.9's defaults from `Private/Animation/AnimInstance.cpp`. |

## Animation track B (retargeting and IK), 2026-12-10

Ported code is derived from **Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, read from local sparse checkouts. It lives only in `native/epic/anim/` and `native/systems/retarget/epic/`, each file with the derived-file header, under the Unreal Engine EULA. Everything else in the track (`native/systems/retarget/{include,src,tests}`, `scripts/check_anim_axes.sh`) is our own (MIT); the solver and op settings that mirror 5.9 setting lists are in the derived `ages_retarget_defs.h` (see "Animation derived headers" below).

Changes common to every ported file: reflection, UObjects, virtual dispatch and engine containers removed (flat arrays through the host allocator, function tables); types renamed; axes, handedness and lengths go through `ages::anim::Space` (no assumed up axis or centimetres); editor, debug-draw and profiling code dropped.

| Our file(s) | UE path (under `Engine/`) | Further changes |
|---|---|---|
| `native/epic/anim/two_bone_ik.hpp`, `fabrik.hpp`, `ccdik.hpp` | `Source/Runtime/AnimationCore/{Private,Public}/{TwoBoneIK,FABRIK,CCDIK}.{cpp,h}` | header-only |
| `retarget/epic/pbik/solver.{hpp,cpp}` | `Plugins/Experimental/FullBodyIK/Source/PBIK/Private/Core/{PBIKSolver,PBIKBody,PBIKConstraint}.cpp`, `Public/Core/{PBIKSolver,PBIKBody,PBIKConstraint}.h`, `Public/PBIK_Shared.h` | one translation unit |
| `retarget/epic/rig/rig.hpp`, `processor.cpp` | `Plugins/Animation/IKRig/Source/IKRig/Private/Rig/{IKRigProcessor,IKRigSkeleton}.cpp`, `Public/Rig/IKRigDataTypes.h`, `Public/Rig/Solvers/*.h` | |
| `retarget/epic/rig/solvers/{full_body,limb,simple,stretch_limb}.cpp` | `…/IKRig/Private/Rig/Solvers/{IKRigFullBodyIK,IKRigLimbSolver,LimbSolver,IKRigPoleSolver,IKRigBodyMoverSolver,IKRigSetTransform,IKRigStretchLimb}.cpp` | |
| `retarget/epic/retarget/processor.{hpp,cpp}`, `ops/ops.hpp` | `…/IKRig/Private/Retargeter/{IKRetargetProcessor,IKRetargetOps}.cpp` and headers, `RetargetOps/{ScaleSourceOp,RetargetPoseOp}.cpp` | scale and retarget pose are pre-passes; the pivot of a scaled retarget pose comes from the retarget pose; the retarget pose op only applies while enabled; the pelvis translation delta is cleared every frame; a non-finite source pose yields the retarget pose |
| `retarget/epic/retarget/ops/pelvis_motion.cpp` | `…/RetargetOps/PelvisMotionOp.cpp` | the target pelvis keeps its scale |
| `retarget/epic/retarget/ops/fk_chains.cpp` | `…/RetargetOps/FKChainsOp.cpp` | chains starting at the same bone decode in rig order |
| `retarget/epic/retarget/ops/ik_ops.cpp` | `…/RetargetOps/{RunIKRigOp,IKChainsOp}.cpp` | chain mapping is the retargeter's; chains not listed use default settings |
| `retarget/epic/retarget/ops/root_motion.cpp` | `…/RetargetOps/RootMotionGeneratorOp.cpp` | |
| `retarget/epic/retarget/ops/copy_base_pose.cpp` | `…/RetargetOps/CopyBasePoseOp.cpp` | copies the frame's target base pose, not source bones by name |
| `retarget/epic/retarget/ops/curve_remap.cpp` | `…/RetargetOps/CurveRemapOp.cpp` | curves are (name id, value) lists |
| `retarget/epic/retarget/ops/pin_bone.cpp` | `…/RetargetOps/PinBoneOp.cpp` | bones are indices; bone lengths come from the retarget poses |
| `retarget/epic/retarget/ops/goal_ops.cpp` | `…/RetargetOps/{BlendToSourceOp,OffsetGoalsOp,ScaleGoalsOp}.cpp` | |
| `retarget/epic/retarget/ops/speed_planting.cpp` | `…/RetargetOps/SpeedPlantingOp.cpp` | curves come from the frame; the spring step is our exact critically damped solution; state is saved |
| `retarget/epic/retarget/ops/stride_warping.cpp` | `…/RetargetOps/StrideWarpingOp.cpp` | a single-bone direction follows the bone's rotation from rest (current × inverse rest) |
| `retarget/epic/retarget/ops/floor_constraint.cpp` | `…/RetargetOps/FloorConstraintOp.cpp` | foot box and toes use the host's forward and right; toe filter state is saved |
| `retarget/epic/retarget/ops/chain_ops.cpp` | `…/RetargetOps/{StretchChainOp,AlignPoleVectorOp}.cpp` | the pole angle is signed; the static offset keeps its sense in either handedness; the align op's alpha scales every chain |
| `retarget/epic/retarget/ops/pose_ops.cpp` | `…/RetargetOps/{AdditivePoseOp,FilterBoneOp}.cpp` | the additive alpha also scales the root offset; filter state is saved |
| `retarget/epic/retarget/ops/one_euro.hpp` | `…/RetargetOps/RetargetOpUtils.cpp` (one-euro filters) | float; plain-data state |
| `retarget/epic/retarget/chain_mapping.{hpp,cpp}` | `…/IKRig/{Private,Public}/Retargeter/IKRetargetChainMapping.{cpp,h}` | names in, index pairs out |
| `retarget/epic/tools/pose_generator.{hpp,cpp}` | `Plugins/Animation/IKRig/Source/IKRigEditor/{Private,Public}/RetargetEditor/IKRetargeterPoseGenerator.{cpp,h}` (editor module, lead-approved) | works on the cooked retargeter; the local-axes method gives inverse rest × matching local rotation |
| `retarget/epic/tools/characterizer.{hpp,cpp}` | `Plugins/Animation/IKRig/Source/IKRigEditor/{Private,Public}/RigEditor/IKRigAutoCharacterizer.{cpp,h}`, `…/Private/RigEditor/IKRigAutoFBIK.cpp` (editor module, lead-approved) | writes a rig description from a cooked skeleton; knee and elbow bend axes come from the reference pose |
| `retarget/epic/tools/characterizer_templates.cpp` | `…/IKRigEditor/Private/RigEditor/IKRigAutoCharacterizer.cpp` (the 23 skeleton templates) | generated tables with neutral ids; chains naming bones their own template lacks are dropped, as in the original |

Not ported: `RigUnit_PBIK`, anim nodes, retarget profiles and overrides (replaced by `retarget_set_param`), `WeaponGoalsOp`, `RetargetCurvesOp`, editor UI.

## Animation track D (Unity packages and sample), 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy (outside the repo). No UE source file was copied.

| Derived file (EULA only) | UE originals | What was taken / changed |
|---|---|---|
| `Packages/com.twest.ages.motion/Runtime/EpicDerived/AgesLocomotionPreset.cs` | `Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_Trajectory.cpp`, `PoseSearchFeatureChannel_Pose.cpp` | The default trajectory samples (time offsets, flags, weights) and the channel weight of a locomotion schema, as a C# helper that fills an `AgesMotionSchema`. |

Everything else this track wrote is AGES's own (MIT): the three packages outside `EpicDerived/`, `Assets/AgesSamples/Animation/**` (procedural rigs, gait generator, sample scenes, validator) and `native/tests/anim_spike`. The sample content is generated in code; no recorded motion or third-party asset ships.

## Animation derived headers (settings out of `ages_retarget.h` and `ages_motion.h`), 2026-12-11

The settings and cook-input structs of the two public headers copied the layouts, field names and defaults of 5.9 settings types, so they are treated as derived and moved, following move's `ages_move_defs.h`. Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, a local sparse checkout. Both files carry the derived-file header with Epic's notice.

| Derived file (EULA only) | UE originals (under `Engine/`) | What was taken / changed |
|---|---|---|
| `native/systems/retarget/epic/include/ages/epic/ages_retarget_defs.h` | `Plugins/Animation/IKRig/Source/IKRig/Public/Rig/Solvers/{IKRigFullBodyIK,IKRigLimbSolver,IKRigPoleSolver,IKRigBodyMoverSolver,IKRigSetTransform,IKRigStretchLimb}.h`, `Plugins/Experimental/FullBodyIK/Source/PBIK/Public/PBIK_Shared.h`, `Public/Core/PBIKSolver.h`, `Plugins/Animation/IKRig/Source/IKRig/Public/Retargeter/RetargetOps/*.h` (the 20 ops listed in the file) | Solver and op settings as C structs with `size, version`, fixed-width types and explicit padding. Engine axes become `AGES_AXIS_*` arrays, rotators become quaternions, degrees become radians, centimetres become host units, names become bone indices or cook-time chain and goal names. The 5.9 defaults are kept in comments and in `settings_default`. |
| `native/systems/motion/epic/include/ages/epic/ages_motion_defs.h` | `Source/Runtime/Engine/Classes/Animation/{AnimNode_Inertialization,AnimNode_DeadBlending}.h`, `Plugins/Animation/PoseSearch/Source/Runtime/Public/PoseSearch/{PoseSearchSchema,PoseSearchDatabase,PoseSearchFeatureChannel,PoseSearchFeatureChannel_Pose,PoseSearchFeatureChannel_Trajectory,PoseSearchFeatureVectorHelper,AnimNode_MotionMatching}.h`, `Plugins/Animation/BlendStack/Source/Runtime/Public/BlendStack/AnimNode_BlendStack.h`, `Plugins/Animation/AnimationWarping/Source/Runtime/Public/BoneControllers/{AnimNode_OrientationWarping,AnimNode_StrideWarping}.h` | Inertializer, motion-matching character, orientation-warp and stride-warp settings, and the schema (channels, bones, trajectory samples) and database cook inputs, with the same conversions. Moved out of the instance descs into their own versioned structs. |
| `Packages/com.twest.ages.retarget/Runtime/EpicDerived/Generated/AgesRetargetDefs.g.cs`, `Packages/com.twest.ages.motion/Runtime/EpicDerived/Generated/AgesMotionDefs.g.cs` | as their headers | `scripts/gen_bindings.py`'s mechanical translation; they carry their header's notice. |

Our own (MIT), written for the move: what stays in `ages_retarget.h` and `ages_motion.h` (handles, kinds, frames, results, the function tables and `settings_default`, which now pass `const void*` settings; motion API major 2, retarget API minor 1), `native/systems/{retarget,motion}/src/settings.{hpp,cpp}`, `tests/contract_check.c` and `tests/host_settings.cpp` in both systems, and `native/hosts/cli/desc_image.h`, `desc_image_writer.hpp`, `scenarios_motion_content.h`. The CLI host may not include `epic/` headers, so the generated `native/hosts/cli/scenarios_{motion,retarget}_settings.h` hold the scenarios' settings as bytes ("desc images"), written by the systems' `host_settings` tests from the derived structs.

## World streaming port lead (design and contract), 2026-12-10

Read (not copied) Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (`Engine/Build/Build.version` 5.9.0), in a local sparse clone outside the repo. The full file list is in `docs/systems/worldstream/DESIGN.md` §15. No UE code is in this commit: `native/systems/stream/include/ages/ages_stream.h`, `native/systems/stream/src/gen.hpp` and the design docs are our own code and text. Every identifier, struct layout and format there is ours; default constants that match UE behaviour are named in the design. Ported files will be listed by tracks WS-A and WS-B below.

## World streaming track WS-B (native generation), 2026-12-10

Ported from Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read in a local copy outside the repo. Every file listed here is in `native/systems/stream/epic/`, carries the derived-file header and Epic's notice, and is under the Unreal Engine EULA only. Paths are under `Engine/Source/Runtime/Engine/`; "WP" = `Private/WorldPartition` or `Public/WorldPartition`.

| AGES file (`epic/`) | UE 5.9.0 source | Changed from the original |
|---|---|---|
| `grid_square.hpp`, `grid_square.cpp` | `Public/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.h`, `Private/WorldPartition/RuntimeSpatialHash/RuntimeSpatialHashGridHelper.cpp` | Plain functions over doubles; fractional cell sizes; callers get centred coordinates (the original's global coordinates); first candidate level found by doubling, not `log2`; no libm; "place small objects by location" is a per-object request without the area test; no partition-actor placement; worlds over 2^30 cells per axis refused. As in the original, the single top-level cell is the always-loaded cell. |
| `grid_loose.hpp`, `grid_loose.cpp` | `Public/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.h`, `Private/WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.cpp` | Plain functions over doubles; fractional cell sizes, so the overhang limit is cell/4 exactly (the original's integer division truncates); level found by doubling; placement by location at level 0; more than 62 levels or coordinates outside int32 refused. |
| `gen_clusters.hpp`, `gen_clusters.cpp` | `Public/ReferenceCluster.h`, `Private/ReferenceCluster.cpp` | Union-find in index order instead of a depth-first walk of a hash map; clusters numbered by lowest object index; objects are indices; the result is a cluster number per object. |
| `gen_cells.hpp`, `gen_cells.cpp` | `Private/WorldPartition/WorldPartitionRuntimeSpatialHash.cpp`, `.../RuntimeHashSet/WorldPartitionRuntimeHashSetStreamingGeneration.cpp`, `.../RuntimeHashSet/RuntimePartitionLHGrid.cpp`, `.../WorldPartitionRuntimeHash.cpp` | Flat records and a cell table instead of actors and descriptors; layer sets are interned index lists; no content bundles, client-only cells or cell transformers; one bounds mode for all cells and levels (the original: per grid, level 0 only), content box kept apart from streaming bounds; 2D cells take their height from the content, not an infinite box; cell priority is the lowest of its content's, layer priorities are added at runtime; block-on-slow from the grid or any member, never on proxy cells. |
| `gen_proxies.hpp`, `gen_proxies.cpp` | `Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSetHLODGeneration.cpp` | Proxies are records, no meshes are built or saved; levels processed grid by grid in dependency order instead of repeated generation passes; cycles between the grids of spatial layers and spatial parents refused; proxies of non-spatial layers built last. |

Also read for behaviour, nothing copied: `WorldPartitionStreamingGeneration.cpp` (world bounds are the union of spatially loaded content; the first member of a cluster decides its grid and layers) and `RuntimeHashSet/RuntimePartition.{h,cpp}` (bounds methods).

Our own code (MIT), no UE lines: `native/systems/stream/src/gen.cpp` (validation, conflict resolution, FNV-1a 64 cell keys, output order, two-call sizing), `src/gen_space.hpp` (ground projection) and `tests/gen_*`.

## World streaming track WS-A (native runtime), 2026-12-10

Ported from Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read in the shared source cache outside the repo. Every file listed here is in `native/systems/stream/epic/`, carries the derived-file header and Epic's notice, and is under the Unreal Engine EULA only. Paths are under `Engine/Source/Runtime/`; "WP" = `Engine/{Public,Private}/WorldPartition`.

| AGES file (`epic/`) | UE 5.9.0 source | Changed from the original |
|---|---|---|
| `cell_priority.hpp`, `cell_priority.cpp` | `WP/WorldPartitionRuntimeCellData.{h,cpp}`, `WP/WorldPartitionRuntimeCellDataSpatialHash.cpp`, `WP/RuntimeHashSet/WorldPartitionRuntimeCellDataHashSet.cpp` | Plain structs, float, ground-plane coordinates; velocity converted to cm/s so the original's units hold for any host; spatial term compared exactly (no "nearly equal" band), ties broken by cell index; grid priority sorts before the spatial term. The extent-first variant is ported and tested, but the runtime uses the base order. |
| `stream_perf.hpp`, `stream_perf.cpp` | `WP/WorldPartitionRuntimeHash.cpp`, `WP/WorldPartitionRuntimeSpatialHash.cpp` | Thresholds from the world config; streaming ratio is (distance to cell centre - half the cell) / grid loading range, not content distance over shape radius. |
| `stream_shapes.hpp`, `stream_shapes.cpp` | `WP/WorldPartitionStreamingSource.{h,cpp}` | ages types, radians, float; precomputed sines on a unit ground axis (a vertical axis tests as a sphere); change hash is FNV-1a with one quaternion angle instead of the rotator Manhattan distance; no replay or remote flags. |
| `static_rtree.hpp` | `Core/Public/Math/StaticSpatialIndex.h` | ages containers, flat node array with an explicit stack; float; Hilbert sort on coordinates relative to the sort bounds with index tie break; sphere queries may ignore height. No box queries or plain list. |
| `layer_state.hpp`, `layer_state.cpp` | `WP/DataLayer/WorldDataLayers.cpp`, `WP/DataLayer/DataLayerManager.cpp`, `WP/WorldPartitionRuntimeHash.cpp` | Flat arrays by layer index, one pass over a parents-first order; no external, client-only or server-only layers. |
| `stream_velocity.hpp`, `stream_velocity.cpp` | `WP/WorldPartitionSubsystem.{h,cpp}` | Float; explicit "seen" flag; teleport distance and gap limit from the world config; hosts can flag a teleport. |
| `proxy_visibility.hpp`, `proxy_visibility.cpp` | `WP/HLOD/HLODRuntimeSubsystem.cpp` | Proxies are indices; a second request in one frame does not count twice; warmup length from the world config. |
| `stream_policy.hpp`, `stream_policy.cpp` | `WP/WorldPartitionStreamingPolicy.cpp`, `WP/WorldPartitionSubsystem.cpp` | Pure functions over states; no server paths; Activated is reached through Loaded and deactivation is its own op; only activations are skipped on low performance. |

Behaviour of the runtime that differs on purpose (in our own `src/`, on top of the ported rules):

- Loads for cells that will be activated take the load budget before loads that stop at Loaded.
- Per-frame activate, deactivate and unload counts replace the original's time budgets; blocking frames and always-loaded cells are exempt.
- Added: `unload_range_scale` and `min_resident_frames` hysteresis (a held cell keeps at most the target of a source still within the keep range), and a delayed retry after a FAILED report.
- A sector's angle is tested on the ground plane only, also for 3D cells.
- A hide command that would exceed the command view, together with the proxy shows it needs, waits a frame.

Our own code (MIT), no UE lines: `native/systems/stream/src/` except `gen*` (plugin table, cooked layout format, world, frame glue, state), `tests/rt_*`, `CMakeLists.txt` and `native/hosts/cli/scenarios_stream.c`.

## World streaming track WS-C (Unity runtime), 2026-12-10

All code in `Packages/com.twest.ages.stream/{package.json, README.md, Runtime/, Tests/Runtime/}` is AGES's own (MIT). **No Unreal Engine source was read for this track** and nothing was copied from any `epic/` folder; the C# was written from `ages_stream.h`, `docs/systems/worldstream/DESIGN.md` and the track brief. `Runtime/Generated/AgesStream.g.cs` is `scripts/gen_bindings.py`'s translation of our header. The committed `Plugins/` binaries are builds of `native/` (they contain the `epic/` code of tracks WS-A and WS-B: Unreal Engine EULA only, licence file shipped in the package).

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API, Burst, Collections, Mathematics (and the Addressables API, from prior knowledge) | Unity licence | Scene loading, jobs, PlayerLoop, `Awaitable`, `Renderer.forceRenderingOff` |
| FNV-1a (public domain) | Public domain | `StreamingNative.HashLayout` |

## World streaming track WS-D (Unity editor tools and demo), 2026-12-10

All code in `Packages/com.twest.ages.stream/Editor/`, `Packages/com.twest.ages.stream/Tests/Editor/`, `Packages/com.twest.ages.stream/Documentation~/`, the package's icons and `Assets/AgesSamples/WorldStreaming/` is AGES's own (MIT). **No Unreal Engine source was read for this track**: it was written from `docs/systems/worldstream/DESIGN.md`, the editor documents and the contract header `ages_stream.h`.

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API (editor, UI Toolkit, Addressables, read for API behaviour only) | Unity licence | API calls only |
| FNV-1a | Public domain | Content signatures of the splitter, and the test double's cell keys |

## Procedural graph lead (`pcg` design and contracts), 2026-12-10

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (checked `Engine/Build/Build.version`: 5.9.0). Sparse, blob-filtered clone of `github.com/EpicGames/UnrealEngine` kept outside the repo. Read to design `docs/systems/pcg/DESIGN.md`; no Epic code was copied into the repo.

| UE source (5.9.0, commit above) | What we took | Where |
|---|---|---|
| `Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h` (settings of the surface, spline, volume samplers, transform points, density filter/remap, self-pruning, bounds and extents modifiers, copy points, distance, select points, spatial noise, normal to density, generate seed, attribute noise, attribute filter, create points / grid, add tags, filter by tag, world raycast, projection, static mesh spawner, debug), `Public/Elements/Metadata/PCGMetadataMathsOpElement.h`, `Public/Elements/ControlFlow/PCGBranch.h`, `PCGSwitch.h`, `Public/Data/PCGDifferenceData.h`, `PCGUnionData.h`, `PCGIntersectionData.h`, `Public/MeshSelectors/*.h`, `Public/InstanceDataPackers/PCGInstanceDataPackerByAttribute.h`, `Public/Helpers/PCGWorldQueryHelpers.h`, `Public/PCGCommon.h`; `Engine/Plugins/PCGInterops/PCGGeometryScriptInterop/Source/PCGGeometryScriptInterop/Public/Elements/PCGMeshSampler.h` | Node settings fields, enum values and defaults, rewritten as plain C structs (our names, host units, ages_space axes) | `native/systems/pcg/epic/include/ages/ages_pcg_nodes.h` (**derived, EULA**) |
| `Public/PCGPointArray.h`, `Public/Data/PCGBasePointData.h`, `PCGPointArrayData.h`, `Private/Data/PCGBasePointData.cpp`, `Public/Metadata/*` (metadata, selectors, accessors), `Public/Helpers/PCGHelpers.h`, `Private/Helpers/PCGHelpers.cpp`, `Private/PCGSettings.cpp`, `Engine/Source/Runtime/Core/Public/Math/RandomStream.h`, `Private/Elements/PCGSurfaceSampler.cpp`, `PCGTransformPoints.cpp`, `PCGSelfPruning.cpp`, `PCGStaticMeshSpawner.cpp`, `Private/MeshSelectors/PCGMeshSelectorWeighted.cpp`, `Private/Data/PCGSplineStruct.cpp`, `Private/Grid/PCGLandscapeCache.cpp`, `Private/Graph/PCGGraphCompiler.cpp`, `PCGGraphExecutor.cpp`, `PCGGraphCache.cpp`, `Private/RuntimeGen/PCGRuntimeGenScheduler.cpp`, `Private/RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.cpp`, `Private/Elements/PCGSpatialNoise.cpp`, `Private/Tests/Determinism/*`; `PCGGeometryScriptInterop/Private/Elements/PCGMeshSampler.cpp` | Behaviour to port (Track B) and to replace with our own design (Track A): data model, seeds, samplers, cache keying, compile steps, scheduling | Described in `docs/systems/pcg/DESIGN.md`; ported by Track B under `native/systems/pcg/epic/` |

Our own (MIT), with no Epic code or layout: `native/systems/pcg/include/ages/ages_pcg.h`, `ages_pcg_graph.h`. Only the file list and line counts of the `PCGEditor` module were looked at, to size the editor work; the Unity editor is designed from Unity's docs, not from it. FastNoise2, named in ARCHITECTURE §8, is not used: UE's spatial noise is self-contained and is ported instead.

## Procedural generation, track A (runtime), 2026-12-10

`native/systems/pcg/src/`, `native/systems/pcg/tests/runtime/`, `native/systems/pcg/tests/graph_builder.hpp` and the system's `CMakeLists.txt` are our own (MIT). **No Unreal Engine source was read for this track and no outside source was used**: it was written from the contract headers, `docs/systems/pcg/DESIGN.md`, `docs/ARCHITECTURE.md` and general knowledge (FNV-1a, binary heaps, LRU caches, topological sorting). Anything ported from Unreal Engine reaches this code only through the DESIGN §12 boundary and lives under `epic/` (track B).

## Procedural generation, track B (nodes), 2026-12-10

Ported from Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (EULA, `LICENSE-UnrealEngine-EULA.md`). Our paths are under `native/systems/pcg/`; UE paths are under `Engine/Plugins/PCG/Source/PCG/{Public,Private}/` unless marked Core (`Engine/Source/Runtime/Core/Public/`). Every file lists its originals in its header. Throughout: no UObjects, engine containers or names, host units and `ages_space` axes. `math/trig.hpp` and the tests in `tests/nodes/` are our own (MIT); the tests that check ported formulas (`epic/tests/points.cpp`, `random_golden.cpp`, `selectors.cpp`) are derived and carry the derived-file header.

| Our file | UE source | What changed |
|---|---|---|
| `epic/include/ages/ages_pcg_nodes.h` | see the procedural graph lead's section | unchanged by this track |
| `epic/random/random.hpp` | Core `Math/RandomStream.h`; PCG `Helpers/PCGHelpers.{h,cpp}`, `PCGSettings.cpp`, `PCGCommon.h` | same generator and seed combination; position seeds quantised in host units |
| `epic/data/math.{hpp,cpp}` | Core `Math/{Vector,Quat,Rotator,RotationTranslationMatrix,TransformVectorized,Box,UnrealMathUtility}.h` | the parts the nodes use, in a canonical right/forward/up frame mapped to `ages_space` |
| `epic/data/point_array.{hpp,cpp}` | `PCGPointArray.h`, `Data/PCGBasePointData.{h,cpp}`, `Data/PCGPointArrayData.h`, `Helpers/PCGPointHelpers.h` | plain columns with host allocation |
| `epic/data/point_index.{hpp,cpp}` | `Data/PCGBasePointData.cpp` (octree queries) | own spatial hash instead of the engine octree |
| `epic/data/attributes.{hpp,cpp}, selector.{hpp,cpp}` | `Metadata/PCGMetadata*.h`, `Metadata/Accessors/*`, `PCGAttributePropertySelector.h` | typed columns without the metadata entry tree |
| `epic/data/data.{hpp,cpp}, registry.cpp` | `PCGData.cpp`, `Data/PCG{Spatial,BasePoint,Param,Spline,Landscape,Volume,Primitive,Union,Intersection,Difference,Projection}Data.*`, `Grid/PCGLandscapeCache.cpp` | plain structs and a function table; built from host source descriptors |
| `epic/data/spatial.{hpp,cpp}` | `Data/PCG{Spatial,BasePoint,Landscape,Spline,Volume,Union,Intersection,Difference,Projection}Data.cpp`, `PCGSplineStruct.cpp`, `Grid/PCGLandscapeCache.cpp` | sampling, projection and discretisation without UObjects; arc length by quadrature |
| `epic/sched/priority.{hpp,cpp}` | `RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.cpp` | plain function behind the runtime's priority hook |
| `epic/nodes/common.{hpp,cpp}` | `Elements/PCGPointOperationElementBase.h`, `PCGTimeSlicedElementBase.h`, `PCGContext.h`, `PCGElement.cpp`, `PCGSettings.cpp` | task phases and slices of the AGES runtime |
| `epic/nodes/registry.cpp` | `PCGSettings.cpp`, `Helpers/PCGSettingsHelpers.cpp` | parameter overrides by field offset |
| `epic/nodes/io_nodes.cpp, merge.hpp` | `Elements/PCG{CreatePoints,CreatePointsGrid,MergeElement,DataFromActor,UserParameterGet,Reroute}*`, `PCGInputOutputSettings.cpp`, `Helpers/PCGHelpers.cpp` | sources and parameters come from the host instead of actors |
| `epic/nodes/surface_sampler.cpp` | `Elements/PCGSurfaceSampler.{h,cpp}` | host surfaces sampled through ray queries |
| `epic/nodes/point_ops.cpp, epic/noise/noise.{hpp,cpp}` | `Elements/PCG{TransformPoints,DensityFilter,SelfPruning,SpatialNoise}.*` | host units; deterministic trigonometry |
| `epic/nodes/point_mods.cpp` | `Elements/PCG{DensityRemapElement,BoundsModifier,PointExtentsModifier,NormalToDensity,SelectPoints,MutateSeed,GenerateSeedElement,AttributeNoise}.*` | select points keeps the points of very small ratios; string seeds use FNV instead of the engine hash |
| `epic/nodes/point_pairs.cpp` | `Elements/PCG{CopyPoints,Distance}.*` | CPU path only (match-based-on-attribute is GPU only upstream) |
| `epic/nodes/spawners.cpp` | `Elements/PCG{StaticMeshSpawner,DebugElement}.cpp`, `MeshSelectors/PCGMeshSelector{Weighted,ByAttribute,WeightedByCategory}.cpp`, `InstanceDataPackers/*` | emits instance and prefab batches for the host |
| `epic/nodes/spatial_ops.cpp` | `Elements/PCG{DifferenceElement,UnionElement,InnerIntersectionElement,ProjectionElement}.cpp`, `Data/PCGDifferenceData.cpp` | keeps source order for zero-density points |
| `epic/nodes/volume_mesh_sampler.cpp` | `Elements/PCGVolumeSampler.cpp`; `Engine/Plugins/PCGInterops/PCGGeometryScriptInterop/Source/PCGGeometryScriptInterop/Private/Elements/PCGMeshSampler.cpp` | mesh sampler is one point per triangle or per vertex only, uv0 only |
| `epic/nodes/attribute_nodes.cpp` | `Elements/PCG{AttributeFilter,CreateAttribute}.*`, `Metadata/PCGMetadataAttributeTraits.h` | typed columns instead of accessors |
| `epic/nodes/maths_nodes.cpp` | `Elements/Metadata/PCG{MetadataMathsOpElement,MetadataOpElementBase}.cpp`, `PCGMetadataMaths.inl`, `Metadata/PCGMetadataAttributeTraits.h` | deterministic maths; one output per node |
| `epic/nodes/tag_flow_nodes.cpp` | `Elements/PCG{AddTag,FilterByTag}.cpp`, `Elements/ControlFlow/PCG{Branch,Switch}.cpp`, `Helpers/PCGHelpers.cpp` | switch selects by integer or string only |
| `epic/nodes/spline_sampler.cpp` | `Elements/PCGSplineSampler.{h,cpp}`, `Data/PCGSplineData.cpp`, `PCGPolyLineData.cpp` | own half-plane Voronoi for the interior medial axis; unbounded off also clips to the cell |
| `epic/nodes/world_raycast.cpp` | `Elements/PCG{WorldRaycast,WorldQuery}.*`, `Helpers/PCGWorldQueryHelpers.cpp`, `Data/PCGWorldData.cpp` | line traces answered by the host; no shapes, object filters or extra hit attributes; end points read from the input points; the world ray hit surface can only be sampled by host queries |

## Procedural generation, track C (Unity runtime), 2026-12-10

`Packages/com.twest.ages.pcg/` (except Track D's `Editor/` and the `EpicDerived/` folders), `Assets/AgesPcgSample/` and the PCG extension of `scripts/gen_bindings.py` are our own (MIT). **No Unreal Engine source was read for this track.** `Runtime/EpicDerived/` is under the Unreal Engine EULA only: `Generated/AgesPcgNodes.g.cs` is the mechanical translation of `ages_pcg_nodes.h`, and `NodeCatalog.cs` restates that header's pin labels and defaults in metres with Y up.

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API and the Burst, Collections, Mathematics and Splines 2.9.2 packages shipped with the editor (read for API behaviour only) | Unity licence | `BatchRendererGroup`, `Graphics.RenderMeshInstanced`, `RaycastCommand`, `TerrainData`/`TerrainCallbacks`, `SplineContainer` (Bezier knots converted to Hermite), `Mesh.AcquireReadOnlyMeshData`, jobs and `SharedStatic` |
| FNV-1a (public domain) | Public domain | Default node seeds and name ids |

## Procedural generation, track D (Unity editor), 2026-12-10

`Packages/com.twest.ages.pcg/Editor/` outside `EpicDerived/`, `Tests/Editor/EditorValidators/`, `ForestGraphAsset.cs` in the forest sample, `scripts/gen_pcg_nodes.py` and the icons are our own (MIT). **No Unreal Engine source was read for this track**, `PCGEditor` included. `Editor/EpicDerived/Nodes/` is under the Unreal Engine EULA only: the node classes encode the node settings of `native/systems/pcg/epic/include/ages/ages_pcg_nodes.h` (`*.g.cs` generated from it by `gen_pcg_nodes.py`, with the hand-written `Custom*.cs`, `SpawnerEntries.cs` and `overrides.json` beside them).

| Source | Licence / status | What we took |
|---|---|---|
| Graph Toolkit guidance and references shipped with Unity's `build-gtk` skill (graph API, pitfalls, runtime and visualization) | Unity licence | How to use the public `Unity.GraphToolkit.Editor` API |
| API documentation (`UnityEditor.GraphToolkitModule.xml`) and public member signatures of the Unity 6000.7 editor assemblies | Unity licence (read for API behaviour only) | `Graph`, `Node`, `NodeView<T>`, `GraphLogger`, `GraphDatabase`, `GraphVisualization`, toolbar elements and context menus; `ScriptedImporter`, overlays, drag-and-drop handlers |

## Audio graph track D (Unity package, audio shim, graph editor), 2026-12-10

**This track read no Unreal Engine source.** All of its code (`Packages/com.twest.ages.audiograph/**`, `scripts/build_ag_shim.sh`, `Assets/AgesSamples/AudioGraph/**`) is AGES's own, under MIT. The package carries the EULA notices because the library it loads is EULA-covered.

| Source | Licence / status | What we took |
|---|---|---|
| Unity Native Audio Plugin SDK, https://github.com/Unity-Technologies/NativeAudioPlugins, commit `bc7893edbba4c8a592777e590e34f21a11d762b4` | MIT | `AudioPluginInterface.h` and its licence, unmodified, in `Packages/com.twest.ages.audiograph/Native~/third_party/unity/`. |

## Post-processing extras (`post`), lead, 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Read from a local copy. The renderer and shader files below were read later, from the same commit.

| AGES file | Engine source | What changed |
|---|---|---|
| `native/systems/post/epic/post_defaults.cpp` (derived, EULA only) | `Engine/Source/Runtime/Engine/Private/Scene.cpp`, `Classes/Engine/Scene.h`, `Private/SceneView.cpp` | Default values and clamp ranges of the exposure, local exposure, depth of field, convolution bloom and lens flare settings, in our own structs; cm to m; bounds marked "ours" added |
| `native/systems/post/epic/post_exposure.cpp`, `post_epic.hpp` (derived, EULA only) | `Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessEyeAdaptation.cpp`, `Engine/Shaders/Private/PostProcessHistogramCommon.ush` | Manual exposure, adaptation parameters and the local-exposure contrast function; console variables fixed at their defaults; our structs |
| `native/systems/post/epic/post_lens.cpp` (derived, EULA only) | `Engine/Source/Runtime/Renderer/Private/PostProcess/DiaphragmDOFUtils.cpp`, `DiaphragmDOF.cpp`, `PostProcessLensFlares.cpp` | Circle-of-confusion and aperture models in metres and millimetres; depth-of-field and lens-flare enable rules; aperture table size; lens-flare ghost scale and colour |
| `Packages/com.twest.ages.post/Shaders/EpicDerived/AgesPostExposureCommon.hlsl` (derived, EULA only) | `Engine/Shaders/Private/PostProcessHistogramCommon.ush`, `PostProcessHistogram.usf`, `PostProcessEyeAdaptation.usf` | Bucket weights, average luminance and adaptation over our constant block and a uint histogram |
| `native/systems/post/epic/post_bloom.cpp` (derived, EULA only) | `Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessFFTBloom.cpp` | Frequency-domain image size (kernel padding, power-of-two rounding) with an integer divisor and a quality limit |
| `Packages/com.twest.ages.post/Shaders/EpicDerived/AgesPostLensFlares.hlsl` (derived, EULA only) | `Engine/Shaders/Private/PostProcessLensFlares.usf`, `PostProcessCommon.ush`, `Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessLensFlares.cpp` | Aperture blur and ghost composite for URP: one procedural draw per pass, computed round aperture |
| `Packages/com.twest.ages.post/Shaders/EpicDerived/AgesPostDofGather.hlsl` (derived, EULA only) | `Engine/Shaders/Private/DiaphragmDOF/DOFGatherPass.usf`, `DOFGatherKernel.ush`, `DOFGatherAccumulator.ush`, `DOFGatherCommon.ush`, `DOFGatherTileSuggest.ush`, `DOFBokehLUT.usf`, `DOFVignetteCommon.ush`, `DOFHybridScatterVertexShader.usf`, `DOFHybridScatterCompilation.ush` | Depth of field gather kernels, layer accumulators, aperture tables, Petzval swirl, scatter selection and barrel visibility for URP; one layer per call, constant sampling density, no mip loading |
| `Packages/com.twest.ages.post/Shaders/EpicDerived/AgesPostLocalExposure.hlsl` (derived, EULA only) | `Engine/Shaders/Private/PostProcessHistogramCommon.ush`, `PostProcessHistogram.usf`, `PostProcessLocalExposure.usf` | Bilateral grid, base layer and contrast curve over structured buffers; our own Gaussian and block average |

Also read for facts only (nothing ported): `Engine/Source/Runtime/Renderer/Private/SceneRendering.cpp` (when local exposure is enabled).

**Directory listing:** before the files were read, file names and sizes under `Renderer/Private/PostProcess` and the post folders of `Shaders/Private` were listed through GitHub's GraphQL API. No file contents were fetched that way.

## Materials port (`docs/systems/materials/`), 2026-12-11

Read under the EULA, Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Nothing has been built or run yet.

| File | Derived? | UE source (under `Engine/`) | What was taken / changed |
|---|---|---|---|
| `Packages/com.twest.ages.materials/Shaders/EpicDerived/ages_mat_brdf_terms.hlsl` | **Yes** (EULA only) | `Shaders/Private/BRDF.ush`, `ShadingCommon.ush` | GGX D (isotropic, anisotropic), joint Smith visibility, Schlick, anisotropy helpers, Lazarov environment BRDF, Charlie D, Ashikhmin visibility, IOR and specular to F0. Renamed, float, no engine textures or view state |
| `…/Shaders/EpicDerived/ages_mat_layering_terms.hlsl` | **Yes** (EULA only) | `Shaders/Private/ShadingCommon.ush`, `ParticipatingMediaCommon.ush`, `Substrate/Substrate.ush` | Vertical-layering coverage, coverage-weighted normal mix, Beer-Lambert slab transmittance (metres) |
| `…/Shaders/EpicDerived/ages_mat_coat_blend.hlsl` | **Yes** (EULA only) | `Shaders/Private/Substrate/Substrate.ush` | Vertical layering parameter blending and the refracted view angle; on our layer struct, no F90 baking, profiles, glints or haziness |
| `…/Shaders/EpicDerived/ages_mat_thinfilm.hlsl` | **Yes** (EULA only) | `Shaders/Private/ThinFilmBSDF.ush`, `Substrate/Substrate.ush` | Thin-film Fresnel and the F0/F90 fit; dielectric base, no micro-occlusion |
| `…/ShaderLibrary/**`, `native/systems/materials/src/**`, `include/**` | No (our code, MIT) | — | Our surface model, compiler and generator. The operator coverage and throughput rules follow the behaviour read in `Substrate/SubstrateTree.ush` |

## Hair (`native/systems/hair`, `com.twest.ages.hair`), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy under the EULA. Derived files carry the derived-file header and are listed here; everything else in the system and package is our own (MIT). Nothing was compiled or run.

| Derived file | Originals (`Engine/…`) |
|---|---|
| `native/systems/hair/epic/internal/ages/epic/ages_hair_epic.h` | declarations of the rows below |
| `epic/hair_defaults.cpp` | `Plugins/Runtime/HairStrands/Source/HairStrandsCore/{Public/GroomAssetPhysics.h,Private/GroomAssetPhysics.cpp}` |
| `epic/hair_sim_{mass,springs,angular,contact,forces}.cpp` | the plugin's `Shaders/Private/{DataInterfaceHairStrandsTemplate,HookeSpringMaterial,AngularSpringMaterial,StaticCollisionConstraint,StrandsExternalForce}.ush` |
| `epic/hair_sim_rods.cpp` | the plugin's `Shaders/Private/CosseratRodMaterial.ush`, `DataInterfaceHairStrandsTemplate.ush` (`ComputeNodeInertia`) |
| `epic/hair_cook_decimate.cpp` | `HairStrandsCore/Private/GroomBuilder.cpp` (`FHairStrandsDecimation`), `DataInterfaceHairStrandsTemplate.ush` (`SmoothNodePosition`), `Source/Runtime/Core/Public/Math/RandomStream.h` |
| `epic/hair_cook_guides.cpp` | `GroomBuilder.cpp` (`ComputeSimpleMetric`, `SelectFinalGuides`) |
| `Packages/com.twest.ages.hair/Shaders/EpicDerived/ages_hair_bsdf.hlsl` | `Shaders/Private/HairBsdf.ush`, `HairShadingCommon.ush` |
| `Shaders/EpicDerived/ages_hair_interpolate.hlsl` | `HairStrands/Shaders/Private/HairStrands/HairStrandsInterpolation.usf` (approach, over our own records) |

| Other source | Licence | What we took |
|---|---|---|
| Closest point on a triangle by Voronoi regions (textbook method) | — | `src/hair_cook_binding.cpp` |
| The public `.hair` strand file format | — | `Editor/HairFileImporter.cs`, our own reader |

## Terrain port lead (design and contracts, `docs/systems/terrain/`), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository: parts of the `Landscape` and `Foliage` modules, the landscape shaders and `Core/Public/Math/RandomStream.h`. The port map, and what could not be checked (§14), is in `docs/systems/terrain/DESIGN.md`.

| File | Derived? | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|---|
| `native/systems/terrain/include/ages/ages_terrain.h` | **No** (our code, MIT) | — | Our own C ABI. Setting names and defaults *describe* UE's landscape, grass and foliage properties; no code or layout was copied. |
| `native/systems/terrain/epic/internal/ages/epic/ages_terrain_epic.h` | **Yes** (EULA only) | The files listed in its header | Declarations only: C functions and POD structs for the CPU algorithms to port, without engine types. |

## Terrain track A (native `ages_terrain` core), 2026-12-11

Written by the lead. **Not compiled or tested.** Derived code is only in `native/systems/terrain/epic/` (EULA only); `src/` is AGES's own code (MIT).

| Ported file (`native/systems/terrain/epic/`) | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `terrain_data.cpp` | `Landscape/Public/LandscapeDataAccess.h`, `Landscape/Private/LandscapeEdit.cpp` (heightmap mips, dominant layer, normals), `LandscapeEditInterface.cpp` (face normals) | Plain C interface over tight planes; heights scaled by a per-asset step; no engine textures or editor data. |
| `terrain_lod.cpp` | `Landscape/Private/LandscapeRender.cpp` (LOD screen ratios, `ComputeLODFromScreenSize`) | Plain settings struct; our own deterministic logarithm. The screen-radius formula was checked against `Engine/Private/SceneManagement.cpp` (perspective views only). |

## Terrain track B (grass and foliage), 2026-12-11

Written by the lead. **Not compiled or tested.** Derived code is only in `native/systems/terrain/epic/` (EULA only); `src/` is AGES's own code (MIT).

| Ported file (`native/systems/terrain/epic/`) | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `terrain_random.cpp` | `Core/Public/Math/RandomStream.h` | C functions over a plain seed. |
| `terrain_grass.cpp` | `Landscape/Private/LandscapeGrass.cpp` (builder, weight sampling, scale rules, layout), `Landscape/Classes/LandscapeGrassType.h` | Weights from a painted layer plane; caller buffers; no cluster tree or engine tasks. UE's order of random draws is kept. |
| `terrain_foliage.cpp` | `Foliage/Private/ProceduralFoliageTile.cpp`, `ProceduralFoliageInstance.cpp`, `ProceduralFoliageBroadphase.cpp`, `ProceduralFoliageSpawner.cpp`, `ProceduralFoliageComponent.cpp`, `InstancedFoliage.cpp` (ageing and scale) | Plain structs; our own grid broadphase; instances iterate in creation order; eight-sample curves; our own deterministic logarithm. |

## Terrain track C (glue and tests), 2026-12-11

Written by the lead. `CMakeLists.txt`, the ctests, the CLI scenario: AGES's own code (MIT). No UE source was used. **Nothing was built or run.**

## Terrain track D (Unity package `com.twest.ages.terrain`), 2026-12-11

Written by the lead. **Not compiled or tested.** Runtime, Editor, Tests and `Shaders/Unity/` are AGES's own code (MIT). Derived (EULA only):

| File (`Shaders/EpicDerived/`) | UE source | What changed |
|---|---|---|
| `ages_terrain_morph.hlsl` | `Engine/Shaders/Private/LandscapeVertexFactory.ush` | Vertex LOD morph rewritten as plain HLSL functions for URP. |
| `ages_terrain_layer_blend.hlsl` | `Engine/Source/Runtime/Landscape/Private/Materials/MaterialExpressionLandscapeLayerBlend.cpp` | The blend rules as an HLSL function instead of material graph code. |
## Screen-space lighting (`sslight`), lead and track A, 2026-12-11

UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Derived code is in `native/systems/sslight/epic/` only (EULA only). `include/`, `src/` and `tests/` are our own (MIT). Not compiled yet.

| UE path (under `Engine/`) | AGES file | What changed |
|---|---|---|
| `Source/Runtime/Engine/Private/Scene.cpp`, `Classes/Engine/{Scene,SubsurfaceProfile}.h` | `epic/sslight_defaults.c` | Defaults and clamps only; cm to m |
| `Source/Runtime/Renderer/Private/CompositionLighting/PostProcessAmbientOcclusion.cpp` | `epic/sslight_gtao.c` | `GetGTAOShaderParameters` as a pure function; console variables become arguments |
| `Source/Runtime/Renderer/Private/ScreenSpaceRayTracing.cpp`, `Shaders/Private/SSRT/SSRTReflections.usf` | `epic/sslight_ssr.c` | Quality tiers, roughness mask scale, frame random |
| `Source/Runtime/Renderer/Private/Shadows/bend_sss_cpu.h` (Apache-2.0, Sony Interactive Entertainment) | `epic/sslight_shadows_bend.c` | C instead of C++, our output struct, dispatch bound check, light coordinate limited |
| `Source/Runtime/Engine/Private/Rendering/{BurleyNormalizedSSS,SubsurfaceProfile}.cpp`, `Classes/Engine/SubsurfaceScatteringMath.h` | `epic/sslight_sss.c` | C; float table with UE's encodings instead of 16-bit unorm; the legacy separable upgrade path is not ported |
| `Shaders/Private/bend_sss_gpu.ush` (`ComputeWavefrontExtents`, Apache-2.0) | `epic/sslight_shadows_bend_extents.c` | Pixel placement only, in C, for the coverage test |

Third-party `.tps` read: `Source/Runtime/Renderer/Private/Shadows/{bend_sss_cpu,bend_sss_cpu_edit}.tps`, `Shaders/Private/{bend_sss_gpu,SeparableSSS}.tps`.

GPU kernels (track B), in `Packages/com.twest.ages.sslight/Shaders/EpicDerived/` (EULA only), same version, tag and commit. Not compiled. `ShaderLibrary/` and `Shaders/AgesSslightSsrTemporal.compute` are our own (MIT).

| UE path (under `Engine/Shaders/Private/`) | AGES file | What changed |
|---|---|---|
| `HZB.usf` | `AgesSslightHZB.compute` | One mip per dispatch; depth stored "larger is nearer" |
| `PostProcessAmbientOcclusion.usf`, GTAO entry points | `AgesSslightAO.compute` | Engine-neutral bindings, runtime tap count, no Substrate or mobile, our own upsample |
| `bend_sss_gpu.ush` (Apache-2.0, Sony Interactive Entertainment) | `ages_sslight_bend.hlsl` | Depth through a binding function; wave early-out replaced and off by default |
| `ScreenSpaceShadowRayCast.ush`, `ScreenSpaceShadows.usf` | `ages_sslight_trace.hlsl`, `AgesSslightShadows.compute` | View space; one light per dispatch; no per-primitive intensity mode |
| `SSRT/{SSRTRayCast.ush,SSRTReflections.usf,SSRTTileClassification.usf}`, `BRDF.ush` (`EnvBRDFApprox`) | `AgesSslightReflections.compute` | Composite kernel; our own noise and visible-normal sampling; no water, Substrate, anisotropy or denoiser outputs |
| `SeparableSSS.ush` (BSD-style, Jimenez and Gutierrez), `PostProcessSubsurface.usf`, `SubsurfaceProfileCommon.ush` | `AgesSslightSubsurface.compute` | Compute kernels; lighting from a separate diffuse buffer; no Substrate |
| `SubsurfaceBurleyNormalized.ush`, `BurleyNormalizedSSSCommon.ush`, `PostProcessSubsurfaceCommon.ush` | `AgesSslightSubsurface.compute` (`SssBurleyCS`) | Reduced: fixed 64 samples, approximate radius root, no irradiance mips, variance adaptation or temporal accumulation |
| `TransmissionCommon.ush`, `SubsurfaceProfileCommon.ush` | `ages_sslight_transmission.hlsl` | Profile transmission lookup for materials, without a sampler |
## Dialogue (`dialog`: design, contracts, native core), 2026-12-11

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, plugin `Engine/Plugins/Experimental/CommonConversation` (96 files fetched through the GitHub REST API into a local copy; EULA, `LICENSE-UnrealEngine-EULA.md`). No `.tps` files and no third-party code in the plugin.

| UE source (under `Source/CommonConversationRuntime/`) | What we took | Where |
|---|---|---|
| `Private/ConversationInstance.cpp`, `ConversationTaskNode.cpp`, `ConversationLinkNode.cpp`, `ConversationRequirementNode.cpp`, `ConversationRegistry.cpp` (entry lookup) | The walk: start, advance, branch order, requirement merge, choice generation, linked sub-conversations, checkpoints. Differences in `docs/systems/dialog/DESIGN.md` §2.1 | `native/systems/dialog/epic/dialog_flow.cpp` (**derived, EULA**) |
| `Public/ConversationTypes.h`, `ConversationInstance.h`, `ConversationTaskNode.h`, `ConversationDatabase.h`; `Private/ConversationContext.cpp`, `ConversationMemory.cpp`, `ConversationDatabase.cpp`, `ConversationParticipantComponent.cpp`; `CommonConversationGraph/Private/ConversationCompiler.cpp` | Read to design the data model and the cook rules; our own layout, no code copied | `ages_dialog.h`, `src/dialog_internal.hpp`, DESIGN |

Our own (MIT): `ages_dialog.h`, `src/`, `tests/`, `CMakeLists.txt`.
## Crowds and lane graph (`crowd` lead, design and track A), 2026-12-11

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched into a local copy through the GitHub REST API (the module list is in `docs/systems/crowd/DESIGN.md` section 10). No `.tps` notice is in the module folders read.

| UE source (5.9.0, commit above) | What we took | Where |
|---|---|---|
| `Engine/Plugins/Runtime/ZoneGraph/Source/ZoneGraph/Private/ZoneShapeUtilities.cpp`, `ZoneGraphBuilder.cpp` | Spline lane tessellation: edge normals, mitres, lane offsets, tangents, progressions, adjacent links, lane-end connection rules | `native/systems/crowd/epic/graph/build.cpp` (**derived, EULA**) |
| `…/Private/ZoneGraphQuery.cpp` | Segment search, location along a lane, nearest point on a lane | `native/systems/crowd/epic/graph/query.cpp` (**derived, EULA**) |
| `…/Public/ZoneGraphTypes.h`, parameter and type headers of MassAI, MassCrowd, MassGameplay | Read to design the ABI; field names and defaults rewritten as our own structs | `docs/systems/crowd/`, `ages_crowd.h`, `crowd_internal.h` |

Added later the same day, from the same commit (all **derived, EULA**, under `native/systems/crowd/epic/sim/`):

| UE source (under `Engine/Plugins/`) | What we took | Where |
|---|---|---|
| `AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp` | Move-target steering, directional speed scale, arrival envelope, standing steering | `steer.cpp` |
| `…/MassNavigation/Private/MassAvoidanceProcessors.cpp` | Lane-edge, predictive and separation forces, path start/end fades, standing ghost avoidance, closest-approach functions | `avoidance.cpp` |
| `…/MassZoneGraphNavigation/Private/MassZoneGraphNavigationProcessors.cpp`, `…Fragments.cpp`, `…/MassNavigation/Public/MassNavigationUtils.h` | Mitred lane-edge segments, band widened by adjacent lanes, miter normal | `avoidance.cpp` |
| `…/MassNavigation/Private/MassSmoothOrientationProcessors.cpp`, `Public/MassNavigationUtils.h` | Heading blend and smoothing | `move.cpp` |
| `Runtime/MassGameplay/Source/MassMovement/Private/MassMovementProcessors.cpp` | Velocity integration | `move.cpp` |
| `Runtime/MassGameplay/Source/MassLOD/Public/MassLODCalculator.h` | Frustum visibility with hysteresis, distance LOD and its hysteresis rule | `lod.cpp` |
| `…/MassNavigation/Public/{Steering,Avoidance}` fragments, `MassSmoothOrientationFragments.h`, `MassMovementFragments.h` | Parameter default values | `defaults.cpp` |
| `AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationFragments.cpp`, `…Processors.cpp`; `AI/MassCrowd/…/Tasks/MassZoneGraphFindWanderTarget.cpp` | Offset clamps along a lane, stop-while-falling-behind, lane switch and wandering (restructured) | `follow.cpp` |

Not ported, our own replacements: curve flattening (segment count from the control polygon), the graph blob, the endpoint sweep. The build defaults (tolerance 5 cm, snap 2 cm, snap angle 90°) are ours except the 2 cm snap, which matches UE's connection tolerance.
## Music lead, 2026-12-11

Ported from Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (EULA, `LICENSE-UnrealEngine-EULA.md`). Our paths are under `native/systems/music/`; UE paths are under `Engine/Plugins/Runtime/Harmonix/Source/`. Not compiled yet.

| Our file | UE source | What changed |
|---|---|---|
| `epic/midi/time_maps.{hpp,cpp}` | `HarmonixMidi/Private/HarmonixMidi/{TempoMap,BarMap}.cpp`, `HarmonixMidi/Public/HarmonixMidi/{TempoMap,BarMap,MidiConstants}.h` | host memory instead of UE containers; double milliseconds; floor division before tick 0; inputs validated instead of asserted |
| `epic/midi/midi_reader.{hpp,cpp}` | `HarmonixMidi/Private/HarmonixMidi/{MidiReader,SongMapReceiver}.cpp`, `SongMapReceiver.h`, `HarmonixMidi/Public/HarmonixMidi/MidiReader.h` | one bounds-checked pass over memory; any ticks-per-quarter value; unknown meta events skipped; text kept as bytes; only the first beat, section and chord track counts |
| `epic/clock/clock.{hpp,cpp}` | `HarmonixMetasound/Private/HarmonixMetasound/DataTypes/MidiClock.cpp` | plain data and tick spans; tempo override in ticks; loop taken when the end tick is reached; transport and driving clocks left to the player |
| `epic/seq/sequencer.hpp` | `HarmonixMetasound/Private/HarmonixMetasound/Nodes/{MidiPlayerNode,StepSequencePlayerNode,MidiStreamTransposerNode}.cpp`, `MidiOps/StuckNoteGuard.cpp` | plain copyable state and a template sink; tie rule and note-off lookahead kept; step skip, octaves, velocity multiplier, blank pages and filters not ported (only parts of these sources were read) |
| `epic/sampler/dsp.hpp` | `HarmonixDsp/Private/HarmonixDsp/Modulators/{Adsr,Lfo}.cpp`, `Effects/BiquadFilter.cpp` | envelope stage machine with a quadratic curve in place of curve tables; LFO shapes; biquad designs; own sine/cosine/2^x, no libm |
| `epic/sampler/synth.cpp` | `HarmonixDsp/Private/HarmonixDsp/FusionSampler/FusionVoicePool.cpp` | only the voice stealing order is taken (priority inverted); voices, zone selection, stems and state are written to our header |
## Flesh port lead (`flesh` design, contracts, track A), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy; nothing fetched. EULA only. **Not compiled or run.** No `.tps` file under the folders ported from. The ChaosFlesh plugin and `Chaos/Deformable` were read later the same morning, from the full local source (`DESIGN.md` section 2.2).

All paths under `Engine/Source/Runtime/Experimental/`; AGES paths under `native/systems/flesh/`.

| UE source | AGES file | What changed |
|---|---|---|
| `Chaos/{Public,Private}/Chaos/XPBDCorotatedConstraints.{h,cpp}` | `epic/solver/{corotated,muscle,mat3}.cpp`, `epic/include/ages/flesh/solver.hpp` | Own 3x3 type in mathematical order, SI units, no metrics, zero guards, optional two-sided volume constraint, kinematic vertices never written |
| `ChaosCore/Public/Chaos/ImplicitQRSVD.h` (`Matrix.h` read for storage order) | `epic/solver/polar.cpp` | 3x3 polar/SVD only, float, bounded QR loop, non-finite guard |
| `Chaos/…/GraphColoring.{h,cpp}` | `epic/solver/coloring.cpp` | Four-vertex elements only, bit sets, flat result |
| `Chaos/…/SoftsEvolution.cpp`, `PerParticleDampVelocity.{h,cpp}`, `PBDSoftBodyCollisionConstraint.cpp` | `epic/solver/evolution.cpp` (substep order followed in `src/sim.cpp`) | Global damping, local damping (angular term uses omega x r), friction against a collider at rest |
| `Chaos/Public/Chaos/Math/{Poisson,Krylov}.h` | `epic/include/ages/flesh/fiber.hpp`, `epic/cook/fiber.cpp` | Serial, only the muscle's own tets, plain conjugate gradients, a basis instead of a direction |
| `Chaos/…/Deformable/MuscleActivationConstraints.cpp` | `epic/solver/muscle.cpp` (`length_based_activation`) | Linear ramp only, no activation curve |
| `Engine/Plugins/Experimental/ChaosFlesh/Source/ChaosFleshEngine/Private/ChaosFlesh/TetAndSurfaceBindings.cpp` (full local source) | `epic/cook/binding.cpp` | No search radius or orphan reparenting, brute force, offset sign and frame as the deform step wants it |
## VFX, lead (CPU kernel), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. EULA only. Under `Engine/Plugins/FX/Niagara/`. Not compiled or tested yet.

| Our file (`native/systems/vfx/epic/`) | From | Changed |
|---|---|---|
| `vfx_spawn.cpp` | `Source/Niagara/Private/Stateless/NiagaraStatelessEmitterInstance.cpp` | Plain structs; our per-loop random rolls; fixed group array with a drop counter; live-slot trimming and particle cap; no scalability states; first-loop-only delay as in the source emitter state |
| `vfx_sim.cpp` | `Shaders/Private/Stateless/` (simulation default, post-modules template, common, the modules in the file header), `Shaders/Shared/NiagaraStatelessDefinitions.h` | CPU C++; PCG4D in place of the engine's `Rand4DPCG32`; fixed 96-byte record; analytic velocity; half-extent box, own basis for axis shapes; speed-to-size mapping by speed, not speed squared; cone angle uniform between the inner and outer half angles, as the module sets it; gravity and wind are divided by the instance scale so they keep their world size; mesh size over life from the `ScaleMeshSize` module; one-roll colour blend as the distributions' uniform-random flag |

## VFX, lead (GPU kernel), 2026-12-11

Same tag and commit as the CPU kernel above. EULA only. Not compiled or tested yet.

| Our file (`Packages/com.twest.ages.vfx/Shaders/EpicDerived/`) | From | Changed |
|---|---|---|
| `ages_vfx_simulate.hlsl` | `Engine/Plugins/FX/Niagara/Shaders/Private/Stateless/` (simulation default, post-modules template, common, the modules in the file header), `Shaders/Shared/NiagaraStatelessDefinitions.h` | The HLSL twin of `vfx_sim.cpp`, with the same changes; no engine includes, macros or permutations; structured buffers; one thread per slot with an atomic append into indirect-draw arguments |

## Input mapping (`input`), 2026-12-11

`native/systems/input/epic/` is derived from Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`) and is under the Unreal Engine EULA only. Everything else of the system (`native/systems/input/src/`, `include/`, `tests/`, `Packages/com.twest.ages.input/`) is our own, MIT. UE source was read from a local copy; the Enhanced Input plugin folder was first fetched through GitHub's GraphQL API.

| Our file | Originals, under `Engine/Plugins/EnhancedInput/Source/EnhancedInput/` |
|---|---|
| `epic/input_modifiers.cpp` | `Private/InputModifiers.cpp`, `Public/InputModifiers.h`, `Private/EnhancedPlayerInput.cpp`; easing from `Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h` |
| `epic/input_triggers.cpp` | `Private/InputTriggers.cpp`, `Public/InputTriggers.h`, `Private/InputAction.cpp` |
| `epic/input_rebuild.cpp` | `Private/EnhancedInputSubsystemInterface.cpp`, `Private/EnhancedPlayerInput.cpp` |
| `epic/input_eval.cpp` | `Private/EnhancedPlayerInput.cpp`, `Private/InputAction.cpp` |
| `epic/input_profiles.cpp` | `Private/UserSettings/EnhancedInputUserSettings.cpp` |
| `epic/input_conflicts.cpp` | `Private/EnhancedInputSubsystemInterface.cpp`, `Public/InputMappingQuery.h` |
| `epic/internal/ages/epic/ages_input_epic.h` | `Public/InputActionValue.h`, `InputAction.h`, `InputTriggers.h`, `InputModifiers.h`, `EnhancedPlayerInput.h` |

## Vehicle lead (design and contracts, Wave 2), 2026-12-10

**This work read Unreal Engine source** under the EULA, for design only. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched through the GitHub API into a local copy (outside the repository). **No derived code was written**: `docs/systems/vehicle/**`, `native/systems/vehicle/include/ages/ages_vehicle.h`, `native/systems/vehicle/src/vehicle_sim.hpp`, `native/tests/headers/*vehicle*`, the `com.twest.ages.vehicles` skeleton and the one-line `gen_bindings.py` / `build.sh` mappings are AGES's own (MIT). The ABI's default values (DESIGN §4.3) are facts read from the constructors below; each track that ports code records its own files here.

| Read (under `Engine/`) | Files | Used for |
|---|---|---|
| `Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/{Public,Private}` (including `SimModule/`) | 66 | Port map, units, sim-frame assumptions, defaults, M5 scope |
| `Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesEngine` | 5 | Skipped (module boilerplate) |
| `Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/{Public,Private}` | 24 | Step order, unit conversions, input/sleep logic, constructor defaults, network state set, wheel visuals |
| `Plugins/Experimental/ChaosModularVehicle/Source/{ChaosModularVehicle,ChaosModularVehicleEngine}` | 65 | Modular drivetrain wiring (M5, read only) |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/PBDSuspensionConstraints.cpp`, `Public/Chaos/PBDSuspensionConstraints.h`, `PBDSuspensionConstraintTypes.h`, `SuspensionProperties.inl` | 4 | Hard-stop suspension constraint, handed to `phys` (M4) |

Not read: `ChaosVehiclesEditor`, `ChaosModularVehicleEditor`. No third-party code is in these modules.

## Vehicle track C (glue), 2026-12-10

No Unreal Engine files were read or ported: `native/systems/vehicle/src/`, its glue tests, the CLI scenario and `scripts/check_vehicle_frame.sh` are our own code (MIT). Read: `docs/systems/vehicle/`, `ages_vehicle.h`, `vehicle_sim.hpp`, the AGES core headers and the `sobj` plugin pattern.

## Vehicle Track A-core (ported sim maths, Wave 2), 2026-12-10

Ported from Unreal Engine 5.9.0 (`5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`) into `native/systems/vehicle/epic/core/`, under the EULA only. Source paths are under `Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/`; each file's header names its originals.

| Files in `epic/core/` | Originals |
|---|---|
| `vehicle_utility.{hpp,cpp}` | `VehicleUtility`, `VehicleSystemTemplate.h` |
| `wheel`, `suspension`, `engine`, `aerodynamics`, `thrust` (`.{hpp,cpp}`) | `WheelSystem`, `SuspensionSystem`, `EngineSystem`, `AerodynamicsSystem`, `ThrustSystem` |
| `aerofoil.{hpp,cpp}` | `AerofoilSystem` |
| `suspension_utility.{hpp,cpp}` | `SuspensionUtility` |
| `transmission.{hpp,cpp}` | `TransmissionSystem`, `TransmissionUtility` |
| `steering.{hpp,cpp}` | `SteeringSystem`, `SteeringUtility.h` |
| `arcade.hpp`, `simple_vehicle.hpp` | `ArcadeSystem.h`, `SimpleVehicle.h` |

Changes: fixed-capacity arrays, floats only, no virtuals, own maths (`src/vmath.hpp`, MIT), time measures use summed delta time, `NormalisedGraph` guards bad input, `EngineSim::RestoreEngineOmega` added, unused Thrust `Curve` and `TireSystem` dropped. Source quirks are kept and commented in the code.

### Vehicle track A, modular drivetrain (M5), 2026-12-11

Same release, tag and commit as above, under the EULA only, into `native/systems/vehicle/epic/core/modular/modular_vehicle.{hpp,cpp}`. **Not yet compiled or tested.**

| Part of the port | Originals |
|---|---|
| Module tree, processing order, local velocities and forces | `ChaosVehiclesCore` `SimModule/{SimModuleTree,SimulationModuleBase}.{h,cpp}`; the force mapping of `DeferredForcesModular.cpp` |
| Torque, engine, clutch, transmission, axle, wheel, chassis, motor, thruster, aerofoil modules | `SimModule/{TorqueSimModule,EngineModule,ClutchModule,TransmissionModule,AxleModule,WheelModule,ChassisModule,MotorModule,ThrusterModule,AerofoilModule}.{h,cpp}`; `SuspensionBaseInterface.h` |
| Suspension module (wheel load, traces) | `Engine/Plugins/Experimental/ChaosModularVehicle/Source/ChaosModularVehicleEngine/{Public,Private}/ChaosModularVehicle/SuspensionSimModule.{h,cpp}` |

Changes: one flat array of modules with parent indices and a switch on the module kind (no type registry, factories, cluster unions or virtuals); setups held by pointer; forces returned in a fixed list in the vehicle frame; own plain `Controls` struct; ground-body reaction returned to the host and not applied; floats only; guards for a zero step, radius or inertia and for a clutch without torque neighbours. Not ported: input modifiers (`ModuleInput`), blackboard, network data, animation transforms (the values they use are exposed), the suspension constraint (rigid body solver). Source quirks are kept and commented.

Owner decisions, 2026-12-11 (deliberate deviations from 5.9):

- `suspension_utility.cpp`, two springs: 5.9 gives each spring a share of the mass in proportion to its own distance from the centre of mass (900/600 kg for springs 150 cm ahead and 100 cm behind, 1500 kg). Ours balances the moments (600/900 kg).
- Default automatic shift-up speed is 4000 rpm. With 5.9's defaults it equals the engine's 4500 rpm limit, which the engine speed only approaches from below, so the car stays in first gear.
- `wheeled_simulation.cpp`: engine braking applies above 1 mm/s of forward speed instead of 5.9's 1e-8 cm/s, which at rest is float noise (the brake torque differed between host spaces).

## Vehicle track B (sim)

Derived from Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`), all under `native/systems/vehicle/epic/sim/`, under the EULA only. Paths are under `Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/`. `setup`, `vehicle_input` and `deferred_forces` have passed a clang syntax check; `wheeled_simulation`, `vehicle_sim` and the `test_sim_*` tests have **not been compiled or run**.

| Our file | Ported from | Changes and deviations |
|---|---|---|
| `deferred_forces.{hpp,cpp}` | `Private/DeferredForces.cpp`, `Public/DeferredForces.h` | Sums into one `SimForces` instead of queueing calls on a physics body; no bones or debug draw |
| `vehicle_input.{hpp,cpp}` | `Private/ChaosVehicleMovementComponent.cpp`, `Public/ChaosVehicleMovementComponent.h`, `Public/ChaosVehicleManagerAsyncCallback.h` | Plain structs and free functions; the transmission's target gear is the game-side target gear; brake-to-reverse also needs `AutoReverse` |
| `setup.{hpp,cpp}` | `Private/ChaosWheeledVehicleMovementComponent.cpp`, `Public/ChaosWheeledVehicleMovementComponent.h`, `Public/ChaosVehicleWheel.h`, `Private/ChaosVehicleWheel.cpp`, `Private/ChaosVehicleMovementComponent.cpp`, `Public/ChaosVehicleMovementComponent.h` | `Fill*Setup` from the ABI desc with its unit conversions; aerofoil offset not scaled twice; the differential only overrides driven wheels when it is defined; axles grouped by axle type and longitudinal position, not wheel class |
| `wheeled_simulation.{hpp,cpp}` | `Private/ChaosVehicleMovementComponent.cpp` (state capture, aerodynamics, aerofoils, thrusters, torque control, input), `Private/ChaosWheeledVehicleMovementComponent.cpp` (state, traces, mechanical sim, suspension, steering, friction, outputs), `Private/VehicleAnimationInstance.cpp` (wheel pose) | One plain struct, forces summed in `DeferredForces`; no constraint suspension, so the suspension force is always applied; gravity is the host vector; sprung masses use the body's centre of mass and are recomputed every awake step; target rotation also runs without torque control; external torques are handed to the wheels every step; aerofoil offsets are used as cm (only the centre-of-lift shift is scaled) |
| `vehicle_sim.cpp` (implements `src/vehicle_sim.hpp`) | `Private/ChaosVehicleMovementComponent.cpp` (`UpdateState`, `ProcessSleeping`, input assembly), `Private/ChaosWheeledVehicleMovementComponent.cpp` | The game-thread and physics-thread halves in `begin`/`queries`/`simulate`; a TELEPORTED body drops its velocity history; non-finite input is zeroed; `SimWheelDynamic::last_spring_length` (never read by the source) carries last step's longitudinal ground speed |

## envq lead (design and contracts: environment queries + perception), 2026-12-10

**This work read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched file by file through the GitHub API into a local copy (outside the repository). 145 files of `Engine/Source/Runtime/AIModule/`:

| Folder (under `Engine/Source/Runtime/AIModule/`) | Files |
|---|---|
| `Classes/EnvironmentQuery/` and `Private/EnvironmentQuery/` (with `Contexts/`, `Generators/`, `Items/`, `Tests/`); not `EQSRenderingComponent`, `EQSTestingPawn`, `EnvQueryDebugHelpers` | 87 |
| `Classes/Perception/`, `Private/Perception/` | 44 |
| `Classes/DataProviders/`, `Private/DataProviders/` | 6 |
| `Classes/AITypes.h`, `Private/AITypes.cpp`, `Classes/GenericTeamAgentInterface.h`, `Private/AIInterfaces.cpp`, `Public/AIHelpers.h`, `Private/AIHelpers.cpp`, `Classes/AISystem.h`, `AIModule.Build.cs` | 8 |

Derived code is in one file, which carries the AGES derived-file header and Epic's notices and is under the Unreal Engine EULA only:

| Ported file | UE source (under `Engine/Source/Runtime/AIModule/`) | What changed |
|---|---|---|
| `native/systems/envq/epic/include/ages/epic/ages_envq_defs.h` | `Classes/EnvironmentQuery/EnvQueryTypes.h` (run modes, status, test purpose/filter/score/cost enums, trace/shape/direction types, `FEnvTraceData`, `FEnvDirection`), `Classes/EnvironmentQuery/EnvQueryTest.h` (test settings, normalization type), `Classes/EnvironmentQuery/EnvQueryGenerator.h` and `Generators/*.h` (generator settings and defaults), `Classes/EnvironmentQuery/Tests/*.h` (test modes and defaults), `Classes/Perception/AISenseConfig*.h`, `AIPerceptionTypes.h` (sense settings, affiliation bits, notify types), `Classes/GenericTeamAgentInterface.h` (attitudes, no-team id) | Enum values kept; UObject settings re-expressed as flat C structs (`ages_envq_template_desc` with options, generators and tests by index; one generic generator and test struct with per-kind value slots); data-provider bindings become `{value, parameter name id}`; context classes become context ids; class filters become category tag ids; angles in radians; directions resolved through `ages_space`. No code copied. |

AGES's own (MIT): `native/systems/envq/include/ages/ages_envq.h`, `native/systems/envq/src/seam.hpp`, `native/tests/headers/check_envq_headers.sh`, `native/tests/headers/envq_headers_check.c`, `docs/systems/envq/**`. The work packages add their own sections below.

## envq track A (queries), 2026-12-10 and 2026-12-11

**This work read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. **Not yet built or tested**.

All ported files are under `native/systems/envq/epic/query/`, carry the AGES derived-file header and Epic's notices, and are under the Unreal Engine EULA only.

| Ported file | UE source (under `Engine/Source/Runtime/AIModule/`) | What changed |
|---|---|---|
| `types.hpp` | `Classes/EnvironmentQuery/EnvQueryTypes.h` (`FEnvQueryInstance`, `FEnvQueryItem`, `FItemIterator`), `Private/EnvironmentQuery/EnvQueryTypes.cpp` | Every item type is one plain record; the instance holds arrays reserved at run time and no pointers into engine objects. |
| `template_sort.cpp` | `Private/EnvironmentQuery/EnvQueryManager.cpp` (test order, `EnvQueryTestSort::FAllMatching`); the test constructors' `Cost` and `SetWorkOnFloatValues` | Costs and float-value flags come from the flat test description. |
| `normalize.cpp` | `Private/EnvironmentQuery/EnvQueryTest.cpp` (`NormalizeItemScores`), `EnvQueryInstance.cpp` (`NormalizeScores`, `SortScores`), `FItemIterator` and `FEnvQueryItem::operator<` in `EnvQueryTypes.h` | Own heap sort with a fixed tie order. |
| `instance.cpp` | `Private/EnvironmentQuery/EnvQueryInstance.cpp` (`ExecuteOneStep`, `StoreTestResult`, `FinalizeGeneration`, `FinalizeTest`, `FinalizeQuery`, `PickSingleItem`, `PickRandomItemOfScoreAtLeast`), `Classes/EnvironmentQuery/EnvQueryTest.h` (`CanRunAsFinalCondition`) | An item budget replaces the clock time slice; world queries are host request blocks. |
| `generators.cpp` | `Private/EnvironmentQuery/Generators/EnvQueryGenerator_{SimpleGrid,Donut,OnCircle,Cone,CurrentLocation,PathingGrid,ActorsOfClass,PerceivedActors,ProjectedPoints,Composite}.cpp`, `EnvQueryTraceHelpers.cpp` | Axes go through `ages_space`; angles in radians; navigation and collision are host requests; loops are bounded by the item reservation. |
| `tests.cpp` | `Private/EnvironmentQuery/Tests/EnvQueryTest_{Distance,Dot,Trace,Overlap,Project,Pathfinding,PathfindingBatch,Volume,GameplayTags}.cpp` | One host request per item and context value; tag queries use the AGES tags library; the host test kind is ours. |

AGES's own (MIT): `native/systems/envq/src/{plugin.cpp,world.*,templates.*,query.*,state.*,space.hpp}`, `native/systems/envq/tests/test_envq_query_core.cpp`.

## envq track C (toy world and harness), 2026-12-10
Own code only (MIT), written from the contract headers and DESIGN. No UE source read. Files: `native/systems/envq/tests/{envq_toyworld.h,envq_harness.h,envq_test_common.hpp,scenarios_envq.cpp,harness.cmake,test_envq_protocol.cpp,test_envq_space.cpp,test_envq_fuzz.cpp}`, `scripts/check_envq_axes.sh`. The ctests reuse `native/systems/sobj/tests/test_host.hpp` (own, MIT).

## envq track B (perception), 2026-12-10 and 2026-12-11

**This work read Unreal Engine source** under the EULA: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. **Not yet built or tested**.

All ported files are under `native/systems/envq/epic/perception/`.

| Ported file | UE source (under `Engine/Source/Runtime/AIModule/`) | What changed |
|---|---|---|
| `stimulus.hpp` | `Classes/Perception/AIPerceptionTypes.h`, `Private/Perception/AIPerceptionTypes.cpp` | `FAIStimulus` as a plain struct with a sense id; notify type from the sense id; affiliation test takes an attitude and the flag bits. |
| `memory.hpp`, `memory.cpp` | `Classes/Perception/AIPerceptionComponent.h`, `Private/Perception/AIPerceptionComponent.cpp` | Actors become entity ids; memory is an array in ascending id order; delegates become perception event rows; the `OnPerceptionUpdated` summary delegate is not ported. |
| `listener.hpp` | `Classes/Perception/AIPerceptionTypes.h`, `Private/Perception/AIPerceptionTypes.cpp` (`FPerceptionListener`), `Private/Perception/AISense.cpp` (config constructors) | A handle instead of the component; view point set by the host, else the body's pose; zero config fields take DESIGN §4.6 defaults in scaled centimetres. |
| `sight.hpp`, `sight.cpp` | `Classes/Perception/AISense_Sight.h`, `Private/Perception/AISense_Sight.cpp`, `Classes/Perception/AISightTargetInterface.h`, `Private/AIHelpers.cpp` (`CheckIsTargetInSightCone`) | Line of sight is one batch of host requests per update (the async trace path); a trace budget replaces the clock time slice; ages count updates; score ties broken by (listener, target); registering a known target again does not duplicate queries; `CanBeSeenFrom` becomes the host-visibility request flag. |
| `senses.hpp`, `senses.cpp` | `Private/Perception/AISense_Hearing.cpp`, `AISense_Touch.cpp`, `AISense_Damage.cpp`, `AISense_Team.cpp`, `AISense_Prediction.cpp`, `AISense_Blueprint.cpp`, `AIPerceptionSystem.cpp` (delayed stimuli) | Events are `ages_envq_sense_event` rows; the host sense is the Blueprint sense's event path only; no line-of-sight hearing. |
| (update order, in our `src/perception.cpp`) | `Private/Perception/AIPerceptionSystem.cpp` (`Tick`, `AgeStimuli`) | Order kept: aging, sight, event senses, delayed delivery, per-listener processing. Aging runs on the time accumulated from `dt`. |

## envq track D (Unity package `Packages/com.twest.ages.envq`), 2026-12-10 and 11

**This track uses code and defaults from Unreal Engine 5.9.0** (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`), under the EULA. Derived C# is only under `Runtime/EpicDerived/`; each file carries the derived-file header and Epic's notices. It works from the lead's derived header (`ages_envq_defs.h`), the generator and test settings it mirrors, and the `AGTQ` blob layout in `ages_tags_defs.h`. No UE file was fetched on 2026-12-11.

| Derived file (under `Runtime/EpicDerived/`) | UE source (under `Engine/Source/Runtime/`) | What changed |
|---|---|---|
| `QueryModel.cs` | `AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h`, `EnvQueryTest.h`, `Generators/*.h`, `Tests/*.h`; constructor defaults in the matching `Private/` files | UObject settings re-expressed as C# serializable classes; centimetres became metres; data-provider bindings became a value or a parameter name; context classes became context references. |
| `TemplateCooker.cs` | the same settings; `GameplayTags/Classes/GameplayTagContainer.h` (`FGameplayTagQuery` token stream) | Flattens the authoring model into `ages_envq_template_desc`; writes the token stream into our `AGTQ` blob. |
| `AgesSenseSettings.cs` | `AIModule/Classes/Perception/AISenseConfig*.h`, `AIPerceptionTypes.h`; `Private/Perception/AISense.cpp` | One asset for all senses; cooks `ages_envq_listener_config`. |
| `Generated/AgesEnvqDefs.g.cs` | (generated from `ages_envq_defs.h`) | Bindings of the derived header. |

Everything else in the package, `Assets/AgesSamples/EnvQuery/` and the tests are AGES's own (MIT). The icons are placeholder copies of the smart objects package's icons. No third-party code was added.

## Cloth track D (Unity package), 2026-12-11

`Packages/com.twest.ages.cloth/` outside `Runtime/EpicDerived/`, the sample and the icons are our own (MIT). `Runtime/EpicDerived/` is under the Unreal Engine EULA only: `AgesClothSettings.cs` carries the settings and defaults of `native/systems/cloth/include/ages/ages_cloth_config.h` (derived from `UChaosClothConfig`, see the header's notices), and `Generated/AgesClothConfig.g.cs` is generated from that header. No Unreal Engine source was read for this part.

| Source | Licence / status | What we took |
|---|---|---|
| Unity 6000.7 public scripting API and the Burst, Collections and Mathematics packages shipped with the editor (read for API behaviour only) | Unity licence | `SkinnedMeshRenderer`, `Mesh.SetVertexBufferData`, `TransformAccessArray` and jobs, `Cloth` (import), `Physics` overlap queries |

## Cloth component scale (Wave 2 merge), 2026-12-11

- `native/systems/cloth/epic/solver/{evolution.cpp,instance.hpp}`: solver space is unscaled component units, world = local space location + scale x particle, after 5.9's `LocalSpaceScale = 1 / SolverGeometryScale` (`ChaosClothingSimulation.cpp`, `ChaosClothingSimulationSolver.cpp`). Unlike 5.9, world gravity and wind are divided by the scale too.

## Audio modulation, analysis and gameplay audio (`ages_audiomod`), 2026-12-11

Ported from Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, under the Unreal Engine EULA only. What changed is listed in each file's header. Everything in `src/`, `tests/` and the Unity package is AGES's own (MIT). No third-party code. **Written but not compiled or run.**

| AGES file (`native/systems/audiomod/`) | UE originals |
|---|---|
| `epic/ambience/ambience.cpp` | `Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeColor.cpp`<br>`Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundScapePalette.cpp`<br>`Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeSubsystem.cpp` |
| `epic/ambience/ambience.hpp` | `Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeColor.cpp`<br>`Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundScapePalette.cpp`<br>`Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeSubsystem.cpp` |
| `epic/analysis/analysis.cpp` | `Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/MeterAnalyzer.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/YINPitchDetector.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Public/YINPitchDetector.h`<br>`Engine/Source/Runtime/SignalProcessing/Private/EnvelopeFollower.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/LoudnessAnalyzer.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/AudioChannelUtils.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h` |
| `epic/analysis/analysis.hpp` | `Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/MeterAnalyzer.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/YINPitchDetector.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Public/YINPitchDetector.h`<br>`Engine/Source/Runtime/SignalProcessing/Private/EnvelopeFollower.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/LoudnessAnalyzer.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/AudioChannelUtils.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h` |
| `epic/analysis/lkfs.cpp` | `Engine/Source/Runtime/SignalProcessing/Private/LKFSAnalyzer.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/LKFSUtils.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/LKFSAnalyzer.h`<br>`Engine/Source/Runtime/SignalProcessing/Private/LoudnessAnalyzer.cpp` |
| `epic/analysis/onset.cpp` | `Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/OnsetAnalyzer.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/PeakPicker.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesia/Private/OnsetNRT.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/FloatArrayMath.cpp` |
| `epic/analysis/spectrum.cpp` | `Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/SynesthesiaSpectrumAnalyzer.cpp`<br>`Engine/Plugins/Runtime/AudioSynesthesia/Source/AudioSynesthesiaCore/Private/ConstantQAnalyzer.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/ConstantQ.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Private/MelScale.cpp` |
| `epic/mod/generators.hpp` | `Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/Generators/SoundModulationLFO.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/Generators/SoundModulationADEnvelope.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/LFO.h`<br>`Engine/Source/Runtime/SignalProcessing/Private/LFO.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/Envelope.h`<br>`Engine/Source/Runtime/SignalProcessing/Private/Envelope.cpp` |
| `epic/mod/mix_value.hpp` | `Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Public/SoundModulationValue.h`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationValue.cpp` |
| `epic/mod/modulation.cpp` | `Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/AudioModulationSystem.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusMixProxy.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationPatchProxy.cpp` |
| `epic/mod/modulation.hpp` | `Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/AudioModulationSystem.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusMixProxy.cpp`<br>`Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationPatchProxy.cpp` |
| `epic/mod/parameters.hpp` | `Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationParameter.cpp`<br>`Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h` |
| `epic/mod/transform.hpp` | `Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableTransform.h`<br>`Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableTransform.cpp` |
| `epic/motor/motor.cpp` | `Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Private/AudioMotorModelComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ThrottleStateMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/BoostMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ReverseMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ResistanceMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RpmCurveMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RevLimiterMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/MotorPhysicsSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/VelocitySyncMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Public/AudioMotorSimTypes.h` |
| `epic/motor/motor.hpp` | `Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Private/AudioMotorModelComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ThrottleStateMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/BoostMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ReverseMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ResistanceMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RpmCurveMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RevLimiterMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/MotorPhysicsSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/VelocitySyncMotorSimComponent.cpp`<br>`Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Public/AudioMotorSimTypes.h` |
| `epic/table/sampler.cpp` | `Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableSampler.cpp`<br>`Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableSampler.h` |
| `epic/table/sampler.hpp` | `Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableSampler.cpp`<br>`Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableSampler.h` |
| `epic/zones/zones.cpp` | `Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeSubsystem.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeListener.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeMutator.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AttenuationVolumeComponent.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/FilterVolumeComponent.cpp` |
| `epic/zones/zones.hpp` | `Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeSubsystem.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeListener.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeMutator.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AttenuationVolumeComponent.cpp`<br>`Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/FilterVolumeComponent.cpp` |

## Face rig: lead design and track A M1 (`docs/systems/facerig/`, `native/systems/facerig/`), 2026-12-11

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Paths are under `Engine/Plugins/Animation/RigLogic/Source/`. Derived files are in `native/systems/facerig/epic/` only (Unreal Engine EULA). Built and tested 2026-12-11. No rig data of any kind was taken.

| AGES file | UE source | What changed |
|---|---|---|
| `epic/eval_controls.cpp` | `RigLogicLib/Private/riglogic/conditionaltable/ConditionalTable.cpp`, `controls/Controls.cpp` | No precomputed interval or range maps; allocation-free |
| `epic/eval_psd.cpp` | `riglogic/psdnet/PSDNetImpl.cpp`, `PSDNetFactory.cpp` | Per-corrective term lists; clamp on read |
| `epic/eval_joints.cpp` | `riglogic/joints/cpu/bpcm/`, `joints/cpu/CPUJointsEvaluator.cpp` | Blocks of 4 rows, SSE2 and scalar only, float storage; outputs stay Euler |
| `epic/eval_outputs.cpp` | `riglogic/blendshapes/BlendShapesImpl.cpp`, `animatedmaps/AnimatedMapsImpl.cpp` | Flat arrays |
| `epic/eval_twistswing.cpp` | `riglogic/joints/cpu/twistswing/TwistSwingJointsEvaluator.h`; `Public/tdm/Quat.h`, `Computations.h` (inverse, slerp), `Transforms.h` (arcsine) | Flat setup arrays; Euler output only; deterministic `ages_core` sin and atan2. No rig reaches it yet |
| `epic/eval_rbf.cpp` | `riglogic/rbf/cpu/RBFSolver.cpp`, `InterpolativeRBFSolver.cpp`, `AdditiveRBFSolver.cpp`, `CPURBFBehaviorEvaluator.h`; enum values from `Public/dna/layers/RBFBehavior.h`; which controls start at 1 from `controls/ControlsFactory.cpp` | Flat arrays shared with the blob; leading-count LODs; deterministic atan2 and our own exp; swing of a perpendicular half turn left unchanged; defaults given by the caller, not read from control names |
| `epic/rig_math.cpp` | `RigLogicLib/Public/tdm/Quat.h`, `Types.h`; `RigLogicModule/Private/AnimNode_RigLogic.cpp` (composition order) | Generic sequence composition on `ages_core` maths; change of basis into `ages_space` |
| `epic/internal/ages/epic/ages_facerig_epic.h` | `riglogic/` and `dna/` data layouts (`dna/DNA.h`) | Our own flat structs |

Read for design only, nothing copied yet: `riglogic/riglogic/RigLogicImpl.cpp` (stage order), `dna/DNA.h` and `Public/terse/` (file layout, for track B). Third party: none; the fetched folders hold no `.tps` file.

## Custom (`custom`), lead and tracks A to D, 2026-12-11

Unreal Engine **5.9.0, tag `5.9.0-release`**, fetched through the GitHub REST API into a local copy (outside the repo): `Engine/Plugins/Mutable/Source/{MutableRuntime,MutableTools,CustomizableObject}` (the rest of the source, at commit 3eff677, was added later). Unreal Engine EULA. First built and tested on 2026-12-11; `tests/vm_blob.hpp` and `epic/tests/test_demo_character.cpp` use the derived program format.

| UE source (under `Engine/Plugins/Mutable/Source/MutableRuntime/`) | Our file (under `native/systems/custom/`) | What changed |
|---|---|---|
| `Internal/MuR/Operations.h`, `Model.h` (`FProgram`) | `shared/epic/include/ages/epic/custom_program.h` | read for the op list and argument layouts; renamed, engine object ops removed, assembly ops replaced, sectioned blob |
| `Internal/MuR/Image.h`, `ImageTypes.h`, `Mesh.h`, `Layout.h`, kernel headers | `shared/epic/include/ages/epic/custom_data.hpp` | our own structure-of-arrays types and kernel signatures after UE's operations |
| `Private/MuR/Model.cpp`, `Operations.cpp` | `epic/custom_model.cpp`, `epic/internal/ages/epic/custom_inputs.inl` | adapted from the program model; written against the op layouts, without a line-by-line reading of these two files |
| `Private/MuR/CodeRunner.cpp`, `CodeRunnerBegin.cpp`, `System.cpp`, `Instance.cpp` | `epic/custom_vm.cpp`, `epic/internal/ages/epic/custom_vm.h` | scheduled-stack design, serial and resumable. First written without a line-by-line reading of these files. Then compared against `CodeRunner.cpp` (and the resize/pixel-format/layer/compose tasks in `CodeRunnerTasked.cpp`) for conditional, switch, pixel format, resize (relative, like), mipmap, swizzle, layer, compose, interpolate, plain colour, blank layout, colour ops, crop, patch, layout merge and remove-blocks, mesh morph, merge, prepare/apply layout and block extraction, and the differences found were fixed; mesh difference, format, transform, clip with mesh and remove mask (UE takes a list of masks, ours one) were compared too. The other ops, and `CodeRunnerBegin.cpp`, `System.cpp`, `Instance.cpp`, is still uncompared. Intended differences: division by zero gives 0; the new-surface id of mesh merge is handled by assembly; one mask per remove-mask op |

**Track B kernels** (`shared/epic/`), written from the files named below. Mip sizes round up and block ids on vertices are 32 bits.

| UE source (under `MutableRuntime/Private/MuR/`) | Our file | How close |
|---|---|---|
| `Image.cpp`, `OpImagePixelFormat.cpp`, `OpImageResize.cpp`, `ImageResizeUtils.cpp`, `OpImageMipmap.cpp`, `OpImageInvert.h`, `OpImageSaturate.h`, `OpImageLuminance.h`, `OpImageBinarise.h`, `OpImageColorMap.h`, `OpImageInterpolate.h`, `OpImageSwizzle.cpp`, `OpImageCrop.cpp` | `image/custom_image.cpp` | arithmetic follows UE; uncompressed formats only; resize takes UE's bilinear path for reductions under 2x and the X-then-Y filter otherwise |
| `OpImageBlend.h`, `OpImageLayer.cpp`, `OpImageCompose.cpp`, `OpImageMultiCompose.cpp`, `CodeRunnerTasked.cpp` | `image/custom_image_layer.cpp` | channel formulas follow UE, over-255 results clamped; mips of composed images are rebuilt from mip 0 |
| `OpLayoutRemoveBlocks.h` | `layout/custom_layout.cpp` | merge follows UE; pack ports `LayoutPack3` (`OpLayoutPack.cpp`) with its block reduction, priorities and strategies; differs only in returning an error where UE asserts or loops (over 256 cells wide, nothing left to reduce); not compiled |
| `OpMeshMorph.cpp`, `OpMeshApplyLayout.h`, `OpMeshExtractLayoutBlock.cpp`, `OpMeshPrepareLayout.cpp`, `Mesh.cpp` | `mesh/custom_mesh.cpp` (morph, apply, extract, prepare) | follow UE's behaviour; prepare layout ports vertex classification, the collapsed-vertex map (`Mesh.cpp`) and the UV-island repair (`GetUVIsland`); no block masks |
| `OpMeshDifference.h` | `mesh/custom_mesh.cpp` (difference) | follows UE (matched by index, changed vertices only), keeping position and normal deltas |
| `OpMeshTransform.h` | `mesh/custom_mesh.cpp` (transform) | follows UE (tangents by inverse transpose, winding kept) |
| `OpMeshMerge.cpp`, `OpMeshRemove.cpp`, `OpMeshClipWithMesh.cpp`, `OpMeshFormat.cpp` | `mesh/custom_mesh.cpp` (the rest) | **written from the operations' behaviour on our mesh type without reading these files closely**; compare before release |

The headers are treated as derived because they follow UE's operations closely. `native/systems/custom/src/` and the public headers are AGES's own (MIT).

## Ephem (celestial ephemeris and day cycle), 2026-12-11

Unreal Engine 5.9.0, release tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy. Every ported file is under `native/systems/ephem/epic/`, carries the derived-file header and Epic's notices, and is under the Unreal Engine EULA only. UE paths below are under `Engine/Plugins/` unless they start with `Engine/`. Behaviour changes are listed in `docs/systems/ephem/DESIGN.md` §1.1.

| Our file | UE files | What changed |
|---|---|---|
| `ephem_time.c`, `ephem_astro.c` | `Runtime/CelestialVault/Source/CelestialVault/{Public,Private}/CelestialMaths.*`; `.../Private/CelestialVaultDaySequenceActor.cpp` (sun, moon and planet info only) | plain C; `FDateTime` became a calendar struct; centimetre and UE-axis output replaced by host-space directions |
| `ephem_vsop87.c`, `tables/vsop87a_*.h` | `.../Private/VSOP87.cpp`, `Public/VSOP87.h`, `Public/VSOP87/*.h` | plain C; coefficient tables unchanged apart from the header |
| `ephem_color.c` | `.../Private/CelestialMaths.cpp` (`BVtoLinearColor`), `Engine/Source/Runtime/Core/Private/Math/Color.cpp` (`MakeFromColorTemperature`) | plain C |
| `ephem_dst.c` | `.../Private/DaylightSavings.cpp`, `Public/DaylightSavings.h` | southern-hemisphere range fixed |
| `ephem_sun_noaa.c`, `testdata/ephem_sun_table.h` | `Runtime/SunPosition/Source/SunPosition/Private/SunPosition.cpp` | plain elevation; test rows copied as data |
| `ephem_daycycle.c` | `Experimental/DaySequence/Source/DaySequence/Private/{DaySequenceActor,DaySequenceStaticTime,DaySequenceModifierComponent}.cpp`, `ProceduralSequences/*` (sine, sun angle, sun position) | Sequencer base left out; animated properties became float channels |
| `internal/ages/epic/ages_ephem_epic.h` | as above | C declarations |

`native/systems/ephem/include/`, `src/`, `tests/`, `Packages/com.twest.ages.ephem/` and `Assets/AgesSamples/Ephem/` are our own (MIT).

| Other source | Licence / status | What we took |
|---|---|---|
| VSOP87 theory, Bureau des Longitudes; Greg Miller's `vsop87-multilang` | public scientific data; public domain | credited (the UE plugin's code was adapted from it) |
| HYG star database | CC BY-SA 4.0 | **nothing**; no catalogue ships, the user supplies a CSV |

## Destruction (`destruct`), 2026-12-11

`native/systems/destruct/epic/` is derived from Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`) and is under the Unreal Engine EULA only. Everything else of `destruct` (`native/systems/destruct/{include,src,tests}`, `Packages/com.twest.ages.destruct/`) is our own (MIT); the 5.9 files named in DESIGN.md were also read to match behaviour there. First built and tested on 2026-12-11.

| Our file (`native/systems/destruct/`) | UE 5.9 source it derives from (under `Engine/`) |
|---|---|
| `epic/cluster_breaking.cpp` | `Source/Runtime/Experimental/Chaos/Private/Chaos/PBDRigidClustering.cpp`, `.../Private/PhysicsProxy/GeometryCollectionPhysicsProxy.cpp` (damage thresholds) |
| `epic/field_eval.cpp` | `Source/Runtime/Experimental/Chaos/Private/Field/FieldSystemNodes.cpp` |
| `epic/removal.cpp` | `Source/Runtime/Experimental/GeometryCollectionEngine/Private/GeometryCollection/GeometryCollectionEngineRemoval.cpp`, `GeometryCollectionObject.cpp` (default values) |
| `epic/fracture_radial.cpp` | `Plugins/Experimental/ChaosEditor/Source/FractureEditor/Private/FractureToolRadial.cpp`, `Source/Runtime/Core/Public/Math/Vector.h` (`FindBestAxisVectors`) |
| `epic/internal/ages/epic/ages_destruct_epic.h` | declarations for the files above |

## Distance fields, lead and track A (native core), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, under the Unreal Engine EULA. **Written without any build or test run.**

| UE path (under `Engine/`) | Our file | What changed |
|---|---|---|
| `Source/Developer/MeshUtilities/Private/MeshDistanceFieldUtilities.cpp` | `native/systems/sdf/epic/sdf_bake.cpp` | Plain C callbacks for geometry; Embree removed; host units; indirection coordinates in bricks instead of virtual UV; the two-sided expansion keeps UE's integer-truncated term |
| `Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.cpp`, `Source/Runtime/Core/Public/Math/RandomStream.h` | `native/systems/sdf/epic/sdf_sampling.cpp` | Hemisphere sample set and its random stream only; deterministic sin/cos |
| `Shaders/Private/DistanceFieldLightingShared.ush`, `MeshDistanceFieldCommon.ush` | `native/systems/sdf/epic/sdf_sampling.cpp` | CPU versions of the sparse sample (with the trilinear filter written out) and of the distance to one object |
| the files above, plus `DistanceFieldAtlas.h`, `DistanceFieldStreaming.{cpp,usf}`, `DistanceFieldObjectManagement.cpp`, `GlobalDistanceField.cpp` | `native/systems/sdf/epic/internal/ages/epic/ages_sdf_epic.h` | Declarations only; the streaming, object and global parts are not implemented yet (track B) |

The BVH (`src/bvh.{hpp,cpp}`), plugin, scene, queries, asset blob and state are AGES's own code (MIT). No third-party code. `.tps` files under the UE folders have not been checked yet.

## Distance fields, track B (streaming, global field, shaders), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, under the Unreal Engine EULA. **Written without any build or test run.** `Shaders/` is under `Packages/com.twest.ages.sdf/`.

| UE path (under `Engine/`) | Our file | What changed |
|---|---|---|
| `Source/Runtime/Renderer/Private/DistanceFieldStreaming.cpp`, `Shaders/Private/DistanceFieldStreaming.usf` | `native/systems/sdf/epic/sdf_streaming.cpp` | Wanted-mip rule only, run on the CPU |
| `Source/Runtime/Renderer/Private/DistanceFieldObjectManagement.cpp` | `native/systems/sdf/epic/sdf_objects.cpp` | Object record packing into `ages_sdf_gpu_object` |
| `Source/Runtime/Renderer/Private/GlobalDistanceField.cpp` | `native/systems/sdf/epic/sdf_global.cpp` | Clipmap size and extent, update frequency, smallest object, page atlas size; host units |
| `Shaders/Private/DistanceFieldLightingShared.ush`, `MeshDistanceFieldCommon.ush` | `Shaders/EpicDerived/ages_sdf_mesh.hlsl` | Affine rows; our brick atlas addressing |
| `Shaders/Private/DistanceField/GlobalDistanceFieldShared.ush`, `GlobalDistanceFieldUtils.ush` | `Shaders/EpicDerived/ages_sdf_global.hlsl` | World-anchored UVs; no coverage layer, dithering or large-world offsets |
| `Shaders/Private/DistanceField/GlobalDistanceFieldCompositeObjects.usf`, `GlobalDistanceFieldMip.usf` | `Shaders/EpicDerived/ages_sdf_composite.hlsl` | Object lists per page from the CPU; one group per page |
| `Shaders/Private/DistanceFieldShadowingShared.ush` (`ShadowRayTraceThroughCulledObjects`), `Common.ush` (`LineBoxIntersect`) | `Shaders/EpicDerived/ages_sdf_shadow.hlsl` | A plain object range; no scatter-tile path or subsurface transmission |

The atlas allocator, clipmap page table, view, bindings, upload kernels, debug kernel and `scripts/gen_sdf_hlsl.py` are AGES's own code (MIT).

## Camera system (`camera`, gameplay cameras), 2026-12-11

Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, read from a local copy. `native/systems/camera/epic/` is derived from it and is under the Unreal Engine EULA only; each file carries the derived-file header and Epic's notices. `src/`, `include/`, `tests/` and `Packages/com.twest.ages.camera/` are our own (MIT). Nothing was compiled or run when this was written. `G` = `Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras`.

The 516 camera files were first fetched with GitHub's GraphQL API (same commit); the rest of the source was read from a local copy later.

| Our file (`native/systems/camera/epic/`) | Ported from | Changes |
|---|---|---|
| `internal/ages/epic/ages_camera_epic.h`, `cam_pose.cpp`, `cam_blend.cpp`, `cam_transition.cpp`, `cam_system.cpp`, `cam_stack.cpp` | `G` `{Public,Private}/Core` (CameraPose, blend stacks, root node, transitions, context stack), `Private/Directors/PriorityQueueCameraDirector.cpp`, `Private/Nodes/Blends/*` | Plain data and functions instead of UObjects; director is a rule list; orbit blend is our own approximation; stack merging not ported |
| `cam_interp.cpp` | `G` `Private/Math/CriticalDamper.cpp`, `{Public,Private}/ValueInterpolators/*`; `Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h` (`FInterpTo`) | No leftover rewind: every caller resets each frame |
| `cam_nodes.cpp`, `cam_input.cpp` | `G` `Private/Nodes/{Common,Attach,Input}/*`, `Private/Math/CameraNodeSpaceMath.cpp` | Offsets are right/up/forward; auto rotate drives the control rotation directly (also ports `Private/Nodes/Input/AutoRotateInput2DCameraNode.cpp` and `Private/Nodes/Common/AutoFocusCameraNode.cpp`) |
| `cam_collision.cpp` | `G` `Private/Nodes/Collision/CollisionPushCameraNode.cpp` | The host does the sweep |
| `cam_framing.cpp` | `G` `Private/Nodes/Framing/{BaseFraming,DollyFraming,PanningFraming}CameraNode.cpp`, `Private/Math/CameraFramingZoneMath.cpp` | Sphere targets; 4 anticipation samples instead of 10 |
| `cam_shake.cpp` | `Engine/Source/Runtime/Engine/Private/Camera/{CameraShakeBase,CameraShakeSourceComponent,CameraAnimationHelper}.cpp`, `Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp` (`PerlinNoise1D` and its permutation table), `Engine/Plugins/Cameras/EngineCameras/Source/EngineCameras/Private/Shakes/{WaveOscillator,PerlinNoise}CameraShakePattern.cpp` | One oscillator list per shake; offsets from a seeded RNG |

Third party: none.

## Incidents

- 2026-12-10, lead: the original scaffold had **empty** folders named `EpicDerived` (in `Editor/Builder/` and `Shaders/Core/`), plus an unused empty `Shaders/` tree. They held no files and were never tracked by git. They were deleted so no folder suggests Epic-derived content. No Epic code has been seen or used.

## Rig graph VM port lead (`docs/systems/rigvm/`), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, in a local copy outside the repository. 72 RigVM and ControlRig files were first fetched at that commit through the GitHub GraphQL API; the whole tree was read from a local copy later. Files read are listed per row in `docs/systems/rigvm/DESIGN.md` §2 and in each derived file's header.

| Files | Derived from UE? | Source | Notes |
|---|---|---|---|
| `native/systems/rigvm/epic/vm.cpp` | **Yes** (EULA only) | `Plugins/Runtime/RigVM/.../RigVMCore/RigVM.cpp`, `RigVMByteCode.h` | Instruction set and execution rules over our own register file. |
| `native/systems/rigvm/epic/vm_flow.cpp` | **Yes** | `RigVMFunction_ControlFlow.cpp`, `Execution/RigVMFunction_ForLoop.cpp`, `RigVMStruct.cpp`, `RigVMDispatch_Switch.cpp` | Control-flow nodes. |
| `native/systems/rigvm/epic/units_math.cpp` | **Yes** | `RigVMFunctions/Math/` and `RigVMMathLibrary` | Maths nodes. |
| `native/systems/rigvm/epic/units_sim.cpp` | **Yes** | `RigVMFunctions/Simulation/`, `RigVMFunctions/Math/RigVMFunction_{Noise,Random}.cpp`, `RigVMMathLibrary.cpp`, `Source/Runtime/Core/Private/Math/UnrealMath.cpp` (`PerlinNoise1D`) | Accumulate, delta, Verlet, timeline, noise, random and alpha interp nodes; also `Simulation/RigVMFunction_AlphaInterp.cpp`, `Source/Runtime/Engine/Private/Animation/InputScaleBias.cpp`. |
| `native/systems/rigvm/epic/units_ik.cpp` | **Yes** | `Plugins/Animation/ControlRig/.../RigUnit_{AimBone,TwoBoneIKSimple,FABRIK,CCDIK}.cpp`, `ControlRigMathLibrary.cpp` | Aim, two-bone IK, FABRIK and CCDIK; uses `native/epic/anim/{two_bone_ik,fabrik,ccdik}.hpp`. |
| `native/systems/rigvm/{include,internal,src,tests}/`, `native/hosts/cli/scenarios_rigvm.c.pending`, `Packages/com.twest.ages.rigvm/` (C#) | No (our code, MIT) | n/a | ABI, blob formats, hierarchy store, compiler, instances, state, tests and the Unity binding. Node names and pin lists describe UE's units; no code was copied. |

## UI flow (`uiflow`): ported files

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Paths are under `Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/`. Derived code is in `native/systems/uiflow/epic/` (EULA only). Paths starting `CommonInput/` are under `Engine/Plugins/Runtime/CommonUI/Source/`. Not yet built or tested.

| UE file | AGES file | What changed |
|---|---|---|
| `CommonActivatableWidget.cpp` | `epic/flow_tree.cpp` | Activation, back handling; widgets, visibility and mapping contexts removed |
| `Widgets/CommonActivatableWidgetContainer.cpp` | `epic/flow_container.cpp` | Stack and queue containers; Slate switcher replaced by a timed transition and events |
| `Input/UIActionRouterTypes.cpp`, `Input/CommonUIActionRouterBase.cpp` | `epic/flow_tree.cpp` | Active root, leaf and input config; paint layer replaced by layer z, screen priority and activation order |
| `Input/UIActionRouterTypes.cpp`, `Input/CommonUIActionRouterBase.cpp`, `CommonUITypes.cpp` | `epic/input_bindings.cpp`, `epic/input_internal.hpp` | Routing and holds; ids instead of widgets; holds run on tick instead of key repeat; a press generated by an aborted hold counts as handled |
| `CommonInput/Private/CommonInputSubsystem.cpp`, `CommonInput/Private/CommonInputPreprocessor.cpp` | `epic/input_method.cpp` | Input type, filters, locks, thrash protection; own clock; thrash lock also ends from tick |
| `Input/CommonBoundActionBar.cpp`, `CommonUITypes.cpp` | `epic/input_action_bar.cpp` | Bar filter and a strict ordering; no widgets; the first binding in dispatch order wins a duplicate |

`epic/internal/ages/epic/ages_uiflow_epic.h` and `epic/flow_internal.hpp` declare the data model modelled on the files above and on `CommonInput` (EULA only).

## Texture graph (system "texgraph"), 2026-12-11

Ported from Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`), plugin `Engine/Plugins/TextureGraph`, into `Packages/com.twest.ages.texgraph/Shaders/EpicDerived/` (Unreal Engine EULA only). Not compiled.

| Ported file | UE original (under `Engine/Plugins/TextureGraph/Shaders/`) |
|---|---|
| `BlendModes.hlsl` | `Expressions/Expression_Blend.usf` |
| `Levels.hlsl` | `Expressions/Expression_Levels.usf` |
| `BrightnessContrast.hlsl` | `ShaderUtil.ush` (one function) |
| `DirectionalWarp.hlsl` | `Expressions/Expression_Warp.usf` |
| `EdgeDetect.hlsl` | `Expressions/Expression_EdgeDetect.usf` |
| `NormalFromHeight.hlsl` | `Expressions/Expression_NormalFromHeightMap.usf` |

Read as reference only (node set and defaults): `Source/TextureGraph/Public/Expressions/**` and the other expression shaders. Not ported because they credit or follow third-party code: `Shaders/Noise/*`, `Shaders/SignedDistanceFunction.ush`, `Shaders/ShapeMask.ush`. The native library, the other kernels, the C# binding and the tests are AGES's own (MIT).

## Nav lead (design, contracts and first sources), 2026-12-11

Derived from Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (UE EULA only). Not yet compiled.

| AGES file | UE source (`Engine/Plugins/AI/MassAI/Source/MassNavigation/`) | What changed |
|---|---|---|
| `native/systems/nav/epic/nav_avoidance.cpp` | `Private/MassAvoidanceProcessors.cpp` (moving avoidance), `Public/Avoidance/MassAvoidanceFragments.h` (parameters and defaults), `Public/MassNavigationUtils.h` (clamp, smooth step, point on segment) | Plain structs instead of fragments; metres; host ground plane; relative velocity flattened; no backward-movement prevention, pill colliders or debug drawing; neighbours chosen from a caller-provided list |
| `native/systems/nav/epic/internal/ages/epic/ages_nav_epic.h` | interfaces for the above and for steering, following and corridor | Declarations only |

| AGES file | UE source | What changed |
|---|---|---|
| `native/systems/nav/epic/nav_steering.cpp` | `Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp`, `Public/Steering/MassSteeringFragments.h` | Moving and simplified standing steering as pure functions; no speed variance, ghost or animation actions |
| `native/systems/nav/epic/nav_follow_rules.cpp` | `Engine/Source/Runtime/AIModule/Private/Navigation/PathFollowingComponent.cpp` (`HasReachedInternal`, `HasReachedCurrentTarget`, `IsBlocked`) | Plain values instead of the movement interface; up axis as a parameter; no custom link reach conditions |
| `native/systems/nav/epic/nav_corridor.cpp` | `Engine/Plugins/Runtime/NavCorridor/Source/NavCorridor/Private/NavCorridor.cpp` (`FindNearestLocationOnPath`, `AdvancePathLocation`, `ConstrainVisibility`), `Engine/Source/Runtime/AIModule/{Public/GeomUtils.h,Private/GeomUtils.cpp}` | Portals are path points with slices; host plane; centimetre maths; corridor building, pinned points and hit tests not ported |

The rest of path following and the corridor (`native/systems/nav/src/`) are our own code, including how the corridor widths are built.

Third party: Recast, Detour and DetourCrowd 1.6.0 (https://github.com/recastnavigation/recastnavigation, release `v1.6.0`), zlib licence, Copyright (c) 2009 Mikko Mononen. Vendored unmodified in `native/third_party/recastnavigation/` with its `License.txt`. UE's own modified copy of this library is not used.

## Animation graph track A (native core), 2026-12-11

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`.

| UE file | Ported into | Changes |
|---|---|---|
| `Engine/Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp` (`BlendPosesTogether`, `CreateMaskWeights`, `UpdateDesiredBoneWeight`, `BlendPosesPerBoneFilter`, `ConvertPoseToMeshRotation` and back, additive accumulators) | `native/systems/animgraph/epic/pose_blend.cpp`, `epic/internal/ages/epic/pose_blend.hpp` | Plain arrays and caller scratch; scalar paths only; no root-space or mesh-space scale blends; animcore's additive scale convention. Not compiled or tested yet. |

## Animation graph track B and bone controllers, 2026-12-11

Unreal Engine 5.9.0, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd, read from the local
checkout. Under the Unreal Engine EULA only, in `native/systems/animgraph/epic/`. **Not compiled or tested.**

| Original (`Engine/Source/Runtime/`) | Port |
|---|---|
| `Engine/Private/Animation/BlendSpace.cpp` | `blend_space.cpp` |
| `Engine/Private/Animation/BlendProfile.cpp` | `blend_profile.cpp` |
| `Engine/Private/Animation/AnimMontage.cpp` | `montage.cpp` |
| `Engine/Private/Animation/AnimSync.cpp`, `AnimSequence.cpp` | `sync.cpp` |
| `AnimationCore/Private/TwoBoneIK.cpp`, `AnimationCore/Public/TwoBoneIK.h` | `skeletal_control.cpp`, `internal/ages/epic/skeletal_control.hpp` |


## Physics-driven animation (`physanim`): lead design, track A and track B, 2026-12-11

**This step read Unreal Engine source** under the EULA and ported part of it: Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Which files were read, in part, and which are only mapped from their names is in `docs/systems/physanim/DESIGN.md` §2. **Nothing was compiled or tested.**

| Ported file (`native/systems/physanim/epic/`) | UE source (under `Engine/`) | What changed |
|---|---|---|
| `physanim_drives.cpp` | `Plugins/Animation/PhysicsControl/Source/PhysicsControl/Public/PhysicsControlHelpers.h`, `…/Private/RigidBodyWithControl.cpp` | Drive parameters, control joint, targets, kinematic targets. ABI types and `ages_phys_joint_desc` instead of Chaos settings. |
| `physanim_sim_space.cpp` | `Source/Runtime/AnimGraphRuntime/Private/BoneControllers/RigidBodyNodeShared.cpp`, `Source/Runtime/Experimental/Chaos/Private/Chaos/Evolution/PBDMinEvolution.cpp`, `RigidBodyWithControl.cpp` (gravity multiplier) | `ages_space.up` instead of Z. The solver's frame terms are returned as accelerations for `phys` body commands. |
| `physanim_pose.cpp` | `Source/Runtime/Engine/Private/PhysicsEngine/PhysAnim.cpp` (`PerformBlendPhysicsBones`) | Model space, one pass over arrays, untouched bones copied unchanged. |

`epic/internal/ages/epic/ages_physanim_epic.h` is the derived header that declares them. The contract `ages_physanim.h` and `native/systems/physanim/src/` are AGES's own code (MIT); the contract's settings follow the meaning of UE's settings. No C# was ported.

Later the same day the full 5.9.0 source was read for default values only (`ConstraintInstance.cpp`, `ConstraintTypes.cpp`, `ConstraintDrives.cpp`, `BodyInstance.cpp`, `ChaosConstraintSettings.cpp`, `PhysicsControlData.h`): the C# ragdoll asset (`com.twest.ages.physanim`, MIT) uses the same defaults for soft limits, projection and damping. No code was copied.

## Gameplay support lead (`gplay`, design and contracts), 2026-12-10 to 2026-12-11

Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`) was read for the design: `Runtime/WorldConditions`, `Experimental/GameplayTargetingSystem`, `Runtime/GameplayInteractions`, `Runtime/PropertyBindingUtils`, `Experimental/GameplayBehaviors/GameplayBehaviorsModule`, `Runtime/GameplayBehaviorSmartObjects` (all under `Engine/Plugins/`). One derived file so far, under the Unreal Engine EULA only:

| File | Original | What was taken |
|---|---|---|
| `native/systems/gplay/epic/include/ages/epic/ages_gplay_defs.h` | `WorldConditionTypes.h`, `WorldConditionQuery.h`; targeting `Tasks/*.h`; `GameplayInteractionsTypes.h` and `StateTree/*Task.h`; `PropertyBindingPath.h`, `PropertyBindingTypes.h` | enum values and the sets of task properties, re-expressed as C blob layouts. No code copied. |

`native/systems/gplay/include/ages/ages_gplay.h`, the header check and the package skeleton are our own (MIT).

## Gameplay support Track A (`gplay`: skeleton, conditions, property copies), 2026-12-11

Same tag and commit as the lead section above. Under the Unreal Engine EULA only:

| File | Original | What was taken |
|---|---|---|
| `native/systems/gplay/epic/src/cond.cpp` | `Runtime/WorldConditions`: `WorldConditionQuery.cpp` (`FWorldConditionContext::IsTrue`), `WorldConditionTypes.h` | the expression-stack evaluation, result caching and description format |
| `native/systems/gplay/epic/src/bind.cpp` | `Runtime/PropertyBindingUtils`: `PropertyBindingBindingCollection.cpp`, `PropertyBindingPath.h`, `PropertyBindingTypes.h` | the numeric promotion matrix and copy cases, over flat blocks |
| `native/systems/gplay/epic/tests/cond_expressions.cpp` | `Runtime/WorldConditions` test suite (`WorldConditionsTestSuite`) | expression test cases |
| `native/systems/gplay/epic/cli/gplay_assets.c` | the layouts of `ages_gplay_defs.h` | scenario assets (made-up content) |
| `Packages/com.twest.ages.gplay/Runtime/EpicDerived/Generated/AgesGplayDefs.g.cs` | `ages_gplay_defs.h` | generated C# of the layouts |

(`Runtime/` is under `Engine/Plugins/`.) The rest of Track A is our own (MIT). Nothing has been built or run.

## Gameplay support Tracks B, C tests and D (`gplay`), 2026-12-11

Same tag and commit as the lead section above. Under the Unreal Engine EULA only (`Plugins/` is `Engine/Plugins/`):

| File | Original | What was taken |
|---|---|---|
| `native/systems/gplay/epic/src/target_tasks.cpp` | `Plugins/Experimental/GameplayTargetingSystem`: `Tasks/TargetingSelectionTask_{AOE,Trace,SourceActor}.cpp`, `TargetingFilterTask_{ActorClass,BasicFilterTemplate,SortByDistance}.cpp`, `TargetingSortTask_Base.cpp` | selection, filter and sort rules, with host jobs in place of world queries |
| `native/systems/gplay/epic/tests/target_rules.cpp` | the same | behavior checks |
| `native/systems/gplay/epic/tests/interact_sessions.cpp` | `Plugins/Runtime/GameplayInteractions` `StateTree/*Task.cpp`; `Plugins/Experimental/GameplayBehaviors` `GameplayBehaviorSubsystem.cpp`; `Plugins/Runtime/GameplayBehaviorSmartObjects` | behavior checks for the task policies and behavior registry |
| `native/systems/gplay/epic/cli/gplay_assets.c` | the layouts of `ages_gplay_defs.h` | scenario targeting presets |
| `Packages/com.twest.ages.gplay/Runtime/EpicDerived/*.cs` | `WorldConditionTypes.h`, `WorldConditionQuery.h`; targeting `Tasks/*.h`; interaction `StateTree/*Task.h`; `PropertyBindingPath.h` | asset types and cookers with the originals' properties |
| `native/systems/gplay/epic/src/interact_rules.cpp` | `Plugins/Runtime/GameplayInteractions`: `AI/AITask_UseGameplayInteraction.cpp`, `StateTree/GameplayInteraction{ModifySlotTag,SendSlotEvent,SetSlotEnabled,SyncSlotTagState,ListenSlotEvents,FindSlot}Task.cpp`, `GameplayInteractionSyncSlotTagTransition.cpp`; `Plugins/Experimental/GameplayBehaviors`: `GameplayBehaviorSubsystem.cpp` | session flow, task policies and the behavior registry order, as a command processor |

## Water port lead (design, contracts and native core), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy, outside the repository: the Water plugin's wave, query, buoyancy and quadtree code, the experimental Buoyancy plugin's algorithms, and the water shaders. The files are named in `docs/systems/water/DESIGN.md` §2. The same lead then wrote `native/systems/water/src/` (track A).

| Path | Derived? | Notes |
|---|---|---|
| `native/systems/water/include/ages/ages_water.h` | **No** (our code, MIT) | Our own C ABI. Names, units and the bracketed defaults *describe* UE's properties (as values, converted to metres and newtons); no code or layout was copied. |
| `native/systems/water/src/` | **No** (our code, MIT) | Registry, splines, geometry, state, stepping, the pontoon weight solve. No UE code or formulas; behaviour it follows (such as choosing the body with the greatest immersion) is the one DESIGN describes. Ported formulas belong in `epic/` (track B). |


## water

Ported by the water lead from Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Every file below is under the Unreal Engine EULA only and carries the derived header. **Not compiled or run.** `W` = `Engine/Plugins/Experimental/Water/Source/Runtime`, `B` = `Engine/Plugins/Experimental/Buoyancy/Source/Runtime`.

| File in `native/systems/water/epic/` | Original | Changes |
|---|---|---|
| `water_waves.cpp` | `W/Private/GerstnerWaterWaves.cpp`, `W/Private/GerstnerWaveEvaluation.cpp`, `Engine/Source/Runtime/Core/Public/Math/RandomStream.h` | metres and the world's gravity; phase time reduced modulo 2π; no large-world tile blending; own deterministic exp/pow |
| `water_query.cpp` | `W/Private/WaterBodyComponent.cpp`, `WaterBodyTypes.cpp` | landscape becomes the host's height grid; no baked shallow water; the attenuated normal is normalised |
| `water_pontoons.cpp` | `W/Private/BuoyancyComponent.cpp`, `W/Public/BuoyancyComponentSimulation.h`, `BuoyancyTypes.h` | river forces from the simulation-path copy; downstream turn uses the true angle (upstream passes an unnormalised velocity); forces returned instead of applied |
| `water_shapes.cpp` | `B/Private/BuoyancyAlgorithms.cpp`, `B/Public/BuoyancyAlgorithms.h`, `B/Private/BuoyancySubsystem.cpp` | box and convex path only; normals oriented away from the submerged centre; no particle-volume scaling or bounds subdivision |
| `water_surface.cpp` | `W/Private/WaterQuadTree.cpp`, `W/Public/WaterQuadTree.h`, `W/Private/WaterMeshSceneProxy.cpp` | no transition materials, node pruning, occlusion culling or GPU quadtree; 2 million node limit |
## Virtual texturing track A (native `ages_vt`), 2026-12-11

**This track read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. Derived code is only in `native/systems/vt/epic/`; each file carries the AGES derived-file header and is under the Unreal Engine EULA only. Paths below are under `Engine/Source/Runtime/`. **None of this code had been compiled or run when it was written.**

| Ported file (`native/systems/vt/epic/`, and `native/epic/pagepool/` for the shared pool) | UE source | What changed |
|---|---|---|
| `native/epic/pagepool/src/pagepool.c` | `Renderer/Private/VT/TexturePagePool.{h,cpp}` | Plain C; shared by virtual textures, geometry streaming and shadow maps through a domain in each slot; per-domain minimum and cap; mappings live with the caller; owners are integer ids; storage sized at creation. The frame planner in the same file is our own code. |
| `vt_page_map.c` | `Renderer/Private/VT/TexturePageMap.{h,cpp}` | One sorted array per level; writes computed from the current state when drained; a region too large for the output is split into its children. |
| `vt_requests.c` | `Renderer/Private/VT/VirtualTextureSystem.cpp`, `UniquePageList.h`, `UniqueRequestList.h`, `VirtualTextureShared.h`, `TexturePagePool.cpp` (`EvictPages`) | One thread, one layer group, fixed-size lists; continuous updates taken in turn instead of at random. |
| `vt_residency.c` | `Renderer/Private/VT/VirtualTexturePhysicalSpace.cpp` | Values instead of console variables. |
| `vt_defaults.c` | `Engine/Private/VT/VirtualTextureScalability.cpp`, `Renderer/Private/VT/VirtualTexturePhysicalSpace.cpp` | Defaults and clamps; residency bias on by default. |
| `vt_rvt.c` | `Engine/Private/VT/RuntimeVirtualTexture.cpp`, `Engine/Classes/VT/RuntimeVirtualTexture.h`, `Renderer/Private/VT/{RuntimeVirtualTextureProducer,RuntimeVirtualTextureRender,RuntimeVirtualTextureSceneProxy,AllocatedVirtualTexture}.cpp` | The volume is three axes and three sizes in host units; dirty boxes are projected from their corners. |
| `internal/ages/epic/ages_vt_epic.h` | The files above | Declarations only. |

Everything else (`native/systems/vt/src/`, `include/`, `tests/`, `CMakeLists.txt`) is AGES's own code (MIT).

## Virtual texturing track B (shaders), 2026-12-11

**This track read Unreal Engine source** under the EULA, same tag, commit and cache as track A. Derived shader code is only in `Packages/com.twest.ages.vt/Shaders/EpicDerived/`; each file carries the AGES derived-file header and is under the Unreal Engine EULA only. Paths below are under `Engine/Shaders/Private/`. **None of this code had been compiled or run when it was written.**

| Ported file (`Shaders/EpicDerived/`) | UE source | What changed |
|---|---|---|
| `AgesVtCommon.hlsl` | `VirtualTextureCommon.ush` | One page table per texture; UV from a box in the host's space; no adaptive tables; outside the box is rejected. |
| `AgesVtSample.hlsl` | `VirtualTextureCommon.ush` | 32-bit entries; no manual trilinear; the caller handles the fallback. |
| `AgesVtFeedback.hlsl` | `VirtualTextureCommon.ush` | The word is returned instead of appended to a buffer. |
| `AgesVtPageTableUpdate.hlsl` | `PageTableUpdate.usf` | 8-byte records, one 6-vertex quad per instance. |
| `AgesVtWritePack.hlsl` | `VirtualTextureMaterial.usf`, `VirtualTextureCommon.ush`, `GammaCorrectionCommon.ush` | Functions over one surface struct; uncompressed layouts only; no BaseColor_Normal_Specular yet. |

Block compression (`VirtualTextureCompress.usf`, `BCCompressionCommon.ush`) is not ported. `ShaderLibrary/`, `scripts/gen_vt_hlsl.py` and `scripts/check_vt_shaders.sh` are AGES's own code (MIT).
## Deform lead (`deform`, mesh deformer graph), 2026-12-11

Source: Unreal Engine 5.9.0-release, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Ported files are under
`native/systems/deform/epic/` (EULA only). Nothing was compiled or run. No GPU skinning code was read.

| Our file | Engine source (under `Engine/`) |
|---|---|
| `epic/src/expr.cpp`, `ages_deform_epic.h` | `Plugins/Animation/DeformerGraph/Source/OptimusCore/{Public,Private}/OptimusExpressionEvaluator.*` |
| `epic/src/domain.cpp`, `di_signatures.cpp` | DeformerGraph value types, data domains and data interface headers (see each file's header) |
| `epic/src/compile.cpp` | `.../OptimusCore/Private/{OptimusDeformer,OptimusNodeGraph}.cpp` |
| `Packages/com.twest.ages.deform/Runtime/EpicDerived/DeformBoneSelection.cs` | `.../OptimusCore/Private/DataInterfaces/OptimusDataInterfaceSkinWeightsAsVertexMask.cpp` (selected bone expansion) |
| `epic/src/hlsl_assemble.cpp`, `epic/hlsl/kernel_common.hlsl` | `Plugins/Runtime/ComputeFramework` (kernel source assembly), `OptimusHelpers.cpp`, `OptimusNode_ComputeKernelBase.cpp` |
| `epic/src/topology.cpp` | `Source/Runtime/Engine/Private/Rendering/SkeletalMeshHalfEdgeBuffer.cpp`, `.../DataInterfaces/OptimusDataInterfaceConnectivity.cpp` |
| `epic/hlsl/di_{dupverts,connectivity,halfedge,morph,buffer}.hlsl` | `.../DeformerGraph/Shaders/Private/DataInterface*.ush`, `ComputeDataInterfaceBuffer.ush` |

## Vehicle track D (Unity binding, Wave 2), 2026-12-10

No ported files. The package's C# is our own code (MIT) over the generated binding; no Unreal Engine source was read.

## Cloth lead (design and contracts), 2026-12-10

**This work read Unreal Engine source** under the EULA. All of it is Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, fetched file by file into a local copy (outside the repository). Derived content is only in the six headers below. Each carries the AGES derived-file header and Epic's two notices, and is under the Unreal Engine EULA only. No implementation code was written. `ages_cloth.h`, `src/units.hpp`, `src/asset_view.hpp`, the header checks and the docs are AGES's own (MIT).

| Derived file | UE source (under `Engine/`) | What changed |
|---|---|---|
| `native/systems/cloth/epic/include/ages/epic/ages_cloth_config.h` | `Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothConfig.h`, `.../Private/ChaosCloth/ChaosWeightMapTarget.h`, `.../Public/ChaosCloth/ChaosClothingSimulationSolver.h` (fictitious-force model), `Source/Runtime/ClothingSystemRuntimeCommon/Public/ClothConfig.h` (mass modes), `.../PointWeightMap.h` (weight-map target numbering), `Source/Runtime/Experimental/Chaos/Public/Chaos/SoftsSimulationSpace.h`, `.../Private/Chaos/SoftsEvolution.cpp` (solver defaults) | `UChaosClothConfig` + `UChaosClothSharedSimConfig` fields as one plain C struct; booleans `uint32_t`, enums `int32_t`; lengths in host units, defaults quoted in comments; legacy migration fields dropped |
| `.../epic/include/ages/cloth/math.hpp` | `Source/Runtime/Core/Public/Math/` semantics as used by Chaos softs (`FVector3f`, `FQuat4f`, `FTransform`, `TAABB`) through `Experimental/Chaos/Public/Chaos/Core.h` | Small float value types with the same operations and conventions; no SIMD; declarations only |
| `.../ages/cloth/particles.hpp` | `Experimental/Chaos/Public/Chaos/PBDSoftsSolverParticles.h`, `SoftsSolverParticlesRange.h`, `SoftsSolverCollisionParticles.h`, `SoftsSolverCollisionParticlesRange.h`, `ParticlesRange.h`; the arrays `ChaosClothingSimulationSolver.h` adds | Per-instance SOA views instead of one global particle array with ranges |
| `.../ages/cloth/colliders.hpp` | `Experimental/Chaos/Public/Chaos/PBDSoftBodyCollisionConstraint.h`, `PerParticlePBDCollisionConstraint.h`, `PBDCollisionSpringConstraints.h`, `PBDTriangleMeshCollisions.h`, `PBDTriangleMeshIntersections.h`, `PBDSelfCollisionSphereConstraints.h`, `TaperedCapsule.h`, `TaperedCylinder.h`, `Sphere.h`, `Capsule.h`, `Box.h`, `Convex.h`, `ImplicitObjectUnion.h`; `Plugins/ChaosCloth/.../ChaosClothingSimulationCollider.cpp` | Implicit-object hierarchy → tagged `Shape`; constraint classes and rule lambdas → plain structs and free functions; deterministic self-collision contract |
| `.../ages/cloth/mesh.hpp` | `Experimental/Chaos/Public/Chaos/TriangleMesh.h`, `SegmentMesh.h`; `ClothingSystemRuntimeCommon/Public/ClothPhysicalMeshData.h`, `ClothTetherData.h`, `ClothLODData.h`, `Utils/ClothingMeshUtils.h`; `FMeshToMeshVertData` (`Runtime/Engine/Public/SkeletalMeshTypes.h`, layout as used in `ClothingMeshUtils.cpp` and `ChaosClothingSimulationMesh.cpp`); `ChaosClothingSimulationMesh.cpp` (`SkinPhysicsMesh`, `WrapDeformLOD`); `NUM_INFLUENCES_PER_VERTEX` from `ClothingMeshUtils.cpp` | Topology as cooked views; skinning matrices as 3×4; render embedding layout field for field; cook helpers allocate through the host |
| `.../ages/cloth/solver.hpp` | `Experimental/Chaos/Public/Chaos/SoftsEvolution.h`, `Private/Chaos/SoftsEvolution.cpp` (`AdvanceOneTimeStep` rule order); `Plugins/ChaosCloth/.../ChaosClothingSimulationSolver.h/.cpp`, `ChaosClothConstraints.cpp`, `ChaosClothingSimulationCloth.cpp`; `ClothingSystemRuntimeCommon/Private/ClothingSimulation.cpp` (context fields) | One soft-body group per instance; rule order written out as a phase list; `PhysicsParallelFor` → deterministic `parallel_chunks` over the host `parallel_for` |

Read for the design only (no code taken beyond the rows above): the rest of `Plugins/ChaosCloth/Source/ChaosCloth/` runtime (`ChaosClothingSimulation.cpp` incl. the `p.ChaosCloth.UseLegacyEvolution` default, `ChaosClothingSimulationConfig.cpp`, `ChaosClothingSimulationInteractor.cpp`, `ChaosClothComplexColliders.cpp`, accessory-mesh files), `ClothingSystemRuntimeCommon` and `ClothingSystemRuntimeInterface` (all files, incl. `FillDeltaSeconds`/`FillTeleportMode` and the `p.Cloth.MaxDeltaTimeTeleportMultiplier` (1.5) and `p.Cloth.MaxVelocityScale` (1.0) defaults), and the Chaos softs files listed in `docs/systems/cloth/DESIGN.md` §2.1–§2.3 (springs, bending, area, tethers, spherical, anim drive, extreme deformation, external forces, velocity field, damping, soft-body collision, planar, triangle-mesh collisions and intersections, collision springs, self-collision spheres, spatial hashes, triangle/segment meshes, graph colouring, stiffness and weight maps, `PBDEvolution`, `CollectionPropertyFacade`). No `.tps` third-party notices exist in these folders. The GPU skin cache was not read.

## Cloth Track C (mesh and cook), 2026-12-10 (work in progress)

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Files ending `.wip` are unfinished and not built. Paths on the left are under `native/systems/cloth/epic/`.

| Derived file | UE source (under `Engine/Source/Runtime/` unless noted) | What changed |
|---|---|---|
| `mesh/normals.{hpp,cpp}` | `Experimental/Chaos/Private/Chaos/TriangleMesh.cpp` | Operands swapped for the front face `cross(b - a, c - a)`; no allocation |
| `mesh/triangle_mesh.{hpp,cpp}` | `Experimental/Chaos/Private/Chaos/TriangleMesh.cpp`, `SegmentMesh.cpp` | Sorting instead of hash maps; edges stored sorted |
| `mesh/skinning.cpp.wip` | `Engine/Plugins/ChaosCloth/.../ChaosClothingSimulationMesh.cpp`, `ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp` | Asset-bone matrices, straight to solver space; inverse bind applies scale last |
| `mesh/wrap_deform.cpp.wip` | `ChaosClothingSimulationMesh.cpp` (`WrapDeformLOD`), `ClothingMeshUtils.cpp` | Barycentric-weighted normal offset; per-influence blend with the skinned vertex |
| `cook/mesh_to_mesh.cpp.wip` | `ClothingMeshUtils.cpp`, `ClothingSystemRuntimeCommon/Public/PointWeightMap.h` | Exact triangle tree; Newton cube root and cosine instead of libm; parallel over vertices |
| `cook/tethers.cpp.wip` | `ClothingSystemRuntimeCommon/Private/ClothTetherData.cpp`, `Public/ClothTetherData.h` | Dijkstra requeues on a shorter path; one best seed per island kept; each batch ordered by dynamic particle |
| `cook/masses.cpp.wip` | `Engine/Plugins/ChaosCloth/.../ChaosClothingSimulationSolver.cpp`, `ChaosClothingSimulationCloth.cpp` | Plain functions; no mass weight map |
| `cook/lod_transition.cpp.wip`, `asset_cook.cpp.wip`, `binding_cook.cpp.wip` | `ClothingSystemRuntimeCommon/Private/ClothingAsset.cpp` (`BuildLodTransitionData`), `ClothPhysicalMeshData.cpp`, `ClothLODData.cpp`, `ClothingMeshUtils.cpp` | Cooked blobs instead of engine asset objects |
| `cook/cook.hpp`, `sort.hpp`, `render_flags.hpp` | The headers of the files above; `FMeshToMeshVertData::Padding` | Cook inputs and section tags; heap sort; render flag bits |

Resumed 2026-12-11: no further Unreal Engine source was read or fetched. `src/blob_validate.cpp`, `cook_api.cpp`, `deform_api.cpp`, `host_allocator.cpp`, `blob_sections.hpp` and the `tests/cloth_{c_common,cook,mesh,fuzz}*` files are AGES's own (MIT). None of the track's `.wip` files has been compiled.

## Cloth Track A (solver), 2026-12-10 and 2026-12-11 (partial)

**This track reads Unreal Engine source** under the EULA: 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy. Files ported so far are listed below, under `native/systems/cloth/`; each carries the AGES derived-file header. Up-axis sites (DESIGN §8.2): the only one on this track's paths is default gravity. 5.9 writes -Z there: `ChaosClothingSimulationSolver.cpp:98`, `ChaosClothingSimulation.cpp:281`, `SoftsExternalForces.h:63` (`DefaultGravityZOverride`, used by `ChaosClothingSimulationCloth.cpp:44`). None of these literals is carried over: `step` takes world gravity from the item, and `config_default` fills the override with `Units::default_gravity()` (`src/context.cpp`). `PBDSphericalConstraint.cpp:322` uses `UpVector` for debug drawing only (not ported), and the 5.9 CPU spherical constraint has no zero-normal fallback axis. The two axis literals in `epic/core/math.cpp` are arbitrary fallback axes for zero input, marked `AGES-AXIS-OK`. The constraint and evolution ports of 2026-12-11 have not been compiled or run.

| AGES file | UE 5.9 original (under `Engine/`) | What changed |
| --- | --- | --- |
| `epic/core/coloring.hpp`, `graph_coloring.cpp` | `Source/Runtime/Experimental/Chaos/Public/Chaos/GraphColoring.h`, `Private/Chaos/GraphColoring.cpp` (`ComputeGraphColoringParticlesOrRange`) | Host arrays instead of `TArray`/`FColorSet`; used colours kept as bit sets per particle |
| `epic/core/config_defaults.hpp`, `.cpp` | `Plugins/ChaosCloth/Source/ChaosCloth/{Public,Private}/ChaosCloth/ChaosClothConfig.{h,cpp}` | `UObject` property defaults as assignments into `ages_cloth_config`; solver-only fields take the evolution's property defaults |
| `epic/core/math.cpp` | `Source/Runtime/Core/Public/Math/Quat.h`, `Private/Math/UnrealMath.cpp` (`Slerp_NotNormalized`), `Public/Math/TransformNonVectorized.h`, `Source/Runtime/Experimental/ChaosCore/Public/Chaos/Vector.h`, `AABB.h`, `Matrix.h` | Scalar float only; deterministic sin, cos and acos; no mirrored scale |
| `epic/solver/instance.hpp`, `.cpp` | `Source/Runtime/Experimental/Chaos/{Public/Chaos/SoftsEvolution.h,Private/Chaos/SoftsEvolution.cpp}`, `Plugins/ChaosCloth/.../ChaosClothingSimulationSolver.{h,cpp}` (`AddParticles`), `ChaosClothingSimulationCloth.h` | One instance owns one soft body's particle arrays and per-cloth state, on host memory |
| `epic/solver/parallel_chunks.cpp` | `Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp` (`PhysicsParallelFor` use) | Fixed chunks over the host `parallel_for`, same split for any worker count |
| `epic/constraints/constraints.hpp`, `.cpp` | `Source/Runtime/Experimental/Chaos/{Public,Private}/Chaos/` `PBDStiffness.h`, `PBDWeightMap.h`, `PBDSpringConstraints*`, `XPBDSpringConstraints*`, `SoftsSpring.h`, `PBDBendingConstraints*`, `XPBDBendingConstraints.cpp`, `PBDAxialSpringConstraints*`, `XPBDAxialSpringConstraints.h`, `PBDLongRangeConstraints*`, `PBDSphericalConstraint.h`, `PBDAnimDriveConstraint.*`, `PerParticleDampVelocity.h/.cpp`, `VelocityField.h/.cpp`; `Plugins/ChaosCloth/.../ChaosClothConstraints.cpp` | Plain structs instead of classes and `TFunction` rules; lookup tables rebuilt from the config each substep; graph colouring over host arrays; wind forces summed per triangle in element order; no ISPC, linear-system, pattern or anisotropic paths |
| `epic/solver/evolution.cpp` | `Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp`, `SoftsExternalForces.cpp`; `Plugins/ChaosCloth/.../ChaosClothingSimulationSolver.cpp` (`Update`, `SetReferenceVelocityScale`, `ApplyPreSimulationTransforms`), `ChaosClothingSimulationCloth.cpp` (`Update`) | One instance is the whole evolution; no allocation in a step; at dt 0 particles are carried with the reference space |
| `epic/solver/frame_rules.hpp`, `.cpp` | `Source/Runtime/ClothingSystemRuntimeCommon/Private/ClothingSimulation.cpp` (`FillDeltaSeconds`, `FillTeleportMode`), `Source/Runtime/ClothingSystemRuntimeInterface/Private/ClothingSimulationTeleportHelpers.cpp` (`CalculateClothingTeleport`) | Console variables fixed at their defaults; auto-teleport watches the asset's reference bone instead of bone 0 |

AGES's own code (MIT) in this track: `CMakeLists.txt` and the files this track wrote under `src/`, including the deterministic `cmath`.

## Cloth Track B (collision), work in progress, 2026-12-10

Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Ported into `native/systems/cloth/epic/collision/`.

| UE path (under `Engine/`) | Changes |
|---|---|
| `Source/Runtime/Experimental/Chaos/Public/Chaos/{Sphere,Capsule,TaperedCapsule,TaperedCylinder,ImplicitObjectUnion,Convex,Plane}.h`, `Source/Runtime/Experimental/ChaosCore/Public/Chaos/{AABB,CorePlane,Vector}.h`, `ChaosCore/Private/Chaos/AABB.cpp` | Signed distance, bounds and segment intersection only; float; tagged `Shape` and `switch`; convex faces built from planes and points |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/ImplicitObject.cpp` | `FindClosestIntersection` |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/{PBDSoftBodyCollisionConstraint,PBDPlanarConstraints,PerParticlePBDCollisionConstraint}.cpp` | Simple colliders only; `parallel_chunks`; debug contacts recorded serially |
| `Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/{ChaosClothingSimulationCollider,ChaosClothingSimulationSolver}.cpp` | Shape building and collider kinematics, one set per instance |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/{PBDTriangleMeshCollisions,PBDCollisionSpringConstraintsBase}.cpp`, `TriangleMesh.cpp` (`PointProximityQuery`, `EdgeIntersectionQuery`), `Public/Chaos/PBDCollisionSpringConstraints.h` | Proximity detection, spring response, edge-face intersections and local contour gradients. One uniform grid instead of the hierarchical hash; fixed slots per vertex and edge instead of locked appends; no global intersection analysis, collision layers, thickness weight map or kinematic-collider mesh |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/{PBDTriangleMeshIntersections,PBDSelfCollisionSphereConstraints}.cpp` | Same maths; sphere partners capped at 8 per vertex, nearest kept |

No up-axis site was needed so far; axis literals in these files are collider-frame and marked `AGES-AXIS-OK`.

## GI port lead (`gi`, card generation), 2026-12-11

| Source | Licence / status | What we took |
|---|---|---|
| Unreal Engine 5.9.0, commit `3eff67728f3af055923319b71972e86b39cc77bd`: `Engine/Source/Developer/MeshUtilities/Private/MeshCardRepresentationUtilities.cpp` and `MeshRepresentationCommon.cpp`, `Engine/Source/Runtime/MeshUtilitiesCommon/Public/MeshUtilitiesCommon.h`, `Engine/Source/Runtime/Core/Public/Math/RandomStream.h`, `Engine/Source/Runtime/Engine/Private/MeshCardRepresentation.cpp` | Unreal Engine EULA | Ported into `native/systems/gi/epic/src/gi_card_gen.cpp`: surfel voxelisation, surfel visibility, cluster fitting and card limiting, with the source's constants. Embree is replaced by our own BVH (`native/systems/gi/src/gi_rays.cpp`, MIT). |
| Unreal Engine 5.9.0, same commit: the surface cache files of `Engine/Source/Runtime/Renderer/Private/` (placeholder names in `docs/systems/gi/DESIGN.md` section 1) | Unreal Engine EULA | Ported into `native/systems/gi/epic/src/gi_surface_cache.cpp`: the physical page and page-bin allocator, the desired card resolution from distance, the aspect bias of the two sides, and the capture refresh budget (oldest captures first). Cards above a page use a contiguous page block (our change; no page table). |

## Many lights, lead (design, contract, native library, sampling kernels), 2026-12-11

**Read Unreal Engine source** under the EULA: 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. Part of it was fetched file by file through GitHub's API (REST, then GraphQL). Derived code is only in `native/systems/manylight/epic/` and `Packages/com.twest.ages.manylight/Shaders/EpicDerived/`, each file with the AGES derived-file header. Paths below are under `Engine/`.

| Ported file | UE source | What changed |
|---|---|---|
| `native/systems/manylight/epic/internal/ages/epic/ages_manylight_epic.h` | as the two files below | Declarations only. |
| `native/systems/manylight/epic/ml_defaults.c` | `Source/Runtime/Renderer/Private/<many-lights>/{UE many-light,MLSampling,MLResolve,MLDenoising,MLRayTracing}.cpp`, `LightGridInjection.cpp` | Console-variable defaults and clamps only; trace distances converted from cm to m. |
| `native/systems/manylight/epic/ml_setup.c` | `.../<many-lights>/ML.cpp`, `Shaders/Private/<many-lights>/MLLightPowerDelta.usf` | Sample and downsample layouts; the power history ratio moved to the CPU. |
| `.../Shaders/EpicDerived/Sampling/AgesMLSampleCommon.hlsl` | `Shaders/Private/<many-lights>/{UE many-light,MLSampling}.ush`, `StochasticLighting/StochasticLightingUpsample.ush`, `LightCulling.ush` (`SmoothFalloffMask`) | Packing, jitter and sample coordinates; our names; no volume or translucency paths. |
| `.../Sampling/AgesMLLightSampler.hlsl`, `AgesMLSampleLights.hlsl` | `Shaders/Private/<many-lights>/{MLSampling.usf,MLSampling.ush,MLLightTargetPDF.ush}` | Local lights only, URP surface through an adapter, our cell lists; no directional, textured or hair paths. |
| `.../Sampling/AgesMLLightHash.hlsl`, `AgesMLLightHistory.hlsl` | `Shaders/Private/<many-lights>/{MLVisibility.ush,MLVisibleLightHash.usf,MLFilterVisibleLightHash.usf}` | Surface (not volume) kernels; groupshared OR instead of wave operations. |
| `.../Sampling/AgesMLResolve.hlsl` | `Shaders/Private/<many-lights>/MLShading.usf` | Merged-sample weighting and confidence; our lighting evaluation; no transmission, profiles or hair. |
| `.../Sampling/AgesMLLightRay.hlsl` | `Shaders/Private/RayTracing/{RayTracingLightSampling,RayTracingSphereLight,RayTracingRectLight,RayTracingCapsuleLight}.ush`, `RectLight.ush`, `CapsuleLightSampling.ush`, `MonteCarlo.ush`, `<many-lights>/MLRayTracing.ush` | Sphere, rectangle and capsule shadow rays by solid angle; camera-relative inputs; no barn doors. |
| `.../Shaders/EpicDerived/Classify/Classification.hlsl` | `Shaders/Private/StochasticLighting/StochasticLightingTileClassification.usf`, `Shaders/Private/<many-lights>/ML.usf` | Downsample, tile mask, history reprojection; one tile type; no normal test on history. |
| `.../EpicDerived/Trace/{TraceCommon,ScreenTrace,RayQueryTrace}.hlsl` | `Shaders/Private/<many-lights>/{MLRayTracing.usf,MLRayTracing.ush,MLHardwareRayTracing.usf}`, `RayTracing/RayTracingCommon.ush`, `<gi>/ScreenTracing.ush` | Compaction, screen march with a fixed step count, inline ray query; opaque only. |
| `.../EpicDerived/Denoise/*.hlsl` | `Shaders/Private/<many-lights>/{MLDenoiser.ush,MLDenoiserTemporal.usf,MLDenoiserSpatial.usf,MLTileClassification.ush}`, `StochasticLighting/{StochasticLightingCommon,StochasticLightingUpsample}.ush`, `Quantization.ush`, `TextureSampling.ush`, `MonteCarlo.ush` | Temporal and spatial filters and upsample; no hair, front layer or debug paths. |

Not derived (AGES, MIT): the public header, `native/systems/manylight/src/`, `tests/`, the CLI scenario, check scripts, `ShaderLibrary/**`, `Shaders/Unity/**`, the C# binding. `BlueNoise.ush`, `Random.ush`, `FastMath.ush` and `Hash.ush` were not ported; the noise and the xxHash32 in `ages_manylight_random.hlsl` are written from public descriptions. Each derived file also lists its sources in its header.

## Wind port lead (design, contract and all four tracks, `docs/systems/wind/`), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local copy outside the repository. The port map in `docs/systems/wind/DESIGN.md` names the files. No SpeedTree wind code was opened. Derived code is only in `native/systems/wind/epic/`; each file carries the AGES derived-file header and is under the Unreal Engine EULA only. **Nothing here has been compiled or run yet.** Paths below are under `Engine/`; `DW/` means `Plugins/Experimental/DynamicWind/`.

| Ported file (`native/systems/wind/epic/`) | UE source | What changed |
|---|---|---|
| `wind_bone.cpp`, `internal/ages/epic/ages_wind_sim.hpp` | `DW/Shaders/DynamicWindEval.usf`; `DW/Source/DynamicWind/Private/{DynamicWindProvider,DynamicWindSkeletalData}.cpp` | One skeleton per call on the CPU; host axes and metres; quaternions only; deterministic maths. |
| `wind_forces.cpp` | `DW/Shaders/DynamicWindEval.usf` | Force bases, events and push capsules on one bone. |
| `wind_lifecycle.cpp` | `DW/Shaders/DynamicWindReconcile.usf`, `DW/Source/DynamicWind/Private/DynamicWindProvider.cpp` | Promotion, grace and fade as CPU state. |
| `wind_params.cpp` | `DW/Source/DynamicWind/Private/{DynamicWindSkeletalData,DynamicWindProvider,DynamicWindForceComponent}.cpp` and the component headers | Defaults and tuning resolution, converted to host units and radians. |
| `wind_sources.cpp` | `Source/Runtime/Engine/Private/WindDirectionalSource.cpp`, `Source/Runtime/Renderer/Private/RendererScene.cpp` (`Get*WindParameters` only), `Source/Runtime/Engine/Public/SceneProxies/WindSourceSceneProxy.h` | Weighted source accumulation in host space. |
| `wind_bake.cpp`, `internal/ages/epic/ages_wind_bake.hpp` | `DW/Source/DynamicWind/Private/DynamicWindMeshAnalyzer.cpp`, `DW/Source/DynamicWind/Public/DynamicWindSkeletalData.h` | No assemblies, authored radius profiles, occlusion rays, area fits or modal data; wood or leaf per welded connected set; writes our blob. |
| `wind_foliage.cpp`, `internal/ages/epic/ages_wind_foliage.hpp` | `Source/Runtime/Foliage/Private/{ProceduralFoliageTile,ProceduralFoliageInstance,ProceduralFoliageBroadphase,InstancedFoliage}.cpp` | Uniform grid instead of a quad tree; `ages::Rng`; simulated in the host's right/forward plane. |

Everything else is AGES's own code (MIT): `native/systems/wind/{include,src,tests}/`, `CMakeLists.txt`, `native/hosts/cli/scenarios_wind.c`, `native/tests/headers/*wind*`, `scripts/check_wind_axes.sh` and `Packages/com.twest.ages.wind/`.

## Cinematics port lead (design and contracts, `docs/systems/cine/`), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. The source tree is a local copy, outside the repository (the cine folders were first fetched through GitHub's GraphQL API; the full 5.9.0 tree was added later). Parts read and ported are listed per file below and in `docs/systems/cine/DESIGN.md` §2. No `.tps` file is in those folders.

| File | Derived? | Source | Notes |
|---|---|---|---|
| `native/systems/cine/include/ages/ages_cine.h` | **No** (our code, MIT) | — | Our own C ABI and descriptor layout. Enumerations and rules *describe* UE behaviour; no code or layout was copied. |
| `native/systems/cine/epic/internal/ages/epic/ages_cine_epic.h` | **Yes** (EULA only) | `MovieScene` curve channel, interpolation, section and sequence transform sources; `MovieSceneTracks` double blender and skeletal animation section | Declarations only, with plain structs in place of UObject types. |
| `native/systems/cine/CMakeLists.txt`, `native/tests/headers/{check_cine_headers.sh,cine_headers_check.c}`, `Packages/com.twest.ages.cine/{package.json,README.md}` | No | — | Build wiring, compile check, package skeleton. |
| `native/systems/cine/epic/cine_curve.cpp, epic/internal/cine_curve_math.hpp` | **Yes** (EULA only) | `MovieScene` `MovieSceneCurveChannelImpl.cpp`, `MovieSceneInterpolation.cpp`, `MovieSceneChannel.h`; `Engine` `CurveEvaluation.h/.cpp` | Direct evaluation instead of cached interpolations; one double frame time; NONE extrapolation yields no value. |
| `native/systems/cine/epic/cine_tangents.cpp` | **Yes** (EULA only) | `MovieSceneCurveChannelImpl.cpp` | Shipped default auto tangent mode (2) only. |
| `native/systems/cine/epic/cine_channels.cpp` | **Yes** (EULA only) | `MovieSceneBoolChannel.cpp`, `MovieSceneByteChannel.cpp`, `MovieSceneIntegerChannel.cpp` | One stepped evaluator over doubles. |
| `native/systems/cine/epic/cine_easing.cpp` | **Yes** (EULA only) | `MovieSceneEasingCurves.cpp`, `MovieSceneSection.cpp` | Built-in functions without the smoothstep shapes or custom assets. |
| `native/systems/cine/epic/cine_blend.cpp` | **Yes** (EULA only) | `MovieScenePiecewiseDoubleBlenderSystem.cpp` | Scalar form of the accumulate and combine passes. |
| `native/systems/cine/epic/cine_time.cpp` | **Yes** (EULA only) | `MovieSceneSectionTimingParameters.cpp`, `MovieSceneSubSection.cpp`, `MovieSceneTimeWarpVariantPayloads.cpp` | Linear plus loop transform; constant positive rate. |
| `native/systems/cine/epic/cine_events.cpp` | **Yes** (EULA only) | `MovieSceneEventTemplate.cpp`, `MovieSceneEventSystems.cpp` | Swept range as two positions, indices in play order. |
| `native/systems/cine/epic/cine_anim.cpp` | **Yes** (EULA only) | `MovieSceneSkeletalAnimationSection.cpp`, `MovieSceneSectionTimingParameters.cpp` | Loop is an explicit flag; reverse stays inside the used part of the clip. |
| `native/systems/cine/src/*` | No (our code, MIT) | — | Library: cook, link, players, evaluation, state, plugin table. Calls the ported maths through `ages_cine_epic.h`. |
| `Packages/com.twest.ages.cine/Runtime/*.cs`, `Editor/*` | No (our code, MIT) | — | Authoring asset, cooker, components, editor tools. |

## Volume port lead (`volume`, `docs/systems/volume/`), 2026-12-11

**This lead read Unreal Engine source** under the EULA, all of it Unreal Engine 5.9.0: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, from a local checkout outside the repository. The design, the C ABI and the native library (`native/systems/volume/`) are our own code (MIT); most of it was written before the volume sources were available. Derived code is only in the three shader files below.

| Ported file (`Packages/com.twest.ages.volume/Shaders/EpicDerived/`) | UE source (under `Engine/Shaders/Private/`) | What changed |
|---|---|---|
| `ages_volume_svt.hlsl` | `SparseVolumeTexture/SparseVolumeTextureCommon.ush` | Page table is a structured buffer with a base index per mip; mip 0 voxel coordinates; no address modes. |
| `ages_volume_raymarch.hlsl` | `HeterogeneousVolumes/HeterogeneousVolumesRayMarchingUtils.ush` | Marches in voxel space over our per-instance records; no material graph, fog, shadow maps, hardware ray tracing or stochastic filtering; several lights. |
| `ages_volume_filter.hlsl` | `HeterogeneousVolumes/HeterogeneousVolumesComposite.usf` (`HeterogeneousVolumesFilterCS`, Gaussian 3x3) | Runs in the composite fragment shader. |

Also read to compare behaviour and settle values, with no code taken: `Source/Runtime/Engine/{Classes,Public,Private}/…SparseVolumeTexture*` (tile constants, mip generation, streaming manager declarations), `Source/Runtime/Renderer/Private/HeterogeneousVolumes/HeterogeneousVolumes.{cpp,h}` (console variable defaults) and `HeterogeneousVolumesRayMarchingTypes.ush` (step size). No third-party code was ported; no `.tps` file applies to these shaders.
