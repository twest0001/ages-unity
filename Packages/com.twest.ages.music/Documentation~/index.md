# AGES Music

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Interactive music: standard MIDI files as songs, a music clock (tempo, bars, beats, sections), commands that wait for the next musical boundary, step sequencer patterns, stems and a sample-playing instrument.

**Status:** the native library and the C# binding are tested (see `docs/STATUS.md`). Editor tools: inspectors for every asset and component, an Instrument Editor, a Pattern Editor and a Music Debugger (`Window/AGES/Music/...`), with validation and fix buttons. Screenshots: `docs/editor-shots/music-*.png`.

## Quick start

1. Drop a `.mid` file into the project; it imports as an **AGES Song**.
2. Add **AGES / Music / Music Player** to a GameObject (it adds an `AudioSource`) and assign the song.
3. Add **AGES / Music / Music Clock** for the current bar and beat, and subscribe to `OnBeat` and `OnBar`.
4. From a script: `player.JumpToSection(1, MusicQuantize.Bar);`

Design: `docs/systems/music/DESIGN.md`.

## Editor tools

| Tool | Where | What it does |
|---|---|---|
| Song inspector | select a `.mid` file or a Song asset | Tempo, length, section timeline and track list as the library reads the file; import settings are on the `.mid` file |
| Instrument inspector and **Instrument Editor** | `Window/AGES/Music/Instrument Editor` | Key and velocity map: drop clips to add zones, drag zones and their edges, audition on a keyboard (rendered through the library) |
| Pattern inspector and **Pattern Editor** | `Window/AGES/Music/Pattern Editor` | Step grid with pages, notes, velocity, mute and ties; Play renders the pattern through an instrument |
| Music Player, Clock, Beat Sync, World inspectors | the components | Transport, bar and beat readout, section buttons, step lamps and library status in Play mode |
| **Music Debugger** | `Window/AGES/Music/Debugger` | Every player's position, section, voices and queue, plus an event log |
| Validate All | `Tools/AGES/Music/Validate All` | Checks every instrument and pattern in the project; fixes are on the inspectors and windows |
