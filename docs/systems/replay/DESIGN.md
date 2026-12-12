# Replay / flight recorder (`ages_replay`): design

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.


**Unreal source used:** UE **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (verified: `Engine/Build/Build.version` = 5.9.0).

**Unity packages read for API signatures only:** Netcode for GameObjects **3.2.1** and Netcode for Entities **7.2.0** (packages.unity.com, Unity 6000.7).

**Contracts:**
- `native/systems/replay/include/ages/ages_replay.h` (API)
- `native/systems/replay/include/ages/ages_replay_format.h` (file format)


---

## 0. Spike answer: can Unity Netcode be recorded and replayed through public APIs?

**Short answer.** Not at the packet or snapshot level. **Yes at the state level.** We record what each networked object *is* each tick, through public APIs, and play it back into non-networked proxies. Live netcode is never in the playback path.

### Packet-level capture (Unreal's approach) is ruled out for both stacks

**Netcode for GameObjects (NGO) 3.2.1**
- *Two modes:*
  - NGO 3.2.1 hard-depends on `com.unity.netcode` 7.2.0, so `UNIFIED_NETCODE` is always defined.
  - **Classic mode** (prefabs without ghosts) sends NGO messages through the public, swappable `NetworkTransport` (`Send`, `PollEvent`). A recording transport wrapper could capture that byte stream.
  - **Hybrid/unified mode** (ghost prefabs) replicates object state as N4E ghosts. It tunnels NGO messages through the **internal** `UnifiedNetcodeTransport`, as N4E RPCs in 1280-byte chunks.
- *Why classic-mode capture still fails:*
  - A captured stream can't be played back without an NGO client that consumes it. That means faking a late-joining client, whose message handling **fires game callbacks** (`OnNetworkSpawn`, RPC bodies, `OnValueChanged`).
  - A packet stream also has no seek point. Unreal solves that with checkpoints written by its own replication code. NGO's equivalent, the synchronisation snapshot it sends to joining clients, sits behind internal `NetworkMessageManager` / `INetworkHooks` types.
  - The format is the NGO wire format of one exact package version.
- *Verdict:* not viable as the main path.

**Netcode for Entities (N4E) 7.2.0**
- Snapshots are delta-compressed against **per-connection acknowledged baselines**, and may be encrypted (DTLS).
- They're encoded by source-generated serializers whose format is "internal use only" (`SnapshotData`, `SnapshotDataBuffer` are public but documented that way) and build-specific.
- A recorded stream can't be decoded without replaying the same connection's ack history.
- The tracing/state-save paths (`WorldStateSave`, `TracingDataAccess`) are internal.
- *Verdict:* not viable.

### N4E host migration is a possible later keyframe source

`HostMigrationData.Get(NetcodeWorld, ref NativeList<byte>)` / `Set(...)` is a **public**, server-side dump of every ghost. But:
- its format is internal and version-locked;
- `Set` brings up a *server* world, not a viewer.

It's at most a later option for server-side "resume the match from here". Not M1.

### What does work through public APIs (the chosen design)

**NGO**
- Object enumeration: `NetworkManager.SpawnManager.SpawnedObjectsList`.
- Identity: `NetworkObject.PrefabIdHash` (class) and `NetworkObjectId` (key), plus `OwnerClientId`.
- Values:
  - `Transform` (or `NetworkTransform.GetSpaceRelativePosition`/`Rotation`);
  - every `NetworkVariableBase` field of the game's own `NetworkBehaviour` types, found by reflection **once per type** and serialised with the public `NetworkVariableBase.WriteField(FastBufferWriter)`.
- Timing: the public `NetworkTickSystem.Tick` event, with `LocalTime` / `ServerTime`.
- Game events: the game calls `ReplayRecorder.AddEvent` (RPCs aren't intercepted).

**N4E**
- An ECS system queries `GhostInstance` + `GhostType` (+ `GhostOwner`, `LocalTransform`).
- It copies the unmanaged components chosen per ghost type as raw bytes, validated by `TypeManager` stable type hash.
- Frames are keyed by `NetworkTime.ServerTick`.
- Object key: `ghostId | (spawnTick << 32)`, so reused ghost ids stay distinct.

**Playback** drives **proxies**: prefab variants with networking components stripped, or later entities in a separate replay `World`. Netcode stays out of it.

### Consequences
- The library knows nothing about netcode. It records **typed channels of plain data per object** (§5), so it serves:
  - any Unity netcode, Unity single-player, Godot, or a custom server;
  - client-side recording ("what I saw": interpolated ghosts) and server-side recording ("what happened").
- Replay files are a **stable AGES format** (§4), not a netcode wire format. Upgrading NGO or N4E doesn't break old replays, as long as the game keeps its channel layouts (the class tables in the file are self-describing).
- The cost: the game opts its state in. Adapters make that automatic for transforms and NGO NetworkVariables, and a config asset covers N4E components. Gameplay that isn't replicated as state (cosmetic RPCs) has to be recorded as events.
- **Replay files are untrusted input.** §11 lists every bound and the fuzz targets. It also lists three bounds gaps we found in Unreal's own reader; the port must not carry them over.

---

## 1. Scope and milestones

| Milestone | Contents |
|---|---|
| **M1** (the tracks in this folder) | file container + zstd; recorder (file ops and memory ring); keyframes (full + delta); player (memory, pull and attached-recorder sources); seek, scrub, fast-forward, loop, jump-to-live; interpolation; markers; recover; hot-swap state; Unity package with NGO + N4E adapters, GameObject proxies, timeline UI, kill-cam, Replay Browser, `.agrp` importer, proxy generator; a test project with 2 samples + batch validators; fuzzing |
| **M2** | quantised transform channel (smallest-three quat, fixed-point position); client/server **diff** tool (ARCHITECTURE asks for it); entity proxies in a replay `World`; a periodic index chunk for streamed live files; `HostMigrationData` server keyframes (if wanted); Godot binding |
| **Out** | encryption (flag reserved, rejected by v1 readers); HTTP/cloud streaming services (the host implements the pull model against any store); re-simulation playback (needs deterministic gameplay, out of AGES's control) |

**Name (EULA rule 5):** the system is "replay" / "flight recorder" in package, namespace and UI. Unreal's names (DemoNetDriver, ReplaySubsystem, "Replay System" as a product feature) appear in this document only.

---

## 2. How Unreal does it, and what we take

### 2.1 Unreal's architecture (5.9.0)

**Recording.** `UDemoNetDriver` records through a spectator `UReplayNetConnection`, with the replay logic in `FReplayHelper`. Server replication writes ordinary **packets** into a queue. Each record tick, `FReplayHelper::WriteDemoFrame` writes one frame into the streamer's stream archive:

```
level index, float time, export GUIDs, level names, external data (skip offset), game frame data (skip offset)
packets {int32 size + bytes}, terminated by 0
```

**Checkpoints.**
- *When:* `ShouldSaveCheckpoint` fires when a checkpoint is requested, or every `demo.CheckpointUploadDelayInSeconds` (30 s).
- *How:* `SaveCheckpoint` + `TickCheckpoint` run a **time-boxed state machine**. Each step stops when `CheckpointSaveMaxMSPerFrame` is spent:
  1. replicate every actor into the checkpoint archive;
  2. deleted startup actors;
  3. delta destroyed / closed channels;
  4. GUID cache;
  5. net field export groups;
  6. the queued packets frame.
- *Delta checkpoints* (`HeaderFlags::DeltaCheckpoints`) record only actors dirty since the last checkpoint, plus destroyed lists.

**Streamers.** Streamers (`INetworkReplayStreamer`) store three streams: header, stream and checkpoints.
- *Local file streamer:* one file with a summary at offset 0 that's rewritten in place, then typed chunks:
  - `Header`, `ReplayData` (time range, sizes), `Checkpoint` (id, the data-chunk index it precedes, time), `Event` (id, group, meta, time range, data);
  - `Unknown` = a cleared chunk.
  - Optional compression and encryption.
- *In-memory streamer:* a rolling buffer (`TimeBufferHintSeconds`) for instant replays and kill-cams.

**Playback.**
- `TickDemoPlayback` reads frames ahead (≤ 5 s, `MAX_PLAYBACK_BUFFER_SECONDS`) and feeds the packets to a fake server connection, so the **normal replication code** spawns actors and applies properties.
- `GotoTimeInSeconds`:
  1. picks the last checkpoint ≤ t (`FGotoResult`, `ExtraTimeMS`);
  2. destroys non-startup actors;
  3. loads the checkpoint (for delta checkpoints, all of them from 0..N in order);
  4. then **fast-forwards** `ExtraTimeMS` through stream packets, with RepNotifies and RPCs suppressed.
- Live replays support `JumpToEndOfLiveReplay`.

### 2.2 Port / adapt / engine-side map

Abbreviations for UE paths:
- `NRS/` = `Engine/Source/Runtime/NetworkReplayStreaming/`
- `E/` = `Engine/Source/Runtime/Engine/`

**Port: engine-neutral algorithms and control flow.** These go to `native/systems/replay/epic/`, under the Unreal Engine EULA.

| UE file(s) and functions | Becomes | What carries over |
|---|---|---|
| `NRS/LocalFileNetworkReplayStreaming/Private/LocalFileNetworkReplayStreaming.cpp` + `Public/...h`: `ReadReplayInfo`, `WriteReplayInfo`, `FlushStream`, `FlushCheckpointInternal`, `AddOrUpdateEvent`, `WriteHeader`, `GotoCheckpointIndex`, `GotoTimeInMS`, `ConditionallyLoadNextChunk`, the request cache | `epic/replay_container.{hpp,cpp}` | chunk layout logic; the summary rewritten in place; checkpoint chunk → next data chunk; replace-in-place or clear-and-append for events/header; validation order in `ReadReplayInfo`; goto selection (last checkpoint ≤ t, extra time); buffer-ahead loading policy; LRU chunk cache. Re-targeted at our byte format, `ages_host_api` memory and the op/request model (no `FArchive`, no file system, no async tasks) |
| `NRS/InMemoryNetworkReplayStreaming/Private/InMemoryNetworkReplayStreaming.cpp` + `Public/...h`: stream chunks split at checkpoints, trim by `TimeBufferHintSeconds`, `GotoTimeInMS`, archive `Serialize` | `epic/replay_memory_store.{hpp,cpp}` | ring retention (always keep ≥ 1 checkpoint); goto in a ring. **Fixes** the cross-chunk read gap (§11.3) |
| `E/Public/ReplayTypes.h`, `E/Private/ReplayTypes.cpp`: `FNetworkDemoHeader` serialisation, header flags, version compare, `FQueuedDemoPacket`, `FPlaybackPacket` | `epic/replay_header.{hpp,cpp}` | the header's role and checks: magic, version gates (missing / newer is an error), flags, metadata. The field set is ours (`ages_replay_head_fixed`) |
| `E/Private/ReplayHelper.cpp`: `WriteDemoFrame`, `ReadDemoFrame`, `ReadPacket`, `SaveExternalData`, `LoadExternalData` | `epic/replay_frame.{hpp,cpp}` | frame envelope: time, sections with skip offsets, length-prefixed items, terminator handling, read-into-playback-queue. **Fixes** the unchecked skip offsets and allocation (§11.3) |
| `E/Private/ReplayHelper.cpp`: `ShouldSaveCheckpoint`, `SaveCheckpoint`, `TickCheckpoint` state machine, `SerializeDeltaDynamicDestroyed`, `ResetDeltaCheckpointTracking`, `NotifyActorDestroyed`, `RequestCheckpoint` | `epic/replay_keyframe_policy.{hpp,cpp}` | keyframe scheduling (interval + request); full vs delta bookkeeping (dirty set, destroyed since last keyframe); periodic full keyframes; the time-boxed, resumable keyframe writer (budget per call) |
| `E/Private/DemoNetDriver.cpp`: `TickDemoPlayback`, `ConditionallyReadDemoFrameIntoPlaybackPackets`, `ConditionallyProcessPlaybackPackets`, `ProcessPlaybackPackets`, `FGotoTimeInSecondsTask`, `FJumpToLiveReplayTask`, `FSkipTimeInSecondsTask`, `GotoTimeInSeconds`, `SkipTimeInternal`, `LoadCheckpoint` (ordering of delta checkpoints, then fast-forward), `FinalizeFastForward`, `JumpToEndOfLiveReplay`, `PauseChannels` | `epic/replay_playback.{hpp,cpp}` | playback state machine: buffer ahead, process frames ≤ playhead, starve/pause, end/loop, goto as a queued task that waits for data, clamp to `duration − 0.01 s`, checkpoint chain loading, fast-forward with notifications suppressed, finalize, jump to live |

**Adapt: same job, different mechanism.** This is our own code in `src/`, outside `epic/`.

| Unreal mechanism | AGES replacement | Why |
|---|---|---|
| Packets from UE replication (bunches, `FNetGUIDCache`, net field exports, RepLayout) | **state codec**: classes, channels and XOR + zero-run deltas against the recorder's image (`src/replay_codec.*`) | there's no UE replication; Unity's wire formats are internal (§0) |
| Checkpoint = replicating every actor through a spectator connection | keyframe = the recorder's **image** (latest value of every channel), serialised directly | the library holds the state already; no host callback, no engine types |
| Fake `ServerConnection` + actor channels apply state on playback | player **image** + change list + `sample_channel` for the host to apply to proxies | no UObject or reflection across the C ABI; the host owns objects |
| Interpolation in movement components (replay smoothing) | the library interpolates TRANSFORM / F32 channels between bracketing frames | one place, deterministic, works for every host |
| `FArchive`, `TArray`, `FString`, UE compression and encryption | `ages::BlobWriter`/`BlobReader`, host allocator, **zstd** (BSD-3), no encryption in v1 | ABI rules; no engine types |
| Async file tasks, `FHttpModule` | **write ops** drained by the host; **read requests** served by the host | libraries own no threads and no I/O (ARCHITECTURE §4) |
| `float` seconds in frames | `u64` microseconds on disk, `double` seconds in the API | precision over long matches |
| Level names, seamless travel, level fast-forward | **segments** (a name + a forced full keyframe) | scenes are the host's business |
| Encryption key in the file | not supported in v1 (flag rejected) | out of scope |

**Stays engine-side.** This goes in the Unity package (`Packages/com.twest.ages.replay`), not ported.

| Unreal piece | AGES engine-side |
|---|---|
| `E/Public/ReplaySubsystem.h` (start/stop/play API, `RequestCheckpoint`, `SetCheckpointSaveMaxMSPerFrame`) | `ReplayRecorder` / `ReplayPlayer` components + settings assets |
| `E/Public/Net/ReplayPlaylistTracker.h` (playlists) | the Replay Browser and a `ReplayPlaylist` asset (M2) |
| `E/Public/Net/ReplayResult.h` (`EReplayResult`) | `ages_result` + log, mapped to a C# `ReplayError` enum |
| Spectator controller and pawn (`CreateSpectatorController`) | `ReplaySpectatorCamera` |
| `NRS/HttpNetworkReplayStreaming`, `NRS/SaveGameNetworkReplayStreaming`, `NRS/NullNetworkReplayStreaming` | the host's pull source (file, HTTP, cloud), implemented in C# against `get_requests`/`provide` |
| Console variables (`demo.RecordHz`, `demo.CheckpointUploadDelayInSeconds`, …) | fields on `ReplayRecorderSettings` |

**Unreal code read but not ported:**
- `ReplayNetConnection`, `DemoNetConnection`, `DemoPendingNetGame`;
- the GUID cache, net field exports, RepLayout and streaming-level fixes.

All of these are tied to UE replication.

---

## 3. Library layout

```
native/systems/replay/
  include/ages/ages_replay.h            API contract (ours)
  include/ages/ages_replay_format.h     on-disk format (ours)
  CMakeLists.txt                        ages_add_system(replay ...) in the root native build; globs src/ epic/ tests/
  epic/                                 EULA-only, derived from UE 5.9.0 (§2.2)
    replay_container.hpp/.cpp           [R1]
    replay_memory_store.hpp/.cpp        [R1]
    replay_header.hpp/.cpp              [R1]
    replay_frame.hpp/.cpp               [R2]
    replay_keyframe_policy.hpp/.cpp     [R2]
    replay_playback.hpp/.cpp            [R3]
  src/                                  AGES own code
    replay_internal.hpp                 cross-area seams (ours)
    replay_util.cpp                     host memory, Buf/Array, HandlePool, CRC-32, LEB128 Reader [R1]
    replay_plugin.cpp                   descriptor, api table, query, handle pools  [R2]
    replay_player_stub.cpp              player entries = UNSUPPORTED until R3 lands [R2]
    replay_compress.hpp/.cpp            zstd wrapper on host memory               [R1]
    replay_varint.hpp                   LEB128 + bounded reader                   [R1]
    replay_codec.hpp/.cpp               record/channel encode+decode              [R2]
    replay_recorder.cpp                 recorder API                              [R2]
    replay_state_rec.cpp                RREC/RCTX save+load                       [R2]
    replay_player.cpp                   player API                                [R3]
    replay_interp.cpp                   sampling/interpolation                    [R3]
    replay_state_play.cpp               RPLY save+load                            [R3]
    replay_inspect.cpp                  inspect + recover                         [R1]
  tests/                                test_host.{h,c} (ours), test_*.c[pp], fuzz_*.cpp, corpus/,
                                        fake_<name>.cpp stand-ins (built only while <name>.cpp is absent)
native/hosts/cli/scenarios_replay.c     record/play/seek/swap scenarios          [R2+R3; R2 owns the file]
native/third_party/zstd/                zstd 1.5.x lib/ only (BSD-3), LICENSE kept [R1]
```

**Rules for this layout:**
- **Dependencies:** `src/` may include `epic/` headers (the library is a mix, as ARCHITECTURE §1a allows inside a system folder). `epic/` code uses only `ages_core`, the format header and `src/replay_internal.hpp`.
- **zstd:**
  - compiled with `ZSTD_MULTITHREAD` off;
  - only `common/`, `compress/` and `decompress/`, with legacy formats off;
  - customMem pointed at the host allocator;
  - the context is created per call or cached per recorder (it's no global).
- **No exceptions, RTTI, libstdc++ or threads** (ARCHITECTURE §3, unload hygiene).

**Why not reuse the `AGST` state container for files** (ARCHITECTURE §8 suggests it):
- `AGST` is a write-once blob with a whole-file CRC, built for hot-swap and save games.
- A replay must be **appendable while recording, patchable in place** (summary, markers), **readable while live**, **seekable by time** without reading it all, and **recoverable after a crash**. Those are the properties Unreal's local-file layout already has.
- So the file is its own chunk format (`AGRP`), and the *hot-swap* state of the replay library does use `AGST` (§10).

---

## 4. File format (`.agrp`, format version 1)

The normative layout is in `ages_replay_format.h`. All values are little-endian. This section gives the semantics.

### 4.1 Container

```
offset 0    ages_replay_file_summary (256 B)  magic "AGRP", versions, flags, duration, index offset, guid,
                                              friendly name; CRC over [0,200); rewritten in place
offset 256  chunk 0: HEAD                     ages_replay_chunk_header (40 B) + payload + pad to 8
            chunk 1: KEYF #0 (FULL)           keyframe at the first frame
            chunk 2: DATA [t0, t1)            frames after keyframe 0
            chunk 3: DATA ...
            chunk k: KEYF #1                  written right after a DATA chunk is closed (UE: FlushCheckpoint)
            chunk  : MARK ...                 any time; replaced in place or VOIDed + re-appended
            ...
            chunk n: INDX                     on finalize: one entry per live chunk + segment table
```

**Chunk header** `{type, flags, disk_size, mem_size, time_start_us, time_end_us, seq, crc32}`.
- `seq` increases by 1 per chunk, so a reader detects truncation and reordering.
- `crc32` covers the on-disk payload.
- Unknown types are skipped by size.
- `VOID` marks a cleared chunk, like UE's `Unknown`.

**Compression.** `DATA` and `KEYF` are one zstd frame each (`CHUNKF_ZSTD`) unless `RECF_NO_COMPRESSION` is set. A KEYF chunk keeps its 32-byte prefix uncompressed in front of the frame, so a reader can walk keyframe chains by reading 72 bytes per keyframe. `HEAD` and `INDX` are never compressed. `MARK` is compressed only if it's larger than 256 B.

**Live files.**
- The summary has `FILEF_LIVE` and `index_offset = 0`.
- The writer patches the summary after each closed chunk.
- A reader without an index **scans** chunk headers from offset 256. It stops at the first header that fails validation, or at a short read (a torn tail), and treats everything before it as the file. This scan is also what `recover()` does before writing a finalized copy.

**Finalize** appends `INDX` and patches the summary to `FINALIZED`, with `index_offset` set and `LIVE` cleared.

### 4.2 HEAD

`ages_replay_head_fixed` then strings. It holds:
- the codec version;
- tick rate, game protocol, keyframe and chunk intervals;
- creation time;
- the recorder's **`ages_space`**;
- strings (friendly name, game version, metadata key/value pairs).

**Version gates on read:**
- format version > ours → `AGES_ERR_VERSION`;
- codec version > ours → `AGES_ERR_VERSION`;
- `game_protocol` differs and the player has `PLAYF_STRICT_VERSION` → `AGES_ERR_VERSION`.

These are Unreal's `NetworkVersion` / custom-version checks, minus the engine changelist.

**Space conversion:** if the file's space differs from the player host's `ages_space`, M1 refuses with `AGES_ERR_UNSUPPORTED` (a should in M2: convert TRANSFORM channels). Positions are stored in the recorder's units.

### 4.3 Stream: frames and records

A `DATA` payload is a run of frames. Each frame is `ages_replay_frame_header` `{frame_size, segment_index, time_us, tick, record_count}` followed by records. A record is `u8 kind, LEB128 length, payload`. Unknown kinds are skipped, so new record kinds don't need a format bump.

**Record kinds.**
- In the payloads below, `oid` is the **stream object id**: the recorder slot (dense, reused after despawn). Keys appear only in SPAWN.
- `str` = LEB128 length + UTF-8.

| Kind | Payload |
|---|---|
| `CLASS` (1) | `class_index` (LEB), `class_key` (u64), `name` (str), `channel_count` (u8), then per channel: `name_id` (u32), `kind` (u8), `size` (LEB), `interp` (u8). Class index must equal the number of classes defined so far |
| `SPAWN` (2) | `oid` (LEB), `key` (u64), `parent_key` (u64), `class_index` (LEB), `owner` (LEB) |
| `DESPAWN` (3) | `oid` (LEB) |
| `STATE` (4) | `oid` (LEB), `flags` (u8: bit0 = teleport), `mask` (LEB u32), then per set bit ascending: `enc` (u8) + value (below) |
| `EVENT` (5) | `oid + 1` (LEB; 0 = global), `name_id` (u32), `flags` (LEB), `size` (LEB), bytes |
| `SEGMENT` (6) | `segment_index` (LEB), `name` (str) |
| `FRAME_META` (7) | reserved for M2 (per-frame game blob); readers skip it |

**Channel value encodings.**

| Encoding | Fixed-size channel (TRANSFORM 48 B, BYTES n) | VARBYTES |
|---|---|---|
| `RAW` (0) | the value, `size` bytes | `new_len` (LEB) + `new_len` bytes |
| `XOR_RLE` (1) | XOR with the previous value, written as pairs `(zero_run LEB, literal_len LEB, literal bytes)` until exactly `size` bytes are covered | `new_len` (LEB) + XOR against the previous value zero-extended to `new_len`, in the same pair form |

- The encoder picks the shorter of RAW and XOR_RLE.
- A value equal to the image is never written (its mask bit is clear).
- A spawn always writes every channel the host wrote in that frame as RAW.

**Example cost.** For a moving character, a transform delta is about 14–20 B before zstd. Rotation and scale XOR to zero runs when unchanged, and zstd removes most of the rest across frames.

**Frame rules (validated):**
- times are non-decreasing;
- a DATA chunk's frames lie in `[time_start_us, time_end_us]`;
- chunk ranges don't overlap (`start ≥ previous end`);
- `segment_index` never decreases.

### 4.4 Data chunking and record rate

- A DATA chunk is closed when any of these is true:
  - `chunk_interval_s` has passed (default 1 s);
  - a keyframe is due;
  - it reaches 4 MiB uncompressed (hard cap 64 MiB per chunk on read).
- Closing a chunk is what makes data visible to a live reader, and what bounds data loss in a crash.
- **Record rate** is the host's choice: it calls `begin_frame`/`commit_frame` when it wants a frame. Adapters default to every network tick, with a settings option to record every Nth tick.
  - Unreal's `demo.RecordHz` (8) / `MinRecordHz` became our settings field `record_every_n_ticks`.
  - Sub-tick capture is pointless because state only changes on ticks.

### 4.5 Keyframes (Unreal's checkpoints)

A `KEYF` payload is `ages_replay_keyframe_prefix` `{keyframe_index, kind, base_full_index, data_chunk_seq, time_us, stream_offset}` followed by the **image**:

```
LEB class_count, class_count x CLASS payloads            (all classes, so a keyframe stands alone)
LEB segment_index, str segment_name
LEB object_count, object_count x (SPAWN payload + LEB mask + per channel RAW value)
LEB despawned_count, despawned_count x LEB oid           (DELTA only: oids despawned since previous keyframe)
```

**Semantics.**
- A keyframe at time T equals the state after applying every frame with `time ≤ T`.
- It's written immediately after closing the DATA chunk that ends at T. `data_chunk_seq` names the next DATA chunk. This mirrors UE `FlushCheckpoint` flushing the stream first.
- **FULL:** every live object, all written channels.
- **DELTA** (`RECF_DELTA_KEYFRAMES`): only objects spawned or changed since the previous keyframe, plus a despawned list. This is UE's dirty-for-replay plus `DeltaDynamicDestroyed`.
  - Every `full_keyframe_every`-th keyframe (default 6) is FULL, so a seek loads at most 6 keyframes (UE loads *all* delta checkpoints from 0; we bound the chain instead).
  - `base_full_index` points at the chain's FULL keyframe and is validated.

**Policy (ported from `ShouldSaveCheckpoint`/`TickCheckpoint`):**
- A keyframe is due when `time − last_keyframe_time ≥ keyframe_interval_s` (default 10 s; UE uses 30 s for upload cost, we choose faster seeks), or when the host calls `request_keyframe`, or on `begin_segment`.
- Keyframe 0 is written at the first frame.
- **Time-boxing (port of UE's state machine):**
  - The image is serialised in object-range slices, so a large keyframe can be split across commits.
  - M1 writes the image serially inside `commit_frame` (§6.4). RANGE jobs for it would help large worlds: 100k objects × ~100 B is about 10 MB.
  - Slicing across commits is a should-have, behind `query("keyframe_slices")` (0 today); the writer already resumes by item count.

**Memory ring:**
- Always FULL keyframes.
- Trimming keeps the newest keyframe at or before `now − ring_seconds` and everything after it (UE `TimeBufferHintSeconds`: always ≥ 1 checkpoint).

### 4.6 Markers (Unreal's events)

A `MARK` payload is `ages_replay_marker_prefix` + name + group + meta + data.
- `set_marker` with an existing name rewrites the chunk **in place** if the new chunk is ≤ the old disk size (UE `AddOrUpdateEvent`). Otherwise it VOIDs the old chunk (a PATCH op of the header type) and appends.
- Markers are listed by group for the timeline UI (kills, objectives) and are found without reading the stream.

### 4.7 Index (`INDX`)

`u32 entry_count, u32 segment_count`, then entries `{type, seq, offset, time_start_us, time_end_us}` for every non-VOID chunk in file order, then segments `{u64 time_us, str name}`. Validated on load (§11).

With an index, a pull-mode player needs 3 small reads before it can seek anywhere: summary, INDX header and payload, then HEAD.

---

## 5. Data model

| Concept | Description |
|---|---|
| **Context** | one per loaded library (`ages_plugin_ctx`); owns pools of recorders (≤ 16) and players (≤ 64) |
| **Recorder** (`ages_replay_recorder`) | config, class table, slot table, **image**, open-chunk buffer, keyframe policy, output (op queue or ring), marker table, index entries |
| **Class** | `class_key` (u64 from the host: NGO `PrefabIdHash`, N4E ghost type hash, or a hash of the prefab GUID), name, ≤ 32 channels. Index assigned in registration order, append-only, written to the stream (CLASS) and to every keyframe |
| **Channel** | `{name_id, kind, size, interp}`. Kinds: `TRANSFORM` (`ages_transform`, 48 B), `BYTES` (fixed ≤ 4096 B), `VARBYTES` (≤ 64 KiB). Interp: `STEP`, `TRANSFORM` (lerp + shortest-arc nlerp), `F32` (lerp float lanes) |
| **Object** | host `key` (u64, nonzero, unique while live), `class_index`, `owner`, `parent_key`; the recorder assigns a **slot** (dense u32), which is also the stream `oid` |
| **Image** | per slot, per channel: the last recorded value, plus *staged* (written this frame) and *dirty since keyframe* bits. Fixed channels live in per-class SoA pages (`slot → row`); VARBYTES in a host-allocated side buffer per value |
| **Event** | `{key or 0, name_id, flags, bytes ≤ 64 KiB}`, in stream order inside the frame. `KEEP_ON_SEEK` events are delivered (flagged) during fast-forward; others are dropped while skipping (UE suppresses RPCs in fast-forward) |
| **Marker** | named, grouped, timed blob in its own chunk (timeline) |
| **Segment** | scene/match phase: a name + a forced FULL keyframe; the player reports `segment_index` |
| **Player** (`ages_replay_player`) | source, chunk table, chunk cache (LRU within `memory_budget_bytes`), frame queue (≤ `buffer_ahead_s`), **player image** (same layout as the recorder's), **key→slot map** (stable player slots), "next frame" overlay for interpolation, output lists (changes, events), seek task state |

**Slots.**
- Recorder slots are the stream's oids.
- Player slots are separate and **stable per key across seeks**: an object that exists both before and after a seek keeps its slot, so Unity proxies aren't rebuilt.
- After a hot-swap, player slots are restored from state.

---

## 6. Recording

### 6.1 Frame flow (host side)

```
begin_frame(t, tick)                                  MAIN
spawn(items[])            -> slots[]                  MAIN
despawn(keys[])                                       MAIN
write_channel(...) x M    (disjoint slot/channel)     RANGE  - Burst jobs in Unity
add_events(...)                                       MAIN
end_frame(flags)          -> job_count                MAIN   - computes per-block work
encode_range(b, e, worker) over [0, job_count)        RANGE  - host jobs
commit_frame()                                        MAIN   - stitches blocks, chunk/keyframe/ring work
drain_ops(...)  (FILE_OPS)                            MAIN   - host writes bytes (its own I/O thread)
```

**`write_channel`**
- Copies values into the staged row: a memcpy per item, no encoding.
- Validates class/channel/slot ranges and VARBYTES sizes. On a bad item it returns `AGES_ERR_INVALID_ARG`, and earlier items in the batch stay staged; staging is idempotent.
- Writes from different jobs touch different (slot, channel) cells, so no locks.

**`end_frame`**
- Splits live slots into blocks of 256 (`job_count = ceil(slot_high_water / 256)`).
- Allocates everything the frame needs. This is the only place a frame can be refused (§6.4).
- `AGES_REPLAY_ENDF_INLINE` runs everything serially.

**`encode_range`.** For each slot in its blocks and each staged channel: compare with the image, encode the STATE record (RAW vs XOR_RLE), update the image, and set the dirty-since-keyframe bit. Output goes to the block's buffer.
- **Determinism:** `commit_frame` concatenates the buffers in block order. Output bytes don't depend on how the host split the ranges or on the worker count. This is tested.

**`commit_frame`**
- Writes the frame: header + records in the order of §6.4.
- Appends it to the open chunk.
- Closes the chunk if due (compress → op or ring), writes a keyframe if due, trims the ring, and updates stats.

### 6.2 Storage

**`FILE_OPS`**
- `drain_ops` hands out `{offset, data, size, kind}` in order: `APPEND` for new chunks; `PATCH` for the summary, VOIDed marker headers and replaced markers.
- The host applies them in order with positioned writes. The Unity binding does that on a background thread, after copying the op bytes into a pooled buffer on the main thread, because op data is valid only until the next MAIN call.
- While image, undrained op, ring and open chunk bytes exceed `memory_budget_bytes`, `end_frame` refuses frames with `AGES_ERR_OUT_OF_MEMORY` (for example when the host isn't draining).
- If `ring_seconds > 0`, the recorder also keeps that window of compressed chunks in memory, for attached players and `snapshot`.

**`MEMORY_RING`**
- Compressed chunks and keyframes live in a ring (`epic/replay_memory_store`), trimmed by `ring_seconds`.
- `snapshot(from, to, writer)` writes a standalone **finalized** file: summary, HEAD, the keyframe ≤ from and the keyframes after it through to, DATA through to, the markers in range, and INDX.
- Times stay absolute; `ages_replay_info.start_s` is the first keyframe's time.
- Use cases: kill-cam, "clip the last 30 s", and crash/bug reports that attach a replay.

### 6.3 Markers, segments, finalize

- `set_marker`: see §4.6.
- `begin_segment(name)`: a SEGMENT record plus a forced FULL keyframe at this frame.
- `finalize`: close the open chunk, write INDX, patch the summary. Calls after it return `AGES_ERR_STATE`, except `drain_ops`, `get_recorder_stats`, `snapshot` and `destroy`.

### 6.4 The M1 recorder as built

Where it differs from, or adds to, the first design:

**Record order in a frame:**
1. `CLASS` records for classes registered since the last frame.
2. `SEGMENT`.
3. `EVENT` records of objects despawned this frame. They precede the `DESPAWN`, because a reader rejects an event for a slot that isn't live.
4. `DESPAWN`.
5. Objects spawned and despawned in the same frame: `SPAWN`, `EVENT`s, `DESPAWN`, and no `STATE`. Without events they aren't recorded at all.
6. `SPAWN` + `STATE` for each new object.
7. `STATE` for changed objects, in slot-block order.
8. The remaining `EVENT` records, in call order.

**A refused frame is delayed, not dropped.** `end_frame` returns `AGES_ERR_OUT_OF_MEMORY` and counts it in `dropped_frames`. Staged values, spawns, despawns and events stay pending and go into the next accepted frame, so the image and the stream never disagree. Nothing can fail once encoding has started.

**Keyframes:**
- The image is written serially inside `commit_frame`. `end_frame` reports no keyframe jobs, and `query("keyframe_slices")` is 0.
- Keyframe 0 follows the `DATA` chunk that holds frame 0, so the events of frame 0 precede it. A player that starts at keyframe 0 must still deliver them.
- `data_chunk_seq` is the `KEYF` chunk's `seq + 1`.

**Memory:** `spawn` allocates each `VARBYTES` staging value at the channel's maximum size, so `write_channel` never allocates. It counts against `memory_budget_bytes`.

---

## 7. Playback

### 7.1 Sources

- **`MEMORY`:** the whole file in host memory, set by `set_source_memory(data, size, flags)`. With `MEMF_COPY` the library copies; otherwise the host keeps it alive.
- **`REQUESTS` (pull):** the player lists `{offset, size, id, priority}` and the host answers with `provide(id, bytes)` (copied).
  - Priority 0 = needed now.
  - Read-ahead keeps `buffer_ahead_s` of DATA decoded or loaded ahead of the playhead. This is the port of `ConditionallyLoadNextChunk` + `MAX_PLAYBACK_BUFFER_SECONDS`.
  - An LRU chunk cache within `memory_budget_bytes` keeps recently used chunks for scrubbing back.
  - Live files are re-scanned for new chunks when the playhead nears the known end.
- **`RECORDER` (attached):** reads the recorder's retained window directly (no copy, no compression round-trip for the open chunk). `jump_to_live` follows the newest frame. This is the kill-cam / instant-replay path: one process records and replays at the same time.

### 7.2 Loading

1. **Summary:** magic, version, size, CRC.
2. **Index:** if finalized, load INDX (validated, §11); else scan.
3. **HEAD:** read it.
4. **Keyframe 0:** load it. The state becomes `PLAYING` at `start_s`, with every object in keyframe 0 reported as SPAWN.
   - **As built (R3):** the recorder writes keyframe 0 as the state *after* the first frame. When the DATA chunk holding
     that first frame is still in the source (an earlier `seq` than keyframe 0's `data_chunk_seq`, starting at keyframe 0's
     time), the player skips the keyframe and rebuilds the starting state by applying that first DATA chunk to an empty
     image, so the first frame's events are delivered. Otherwise (a ring that trimmed it, or a clip) keyframe 0 is loaded
     as above. The same rule applies to a seek whose target keyframe is keyframe 0.

### 7.3 `advance(dt)`

This is a port of `TickDemoPlayback` + `ConditionallyProcessPlaybackPackets`.

1. If a seek is in progress, continue it (§7.4) and return.
2. Set `target = playhead + dt`. If the frame queue lacks frames up to `target` and more data exists but isn't loaded: apply what's there, hold the playhead at the last available frame, and return **`AGES_REPLAY_PENDING`** (state `WAITING_DATA`). UE pauses channels here.
3. Apply each frame with `time ≤ target` in order:
   - SPAWN / DESPAWN go to the image and the change list;
   - STATE values go to the image (mask merged into the change list);
   - EVENT goes to the event list.
4. Peek the first frame `> target` and build the **next-overlay** for interpolated channels changed in it (a teleport bit disables interpolation for that object).
5. **End of data:**
   - finished file: `ENDED` (`AGES_REPLAY_ENDED`), or with `PLAYF_LOOP`, seek to `start_s` and set `PSTATEF_LOOPED`;
   - live: `WAITING_DATA`.

The change list is coalesced per advance:
- one entry per object;
- DESPAWN followed by SPAWN of the same key with a different class is reported as both;
- SPAWN and DESPAWN in the same advance cancel out, but their events are still delivered.

### 7.4 `seek(t)`

This is a port of `FGotoTimeInSecondsTask` + `LoadCheckpoint` + `SkipTimeInternal` + `FinalizeFastForward`.

1. Clamp to `[start_s, start_s + duration_s − 0.01]` (UE clamps to total − 10 ms).
2. **Short skip:** if `t ≥ playhead` and no keyframe lies in `(playhead, t]`, fast-forward from the current image. No keyframe load needed.
3. **Otherwise:**
   - choose `K` = the last keyframe with time ≤ t;
   - the chain is the FULL `base_full_index` .. K;
   - the frames needed are the DATA chunks from `K.data_chunk_seq` up to the one containing t.
   - If any are missing, issue priority-0 requests, set state `SEEKING`, and return **`AGES_REPLAY_PENDING`**. The host keeps calling `advance(0)`.
4. Snapshot the **old live set** (key → class, slot). Reset the image. Apply the chain in order, then fast-forward frames with `time ≤ t`:
   - normal events are dropped;
   - `KEEP_ON_SEEK` events are delivered flagged `FAST_FORWARD`;
   - no per-frame change output is produced.
   - **Budget:** if `max_fast_forward_ms` is set, check `host->time_ns` between frames and return `PENDING` when it's spent; the next call resumes. This replaces UE's time-boxed task.
5. **Finalize:** diff old against new live sets.
   - Keys gone → DESPAWN.
   - New keys → SPAWN (new slot).
   - Same key, different class → DESPAWN + SPAWN.
   - Same key and class → STATE with mask = every written channel (conservative), and the **slot is kept**.
   - Rebuild the next-overlay. Return `AGES_OK`.

`jump_to_live` is seek(newest keyframe), then fast-forward to the newest frame, and keep following.

### 7.5 Sampling

`sample_channel(class, channel, slots[], count, &out_view)` is READ (the view by pointer, ARCHITECTURE §4) and safe to split across jobs.

- `TRANSFORM` with interp: `pos`/`scale` lerp, `rot` normalised lerp on the shortest arc (dot < 0 → negate). `alpha = (playhead − t0) / (t1 − t0)`, clamped to [0, 1].
- `BYTES` with `F32`: lane-wise lerp.
- `STEP`, `PLAYF_NO_INTERP`, a teleport or no next value: the current value.
- Maths go through `ages_core` dmath, so results are bit-identical across OSes.
- `read_value(slot, channel)` gives the raw current value for VARBYTES (or any channel).

---

## 8. C ABI

The table `ages_replay_api` (40 functions, API 1.0) is the contract; see the header for exact signatures and per-function MAIN / RANGE / READ notes.

**Descriptor:**
- name `"replay"`;
- `state_schema` 1, `state_schema_min` 1;
- capabilities `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC`. The deterministic claim covers recorder output bytes and sample results across Linux and Windows builds; R2 and R3 test it.

| Group | Functions | Class |
|---|---|---|
| Recorder lifecycle | `create_recorder`, `destroy_recorder`, `register_class`, `finalize` | MAIN |
| Recorder frame | `begin_frame`, `spawn`, `despawn`, `add_events`, `end_frame`, `commit_frame`, `request_keyframe`, `begin_segment`, `set_marker` | MAIN |
| Recorder jobs | `write_channel` (disjoint cells), `encode_range` (disjoint ranges) | RANGE |
| Recorder output | `drain_ops`, `snapshot` | MAIN |
| Recorder info | `get_recorder_stats` | READ |
| Files | `inspect`, `recover` | READ (stateless) |
| Player lifecycle | `create_player`, `destroy_player`, `set_source_memory`, `get_requests`, `provide` | MAIN |
| Player control | `advance`, `seek`, `jump_to_live`, `read_marker_data` | MAIN |
| Player outputs | `get_info`, `get_class`, `get_text`, `get_keyframe_times`, `get_markers`, `get_state`, `get_changes`, `get_events`, `read_value`, `find_slot` | READ |
| Player sampling | `sample_channel` | READ (job-splittable) |

**Rules applied (ARCHITECTURE §2):**
- 64-bit generational handles that survive hot-swap.
- POD structs with `size`/`version` on every extensible struct. Readers honour `size` (callers may pass an older, smaller struct; the library fills only `size` bytes of outputs).
- No bool, enum or size_t.
- Every hot entry point is batched (spawn, despawn, write_channel, add_events, sample_channel).
- Strings only in setup calls.
- Array outputs follow the `BUFFER_TOO_SMALL` + required-count rule.
- Positive info codes: `AGES_REPLAY_PENDING` (1) and `AGES_REPLAY_ENDED` (2).
- **Query keys:** `max_recorders`, `max_players`, `format_version`, `codec_version`, `max_channels`, `max_var_bytes`, `keyframe_slices` (0/1).

**Versioning:**
- File format (`AGES_REPLAY_FORMAT_VERSION`), record codec (`AGES_REPLAY_CODEC_VERSION`), API (`AGES_REPLAY_API_MAJOR/MINOR`) and state schema are **independent** numbers.
- New record kinds, chunk types and HEAD strings are additive without a bump.
- A reader refuses a newer format or codec.

---

## 9. Threading

Libraries own no threads (ARCHITECTURE §4). Per frame in Unity:

| Phase | Where | Calls |
|---|---|---|
| Capture | NGO: main thread, at the end of the frame in which `NetworkTickSystem.Tick` fired (§12.3). N4E: an `ISystem` late in the server (or client) simulation group | `begin_frame`, `spawn`/`despawn` (main), then `write_channel` from a Burst `IJobParallelFor` over transform/component arrays (RANGE) |
| Encode | after capture jobs complete | `end_frame` (main) → `IJobParallelFor` calling `encode_range` (RANGE) → `commit_frame` (main) |
| I/O | binding's writer thread | bytes copied out of `drain_ops` on main, written by a dedicated `FileStream` thread |
| Playback | `ReplayPlayer.Update` | `advance` (main) → `get_changes`/`get_events` (main) → Burst job calling `sample_channel` into a `NativeArray<ages_transform>` → `IJobParallelForTransform` writes proxies |

**Burst and function pointers.** Burst calling the RANGE entries through the function table is settled by **the binding core's Burst spike**. Before that, the RANGE calls ran in non-Burst jobs with the same entry (the fallback named in ARCHITECTURE §4). Correctness doesn't depend on it. **As built:** settled; `write_channel`, `encode_range` and `sample_channel` are called from `[BurstCompile]` jobs (every RANGE argument is at most 8 bytes or a pointer).

**Different handles are independent.** Two recorders (for example a server recorder and a client kill-cam ring) can be driven from different threads, except for the attached-player rule in the header.

---

## 10. Hot-swap state

`state_save` writes `AGST` chunks; `state_load` validates them like any untrusted blob.

| Chunk | Version | Contents | Required |
|---|---|---|---|
| `RCTX` | 1 | handle pool generations + free lists for recorders and players | yes |
| `RREC` | 1 (one per recorder) | handle id; desc + strings; class table; slot table (key, class, owner, parent, live); **image** (all channel values, dirty-since-keyframe bits); keyframe policy counters; open-chunk uncompressed bytes; output offset + chunk seq + index entries + marker table; **undrained ops** (bytes included); ring store (compressed chunks + keyframes); stats | yes |
| `RPLY` | 1 (one per player) | handle id; desc; source kind; for `MEMF_COPY` sources, the bytes; chunk table / index / HEAD (re-derivable, but saved to avoid re-requests); playhead; flags; **key → player slot map** (with class); pending seek target | yes |

**Rules.**
- `state_save` returns `AGES_ERR_STATE` if any recorder is **inside a frame** (between `begin_frame` and `commit_frame`). The binding swaps only at a frame boundary (ARCHITECTURE §3 step 2), so this is a programming error.
- **Players don't save decoded caches.** After load, a player does a **silent seek** to its playhead: it rebuilds the image from keyframe + fast-forward, keeps slots by key, and reports **no** changes for objects that still exist. Proxies in the scene stay untouched.
- **Non-copied memory sources** can't be saved (they're host pointers). Those players load into `PSTATE_NO_SOURCE` with `seek_target_s` = the old playhead. The binding re-calls `set_source_memory` from `OnSwapped`, and the silent seek resumes there.
- **Pull sources:** outstanding request ids are dropped. The binding discards in-flight I/O whose generation is stale, and the player re-issues requests.
- **Attached players** re-attach by recorder handle id, which is preserved.
- **Size.** A FILE_OPS recorder's state is the image + open chunk (usually < 10 MB). A ring recorder's state includes the ring (up to its budget), which is acceptable for an editor-only swap.
- **Test:** `ages_host_cli swaptest replay A B --every K` records and plays at once and must produce **byte-identical files** and identical sample hashes to a no-swap run.

---

## 11. Untrusted input: bounds and fuzzing

Every reader path (player, `inspect`, `recover`, `state_load`) treats bytes as hostile. It returns `AGES_ERR_CORRUPT_DATA` (player → `PSTATE_FAILED` + log) and never asserts or crashes. All arithmetic on sizes and offsets is checked for overflow in 64-bit.

### 11.1 Container checks

- **Summary:**
  - magic, `summary_size == 256`, `format_version ≤ ours`, CRC;
  - unknown flag bits are ignored, but `ENCRYPTED` is rejected;
  - `chunk_count ≤ AGES_REPLAY_MAX_CHUNKS`;
  - if finalized, `index_offset` is ≥ 256 and inside the file.
- **Chunk header:**
  - `disk_size` and `mem_size` ≤ 64 MiB;
  - `offset + 40 + disk_size` ≤ the file size (or the provided bytes);
  - `time_end ≥ time_start`;
  - `seq` equals the expected next value;
  - CRC matches.
  - Without ZSTD: `mem_size == disk_size`. With ZSTD: `mem_size ≤ 64 × disk_size` (bomb ratio).
- **Decompression:**
  - the zstd frame content size must equal `mem_size`, decompressed into a buffer of exactly `mem_size`;
  - `ZSTD_d_windowLogMax` = 27.
- **HEAD:** exactly one, first; `string_count ≤ 1024`; each string ≤ 255 B and inside the payload; the `ages_space` is sane (unit vectors within 1e-3, orthogonal, `meters_per_unit > 0`, finite).
- **INDX:**
  - `entry_count` ≤ chunks; entries in increasing `offset` and `seq`;
  - each entry's offset points at a chunk header whose type, seq and times match (checked lazily when that chunk is loaded);
  - DATA time ranges sorted and non-overlapping (UE rejects overlapping data chunks the same way);
  - `segment_count ≤ 4096`.
- **KEYF:**
  - indices unique and increasing (UE rejects duplicate checkpoint ids);
  - `base_full_index ≤ keyframe_index` and names a FULL keyframe;
  - chain length ≤ `full_keyframe_every` (≤ 64 accepted);
  - `data_chunk_seq` names an existing DATA chunk after it.
- **MARK:** the three lengths ≤ 255; `data_size ≤ 1 MiB`; everything inside the payload.

### 11.2 Stream and keyframe checks

- **Frames:**
  - `frame_size ≥ 20` (the header fields after `frame_size` itself) and inside the chunk;
  - `record_count ≤ 2^24`, and consuming the records lands exactly on the frame end;
  - times non-decreasing and inside the chunk range.
- **LEB128:** at most 10 bytes, no overflow past 64 bits; values range-checked before narrowing.
- **Records:**
  - the length is inside the frame, and parsing consumes exactly that length;
  - CLASS index == next index and ≤ 65535; channel count ≤ 32; channel size within the kind's limit; known kind and interp;
  - **SPAWN:** `oid < max_objects` (player cap), the slot isn't live (no duplicate spawn), the class exists, the key is nonzero and not live;
  - **DESPAWN / STATE / EVENT:** `oid` is live;
  - STATE mask has no bits ≥ the class channel count;
  - XOR_RLE pairs cover exactly `size` bytes; VARBYTES `new_len` ≤ the channel max;
  - EVENT size ≤ 64 KiB.
- **Budget:** live objects × per-class row size is checked against `memory_budget_bytes` before growth. A hostile file can't make the player allocate beyond its budget (`AGES_ERR_OUT_OF_MEMORY` → FAILED).
- **`state_load`:**
  - every count is checked against the same limits;
  - handle indices ≤ pool caps; generations nonzero;
  - the slot table is consistent with the image sizes;
  - op offsets are monotonic.

### 11.3 Gaps in Unreal's reader (found while reading 5.9.0; the port must not carry them)

1. **`FInMemoryReplayStreamArchive::Serialize`** copies with `memcpy` from the current chunk. It assumes a read never spans two chunks and doesn't check that, so a frame crossing a chunk boundary over-reads.
   - *Ours:* frames never span chunks (the writer guarantees it), and the reader checks every read against the chunk end.
2. **`FReplayHelper::ReadDemoFrame`** applies the file's `SkipExternalOffset` / `SkipGameSpecificOffset` with `Ar.Seek(Ar.Tell() + offset)` without range checks.
   - *Ours:* every skip is checked to land inside the frame.
3. **`FReplayHelper::LoadExternalData`** sizes an allocation from the file's `ExternalDataNumBits` without a limit.
   - *Ours:* every size is checked against its kind limit **and** the remaining bytes before allocating.

### 11.4 Fuzzing (R1 owns the harness; each track owns its targets)

- **Targets:**
  - `fuzz_container` (summary + index + chunk walk + recover);
  - `fuzz_frame` (DATA payload decode into a fresh player image);
  - `fuzz_keyframe` (KEYF chain apply);
  - `fuzz_player` (whole file through create → advance/seek script);
  - `fuzz_state` (`state_load`).
- **Engine:** libFuzzer (`clang -fsanitize=fuzzer,address,undefined`) if the container's clang ships it. Otherwise a deterministic mutation driver like our: bit flips, byte sets, truncation and chunk splicing over a seed corpus. The corpus is valid files from the CLI scenarios plus `AGES_LOADER_DUMP_STATE` blobs.
- **Acceptance:** 1M executions (libFuzzer) or 100k mutations per target with no sanitizer report. Crashes found become regression files in `tests/corpus/`.

---

## 12. Unity binding (`Packages/com.twest.ages.replay`, namespace `Ages.Replay`)

The package is published as free source (EULA §4: bindings over Epic-derived code). Its `README.md` carries the fork notice, and the package licence states that the native `epic/` parts are under the UE EULA.

### 12.1 Assemblies

| asmdef | References | Defines |
|---|---|---|
| `Ages.Replay` (runtime) | `Ages` (core), Burst, Collections, Mathematics, UI Toolkit | none |
| `Ages.Replay.Ngo` | `Ages.Replay`, `Unity.Netcode.Runtime` | versionDefines: `com.unity.netcode.gameobjects` ≥ 3.0 → `AGES_REPLAY_NGO`; whole assembly `defineConstraints: AGES_REPLAY_NGO` |
| `Ages.Replay.Entities` | `Ages.Replay`, `Unity.Entities`, `Unity.NetCode`, `Unity.Transforms`, Burst | versionDefines: `com.unity.netcode` ≥ 7.0 → `AGES_REPLAY_N4E` |
| `Ages.Replay.Editor` | the above (editor only) | none |
| `Ages.Replay.Tests` | runtime + editor tests | none |

The package itself doesn't depend on any netcode package. The adapters compile only when the netcode packages are present.

### 12.2 Generated layer

`scripts/gen_bindings.py` reads `ages_replay.h` and emits:
- `Runtime/Generated/ReplayNative.cs`: structs with `[StructLayout(Sequential)]` and size asserts, the `ReplayApi` function-pointer table, and constants;
- a `SystemHandle<ReplayApi>`.

**Hand-written wrappers:**
- `NativeRecorder` and `NativePlayer`: `IDisposable`, own the handle, and check results;
- `ReplayChannelLayout`: builds `ages_replay_class_desc` from C# descriptions.

### 12.3 Recording components

- **`ReplayRecorder`** (MonoBehaviour)
  - Owns a recorder. Fields: `ReplayRecorderSettings`, output path pattern, `AutoStart`.
  - API: `StartRecording()`, `StopRecording()` (finalize + flush), `AddEvent(key, name, bytes)`, `SetMarker(...)`, `RequestKeyframe()`, `BeginSegment(name)`, `SaveClip(seconds, path)` (snapshot).
  - **As built (R4):** `SaveClip` and `Snapshot` re-record the range from playback, so a clip starts exactly where asked (times within 1/120 s). `Snapshot(seconds, trim: false)` copies the recorded bytes instead, starting at the keyframe before.
  - Sources implement `IReplaySource`:
    ```csharp
    void RegisterClasses(ReplayClassRegistry r);
    void Capture(ref ReplayFrameWriter w);   // spawns/despawns + schedules write jobs
    ```
    The recorder runs them in order each record tick.
  - Writer thread for FILE_OPS.
- **`ReplayRecorderSettings`** (ScriptableObject): storage, keyframe interval, chunk interval, ring seconds, delta keyframes + full every N, compression level, `record_every_n_ticks`, memory budget, metadata list.
- **`ReplayRecordable`** (MonoBehaviour): for objects without netcode or for extra state.
  - Class key = prefab GUID hash (baked by the importer), else the scene path hash.
  - Channels: transform (local or world) plus `ReplayChannelBinding`s. A binding maps a field or property of an unmanaged type via an `IReplayChannelCodec<T>`, or Animator parameters (BYTES, F32 interp).
  - `ReplayRecordableSource` collects them.
- **`NgoReplaySource`** (Ngo asmdef)
  - Attach next to `NetworkManager`. Records on server/host ("authoritative") or on a client ("what I saw").
  - Subscribes to `NetworkTickSystem.Tick`. On each record tick it iterates `SpawnManager.SpawnedObjectsList`:
    - **As built (R4):** the tick only marks the frame; capture runs at the end of that frame (at most one capture per frame) and the frame is stamped with game time advanced by the world's delta, as UE 5.9 does (`ReplayHelper.cpp:508`). Stamping with NGO's tick clock spaced samples unevenly and made slowed playback stutter.
    - class key = `PrefabIdHash`, key = `NetworkObjectId + 1`, owner = `OwnerClientId`, parent from the parent `NetworkObject`;
    - TRANSFORM channel 0 = world transform; `NetworkTransform` objects use their space-relative state.
    - One VARBYTES channel per `NetworkBehaviour` that has NetworkVariables. The value is the concatenation of each variable's `WriteField` into a pooled `FastBufferWriter`.
  - NetworkVariable fields are found by reflection on first sight of the type and cached. `[ReplayIgnore]` excludes a field, and `ReplaySourceSettings.maxVarBytes` caps the size.
  - Spawn/despawn come from diffing the spawned set (no internal hooks needed).
  - Optional: forward named custom messages (`CustomMessagingManager`) as events.
- **`GhostReplayRecordSystem`** (Entities asmdef; an `ISystem` in the server or client world, `[UpdateInGroup(typeof(GhostSimulationSystemGroup), OrderLast = true)]` on the server, `PresentationSystemGroup` on the client)
  - Class key = `fold((Hash128)ghostType)`, using the public explicit conversion; `fold(h) = h.u64_0 ^ h.u64_1`. For baked ghost prefabs this Hash128 is the prefab's asset GUID: the baker requires the internal `prefabId` to equal it. Key = `ghostId | spawnTick << 32`.
  - Ghost prefabs created at runtime (`GhostPrefabCreation`, UUID5 types) produce keys the generator can't predict. The catalog maps them by name at runtime via `ReplayProxyCatalog.RegisterRuntime(ghostType, prefab)`.
  - Channels from a `GhostReplayConfig` ScriptableObject: per ghost type, a list of component type names → BYTES channels. Allowed: unmanaged, no `Entity` fields, size ≤ 4096. The stable type hash is stored in each channel's name as `Type@hash` (class names are limited to 255 bytes) and validated on playback.
  - `LocalTransform` → TRANSFORM.
  - Capture is a Burst job over a query, calling `write_channel` (RANGE).
  - Frames are keyed by `NetworkTime.ServerTick`; one frame per simulated tick (prediction rollbacks re-run ticks, so record only on the final, non-rollback tick: `NetworkTime.IsFirstTimeFullyPredictingTick`).

### 12.4 Playback components

- **`ReplayPlayer`** (MonoBehaviour)
  - Fields: `ReplayPlayerSettings`, `ReplayProxyCatalog`, proxy root `Transform`.
  - Sources: path (pull model on a reader thread), `byte[]`/`ReplayAsset` (memory), or `ReplayRecorder` (attached).
  - API: `Play()`, `Pause()`, `Speed`, `Seek(t)`, `JumpToLive()`, `Loop`; events `OnObjectSpawned/Despawned`, `OnReplayEvent(name, key, bytes, fastForward)`, `OnStateChanged`.
  - Each `Update`:
    1. `advance(dt × speed)`;
    2. apply changes: spawn proxies from the catalog (pooled), despawn, push VARBYTES / BYTES values to `IReplayChannelReceiver` components on the proxy;
    3. dispatch events;
    4. schedule `sample_channel` for transforms into a `TransformAccessArray`.
- **`ReplayPlayerSettings`** (SO): buffer ahead, memory budget, fast-forward budget ms, interpolation on/off, strict version.
- **`ReplayProxyCatalog`** (SO): class key → proxy prefab + per-channel receiver mapping; a fallback proxy (a capsule + label) for unknown classes.
- **Proxy receivers:**
  - `ReplayTransformReceiver` (built in);
  - `NgoNetworkVariableMirror` (Ngo asmdef): decodes the VARBYTES channel back into a mirror of the behaviour's NetworkVariables with `ReadField` (`NetworkVariable<T>` instances owned by the mirror, never networked). Game visuals read from it through `IReplayValueSource`;
  - `GhostComponentReceiver` (Entities asmdef): hands raw component bytes to `IReplayComponentReceiver<T>` on the proxy.
- **`ReplaySpectatorCamera`:** free fly, follow object (by key), first-person of owner N, orbit; switches on replay events.
- **`ReplayTimelineUI`** (UI Toolkit, UXML/USS in the package):
  - scrub bar with keyframe ticks (`get_keyframe_times`) and marker pins (`get_markers`, grouped colours);
  - play/pause, speed (0.25×–8×), ±5 s, jump to live, time/tick display;
  - drag-to-seek, with the `PENDING` spinner while seeking.
- **`KillCam`:** a MEMORY_RING `ReplayRecorder` (ring 15 s) + an attached `ReplayPlayer` with its own proxy root and camera. `Show(victimKey, seconds)` seeks to `now − seconds` and follows the killer, then returns to live.

### 12.5 Editor tools and import pipeline

- **`.agrp` ScriptedImporter** produces a `ReplayAsset`: the bytes plus cached `ages_replay_info`, markers and class list via `inspect`. Replays dropped into Assets become playable assets (tests, cinematics). Its inspector shows the header, metadata, classes with channel tables, keyframe and marker timelines, and validation results.
- **Replay Browser** window (`Window/AGES/Replay Browser`):
  - lists `.agrp` in the configured folder and in Assets;
  - columns: name, date, duration, size, LIVE/finalized, game version;
  - actions: Play in Play Mode, Inspect, **Recover** (crashed files), **Save clip**, Reveal, Delete.
- **Proxy generator.** This is the **import pipeline from Unity data** (`ReplayProxyCatalog` inspector → "Generate proxies"):
  - *NGO:* reads the `NetworkManager`'s `NetworkPrefabsList` assets.
  - *N4E:* reads prefabs with ghost authoring.
  - For each prefab it creates a **prefab variant** under `Assets/ReplayProxies/` with networking components removed: `NetworkObject`, `NetworkBehaviour` subclasses, `NetworkTransform`, ghost authoring, rigidbodies set kinematic, colliders optional.
  - It then adds receivers (`ReplayTransformReceiver`, NetworkVariable mirrors per stripped behaviour) and fills the catalog with `class_key = PrefabIdHash` (NGO) or `fold(new Hash128(AssetDatabase.AssetPathToGUID(path)))` (N4E, the same value as the runtime `(Hash128)GhostType`). Only public API is used; the authoring `prefabId` field is internal.
  - Re-running it updates variants in place.
  - Validation lists catalog entries whose channel layout no longer matches the source prefab.
- **`GhostReplayConfig` inspector:** a ghost type picker plus a component picker filtered to replay-safe component types.
- **Hot-swap:** recorders and players hold `SystemHandle`s. `OnSwapped` re-binds memory sources (§10) and drops stale I/O. The Replay Browser shows the swap generation.

---

## 13. Licence layout (EULA)

- **`native/systems/replay/epic/*` (6 file pairs, §2.2):**
  - every file starts with the AGES derived-file header (`docs/ARCHITECTURE.md` §1a), naming UE 5.9.0, commit `3eff67728f3af055923319b71972e86b39cc77bd` and the original path(s), above Epic's copyright notice, which is kept verbatim;
  - no other licence;
  - every file listed in `docs/SOURCES.md` (replay section).
- **Our own code** (contracts, `src/`, tests, the Unity package, tools) is outside `epic/` and never includes Epic code.
- **zstd** (`native/third_party/zstd/`, BSD-3 option of its dual licence) has its `LICENSE` kept. Approved by the project for this system, recorded in SOURCES.
- **No GPL/LGPL.** The zstd GPL-2.0 option isn't taken, and zstd's `programs/` (GPL) is **not vendored**.
- **The Unity package** is free source (EULA §4) and uses no Epic product names.

---

## 14. Budgets

| Item | Budget (M1) |
|---|---|
| Record, 200 objects × transform + 64 B state, 30 Hz | ≤ 0.3 ms main thread + ≤ 0.5 ms jobs per record tick |
| Record, 10k objects | ≤ 2 ms jobs (8 workers) per record tick |
| File size, 200 moving objects @ 30 Hz | ≤ 3 MB/min after zstd (≈ 8 B per moving object per frame) |
| Seek on a 30-min file (pull model, local disk) | ≤ 150 ms to first frame (≤ 6 keyframes + ≤ 10 s fast-forward) |
| Playback sample, 10k transforms | ≤ 0.5 ms jobs |
| Player memory default | 128 MiB cap |

The R2 and R3 scenarios measure these in `ages_host_cli`. They're targets, not acceptance gates, except the file-size check.

---

## 15. Risks and open questions

1. **Coverage depends on opt-in state.** Anything a game doesn't replicate as state (cosmetic RPCs, particles, client-only logic) won't replay unless it's recorded as events. Mitigations: the NGO adapter records every NetworkVariable automatically; docs and samples show event recording for RPCs. This is the same limit any non-packet replay has.
2. **NGO hybrid mode:** with ghost prefabs, NGO object state partly lives in N4E ghosts. The NGO adapter still reads `NetworkObject` + Transform + NetworkVariables (public, mode-independent). The N4E adapter can record those ghosts too. Test both in `NgoArena`, which runs classic mode, and in an M1 should-variant with ghost prefabs.
3. **Proxy fidelity:** visuals driven by NetworkVariable `OnValueChanged` in stripped behaviours need a small receiver. The generator adds mirrors, but game code must read from them. Animation state needs an Animator channel binding.
4. **Burst + native function pointers** (spike 0). The fallback is non-Burst jobs, with the same output.
5. **Existing dependencies:** `ages_core`, the CMake helper, the loader and the CLI host, plus `gen_bindings.py` and `com.twest.ages`, don't exist yet. The track briefs give a fallback (stand-alone CMake + a minimal in-tree shim) so R1–R3 can start now, and merge onto A/C when they land.
6. **Large VARBYTES churn** (a NetworkList rewritten every tick) can bloat files. Mitigation: XOR_RLE + zstd; a per-channel `min_interval` is an M2 knob.
7. **Licence hygiene:** the playback state machine in `epic/` is substantial. Reviewers must keep the `src/`/`epic/` split honest (no copying from `epic/` into `src/`).
8. **Unity 6000.7 beta + netcode versions:** NGO 3.2.1 / N4E 7.2.0 APIs read for this design. The adapters pin by `versionDefines` and the sample manifest pins exact versions.

---
