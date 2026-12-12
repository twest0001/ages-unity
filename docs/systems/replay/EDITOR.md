# Replay: editor tools (`com.twest.ages.replay`)

*Follows `docs/EDITOR-UX.md`; built on `com.twest.ages.editor`. Data: `docs/systems/replay/DESIGN.md` §12. The runtime `ReplayTimelineUI` (UXML/USS) is a player UI and keeps its own look; the editor tools here reuse the kit's `TimelineStrip` with the same marker colours.*

Menu roots: `Window/AGES/Replay/Replay Browser` (DESIGN's `Window/AGES/Replay Browser` moves under the system folder), `Window/AGES/Replay/Replay Debugger`, `Tools/AGES/Replay/…` (Generate Proxies, Validate Catalog), `Assets/Create/AGES/Replay/…` (Recorder Settings, Player Settings, Proxy Catalog, Ghost Replay Config), `GameObject/AGES/Replay/…` (Recorder, Player, Kill Cam), `Component/AGES/Replay/…`.

## 1. Workflow

1. Add a `ReplayRecorder` (and `NgoReplaySource` next to the `NetworkManager`, or `ReplayRecordable` on plain objects). Settings asset with sensible defaults.
2. `ReplayProxyCatalog` → **Generate proxies** (prefab variants without networking).
3. Play, record; files land in the configured folder.
4. `Window/AGES/Replay/Replay Browser`: find, inspect, play, recover, save clips. Drop a `.agrp` into Assets to make it a `ReplayAsset`.
5. In Play mode, `Replay Debugger` shows the player state, buffering and spawned proxies.

## 2. Assets and inspectors

| Type | Layout |
|---|---|
| `ReplayAsset` (`.agrp` importer) | Header (format version, game version, duration, ticks, size, finalized/LIVE chip) · metadata table · **timeline** (`TimelineStrip`: keyframe ticks, marker pins coloured by group, segments as ranges) · classes table (class key, name, channels with kinds and sizes; click a class → its proxy in the catalog) · validation `IssueList` (container and stream checks from `inspect`) · "Play in Play Mode", "Reveal" |
| `ReplayRecorderSettings` | storage (file / memory ring), keyframe and chunk intervals (s), ring seconds, delta keyframes + full every N, compression level, record every N ticks, memory budget (MiB), metadata list; a live "≈ MB per minute" estimate from the current values |
| `ReplayPlayerSettings` | buffer ahead, memory budget, fast-forward budget (ms), interpolation, strict version |
| `ReplayProxyCatalog` | class → proxy prefab table with search and drag-drop of prefabs · fallback proxy · **Generate proxies** (sources: NGO prefab lists, N4E ghost prefabs) as a background task with a result list · validation: entries whose channel layout no longer matches the source prefab ("Regenerate this proxy") |
| `GhostReplayConfig` | ghost type picker + component picker filtered to replay-safe types (unmanaged, no `Entity` fields, ≤ 4 KiB), size shown per component |
| `ReplayRecorder` | settings, output pattern (with a preview of the next file name), auto start · Play mode: recording chip, elapsed, bytes, frames, keyframes, writer queue · Start/Stop/Mark/Save clip buttons |
| `ReplayPlayer` | source, settings, catalog, proxy root · Play mode: transport (play/pause/speed/±5 s/live) driving the same API as the runtime UI, plus a `TimelineStrip` scrubber |
| `ReplayRecordable` | channel bindings list (field/property picker by type, codec) |

## 3. Windows

### 3.1 Replay Browser (`Window/AGES/Replay/Replay Browser`)
```
┌ Replay Browser  Folder [Replays/ ▾] [+ Assets]  [search]                       [● replay gen 1] [?] ┐
├──────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ name                 │ date              │ duration │ size     │ state      │ game version             │  MultiColumnListView,
│ arena_2026-12-10_18… │ 2026-12-10 18:02  │ 12:41    │ 38.2 MiB │ ● final    │ 0.3.1                    │  sortable
│ arena_2026-12-10_19… │ 2026-12-10 19:40  │ 03:02    │  9.0 MiB │ ▲ crashed  │ 0.3.1   [Recover]        │
├──────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ Selected: timeline (keyframes, markers) · classes 14 · markers 31                                      │
│ [Play in Play Mode] [Inspect] [Save clip… 30 s before marker ▾] [Reveal] [Delete → confirm inline]     │
└──────────────────────────────────────────────────────────────────────────────────────────────────────┘
```
Recover and Save clip run as background tasks; Delete uses the inline confirm, never a modal.

### 3.2 Replay Debugger (`Window/AGES/Replay/Replay Debugger`, Play mode)
Target: `HandlePicker` over live `ReplayPlayer`s and `ReplayRecorder`s. Data: player state, `get_recorder_stats`, buffered range, spawned objects.
```
┌ Replay Debugger  [Target: KillCam player ▾]                                    [● replay gen 1] [?] ┐
│ State ● Playing 1.0×   t 41.20 s / 63.00 s   buffered ▓▓▓▓▓▓▓░░ (to 52.0 s)   PENDING ○             │
│ TimelineStrip: keyframes, markers, buffered range, playhead (drag = Seek)                            │
│ PlotView: bytes read/s, fast-forward ms per seek                                                     │
│ Objects [search]: key │ class │ owner │ proxy (click → select in Hierarchy) │ channels                 │
│ Events log (LogView-style), native log pinned to "replay"                                            │
└──────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

## 4. Scene view

- Gizmos on proxies (selected): key and class label, interpolation ghost.
- Overlay "AGES Replay" in Play mode: transport (play/pause, ±5 s, speed) and a compact timeline, so a replay can be driven from the Scene view; spectator camera mode dropdown (free / follow / first-person / orbit).

## 5. Validation (with fixes)

| Check | Fix |
|---|---|
| Catalog entry stale vs. source prefab | "Regenerate proxy" |
| Class in a replay with no catalog entry | "Add with fallback proxy" / "Generate proxies" |
| Ghost component not replay-safe | "Remove component" |
| Recorder with no source | "Add NGO source" / "Add Recordable source" |
| Replay file truncated | "Recover" |

## 6. Build order

1. `.agrp` importer inspector (header, timeline, classes, validation).
2. Recorder/Player/settings inspectors with Play-mode transport.
3. Replay Browser.
4. Proxy catalog inspector + generator.
5. Replay Debugger and overlay.
