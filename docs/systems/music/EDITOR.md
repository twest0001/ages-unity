# Music: editor plan

Per EDITOR-UX §14. **Built and tried in Unity** (audit, editor checks and dark and light screenshots in `docs/editor-shots/music-*.png`): the inspectors, the Instrument Editor, the Pattern Editor, the Music Debugger, validation with fixes, icons, and the Create and GameObject menu entries. Not built: the on-screen keyboard shows no velocity, zone edges snap to whole keys only, the Debugger has no `player_lookahead` timeline, the `audiograph` bridge, the shortcut keys and the Unity Search provider. The plan below is the original design.

## 1. Workflow

1. **Create:** drop a `.mid` file into the project (it imports as an `AgesSong`), or create a bare-clock song. Create an `AgesInstrument` and drag audio clips onto it.
2. **Author:** map clips to keys in the Instrument editor; write step patterns in the Pattern editor; name sections with a `SECTION` track in the MIDI file.
3. **Place:** `GameObject/AGES/Music/Music Player`, pick the song, give each track an instrument. Add `AgesMusicClock` and `AgesMusicBeatSync` where gameplay needs the beat.
4. **Test in Play mode:** transport buttons on the player inspector; jump sections on the next bar; watch the Debugger.
5. **Debug:** Debugger window for position, queued commands, voices, events and lost events.
6. **Ship:** the shared EULA gate must be accepted; the build carries the notice and licence file.

## 2. Assets and components

| Type | Inspector, top to bottom |
|---|---|
| `AgesSong` / importer | Import settings (default tempo, count-in bars, length in bars, loop) with Apply/Revert; timeline of bars, sections and chords; tempo and signature; track list (name, notes, key range); preview transport |
| `AgesInstrument` | Volume; envelope with curve preview; zone list; "Open Instrument editor"; validation box |
| `AgesPattern` | Pages, steps per page, step length, loop, auto page; read-only grid thumbnail; "Open Pattern editor" |
| `AgesMusicPlayer` | Song; one row per song track with an instrument field; play on enable; events; in Play mode: transport, bar:beat, section buttons |
| `AgesMusicClock` | Player; latency offset; in Play mode: bar, beat, phase bar, tempo |
| `AgesMusicBeatSync` | Clock; steps per beat; `onStep`; in Play mode: a lamp per step |

Create menu `Assets/Create/AGES/Music/…`. Every type has an icon and `[HelpURL]`.

## 3. Windows

All are `AgesWindow`s with no modal dialogs.

**Instrument editor**: `Window/AGES/Music/Instrument Editor`. Data: the asset; a preview player (`player_create`, `NOTE_ON`/`NOTE_OFF` through `player_post`).

```
[instrument field] [audition: on]                                  [help]
+-- velocity x key map ------------------------------+-- selected zone --+
| 127 |      [====C3====][====C4====]                | clip, root, keys  |
|     |      [====C3 soft====]                       | velocity, gain    |
|   1 |                                              | pan, loop         |
+-----+----------------------------------------------+-------------------+
| on-screen keyboard (click to play)                                     |
```

Drag clips onto a key to add a zone; drag zone edges to resize; Delete removes; every change is undoable.

**Pattern editor**: `Window/AGES/Music/Pattern Editor`. Data: the asset; `pattern_register` on change; `SET_PATTERN` and `player_state` for live play.

```
[pattern field] [instrument] [play] [stop]   page < 1 2 3 4 >   step [1/16]
| note | vel | mute | 1 . . . 2 . . . 3 . . . 4 . . .                    |
| C2   | 100 |  [ ] | x - . . . . . . x . . . . . . .                    |
| D2   |  90 |  [ ] | . . . . x . . . . . . . x . . .                    |
[+ row]                                          x = on, - = tie
```

**Music Debugger**: `Window/AGES/Music/Debugger`. Data: `player_state`, `player_lookahead`, the player's event ring and `LostEvents`, the system handle (build id, generation).

```
players | bar:beat  section  tempo  voices  queue  lost
--------+------------------------------------------------
selected: timeline with the playhead and the next 500 ms of events
event log (filter by kind) | library: build, generation, last swap
```

The Song inspector's timeline and track list read `song_info`, `song_tracks`, `song_markers` and `song_convert`.

Editor preview audio in edit mode (a hidden `AudioSource` fed from `render_range`) needs a check in Unity before the preview buttons are designed around it.

## 4. Overlays, gizmos, handles

None: the system has no spatial data. A player with a spatialised `AudioSource` shows Unity's own gizmo.

## 5. Graph editors

None.

## 6. Validation and fixes

| Rule | Fix button |
|---|---|
| Zone with no clip | Remove the zone |
| Clip not Decompress On Load (its samples cannot be read) | Change the import setting |
| Clip with more than 2 channels | Set Force To Mono |
| Zone with min above max (key or velocity) | Swap them |
| Song track has notes and the player has no instrument for it | Select the field |
| Two `SECTION` tracks that overlap | none: edit the MIDI file |
| Pattern rows not a multiple of pages | Pad with empty rows |
| Over a library limit (512 zones, 64 rows, 64 steps, 16 pages) | Trim |
| Player build with the EULA not accepted | Open the acceptance page (shared gate) |

## 7. Build order

1. Player inspector transport and bar:beat readout (shows the system working).
2. Song inspector timeline and track list.
3. Debugger window.
4. Instrument editor.
5. Pattern editor.
6. Icons, validation, screenshots in `docs/editor-shots/music-*.png`.
