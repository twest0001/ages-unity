// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Music.EditorTools
{
    /// <summary>The player: song, an instrument for each song track, events, and live transport in Play mode.</summary>
    [CustomEditor(typeof(AgesMusicPlayer))]
    [CanEditMultipleObjects]
    internal sealed class AgesMusicPlayerInspector : AgesInspector
    {
        StatusChip _chip;
        Label _position, _detail;
        VisualElement _transport, _sections, _tracks;
        SongReport _report;

        AgesMusicPlayer Player => (AgesMusicPlayer)target;

        protected override void BuildHeader(VisualElement header)
        {
            _chip = new StatusChip(AgesStatus.Off, "Stopped");
            header.Add(_chip);
        }

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            var source = new AgesSection("Music", "ages.music.player.music");
            source.Add(Field("song"));
            if (targets.Length == 1)
            {
                _tracks = new VisualElement();
                source.Add(_tracks);
                RebuildTracks();
                body.TrackPropertyValue(serializedObject.FindProperty("song"), _ => RebuildTracks());
            }
            else source.Add(Field("trackInstruments"));
            source.Add(Field("playOnEnable"));
            body.Add(source);

            if (targets.Length == 1)
            {
                var live = new AgesSection("Playback", "ages.music.player.live");
                _position = new Label("Bar 1 · beat 1");
                _position.AddToClassList("ages-music-big");
                _position.AddToClassList("ages-mono");
                live.Add(_position);
                _detail = new Label();
                _detail.AddToClassList("ages-muted");
                _detail.AddToClassList("ages-mono");
                live.Add(_detail);
                _transport = new VisualElement();
                _transport.AddToClassList("ages-row");
                _transport.AddToClassList("ages-wrap");
                _transport.Add(new Button(() => Player.Play()) { text = "Play" });
                _transport.Add(new Button(() => Player.Pause()) { text = "Pause" });
                _transport.Add(new Button(() => Player.Continue()) { text = "Continue" });
                _transport.Add(new Button(() => Player.Stop()) { text = "Stop" });
                live.Add(_transport);
                _sections = new VisualElement();
                _sections.AddToClassList("ages-row");
                _sections.AddToClassList("ages-wrap");
                live.Add(_sections);
                var hint = new Label("Play mode only. Section buttons jump on the next bar.");
                hint.AddToClassList("ages-muted");
                live.Add(hint);
                body.Add(live);
            }

            var events = new AgesSection("Events", "ages.music.player.events", open: false);
            events.Add(Field("OnBeat"));
            events.Add(Field("OnBar"));
            events.Add(Field("OnSection"));
            body.Add(events);

            if (targets.Length == 1) body.schedule.Execute(Tick).Every(100);
        }

        void RebuildTracks()
        {
            if (_tracks == null || target == null) return;
            _tracks.Clear();
            _report = Player.Song != null ? MusicInfo.Read(Player.Song) : null;
            var array = serializedObject.FindProperty("trackInstruments");
            if (_report == null || !_report.Ok || _report.Tracks.Count == 0)
            {
                _tracks.Add(Field("trackInstruments"));
                return;
            }
            foreach (var track in _report.Tracks.Where(t => t.Notes > 0))
            {
                int index = track.Index;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var label = new Label($"{track.Index}  {track.Name}");
                label.AddToClassList("ages-music-rowname");
                label.style.width = 140;
                row.Add(label);
                var current = index < array.arraySize ? array.GetArrayElementAtIndex(index).objectReferenceValue as AgesInstrument : null;
                var field = new ObjectField { objectType = typeof(AgesInstrument), allowSceneObjects = false, value = current };
                field.AddToClassList("ages-grow");
                field.RegisterValueChangedCallback(e =>
                {
                    serializedObject.Update();
                    if (array.arraySize <= index) array.arraySize = index + 1;
                    array.GetArrayElementAtIndex(index).objectReferenceValue = e.newValue;
                    serializedObject.ApplyModifiedProperties();
                });
                row.Add(field);
                _tracks.Add(row);
            }
        }

        void Tick()
        {
            if (target == null) return;
            bool playing = Application.isPlaying && Player.isActiveAndEnabled && Player.IsCreated;
            _transport.SetEnabled(playing);
            if (!playing)
            {
                _chip.Set(AgesStatus.Off, Application.isPlaying ? "Not created" : "Edit mode");
                _detail.text = "Enter Play mode to hear and watch this player.";
                return;
            }
            if (!Player.TryGetState(out var s)) return;
            _position.text = $"Bar {s.bar} · beat {(int)s.beat}";
            _detail.text = $"{s.bpm * s.speed:0.#} BPM · {s.numerator}/{s.denominator} · voices {s.voices} · queued {s.queue_used}/{s.queue_capacity}" +
                           (Player.LostEvents > 0 ? $" · {Player.LostEvents} events lost" : "");
            _chip.Set(s.transport == AgesMusicH.AGES_MUS_TRANSPORT_PLAYING ? AgesStatus.Ok
                      : s.transport == AgesMusicH.AGES_MUS_TRANSPORT_PAUSED ? AgesStatus.Warn : AgesStatus.Off,
                      s.transport == AgesMusicH.AGES_MUS_TRANSPORT_PLAYING ? "Playing" : s.transport == AgesMusicH.AGES_MUS_TRANSPORT_PAUSED ? "Paused" : "Stopped");
            if (_sections.childCount == 0 && _report != null && _report.Ok)
                for (int i = 0; i < _report.Sections.Count; i++)
                {
                    int section = i;
                    _sections.Add(new Button(() => Player.JumpToSection(section, MusicQuantize.Bar)) { text = _report.Sections[i].Name });
                }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (AgesMusicPlayer)target;
            if (p.Song == null)
            {
                yield return AgesIssue.Warning("No song. The player makes no music until one is set: assign a Song.", p).At("song");
                yield break;
            }
            var report = MusicInfo.Read(p.Song);
            if (!report.Ok) yield break;
            var so = new SerializedObject(p);
            var array = so.FindProperty("trackInstruments");
            foreach (var t in report.Tracks.Where(t => t.Notes > 0))
            {
                bool bound = t.Index < array.arraySize && array.GetArrayElementAtIndex(t.Index).objectReferenceValue != null;
                if (!bound)
                    yield return AgesIssue.Warning($"Song track {t.Index} ({t.Name}) has {t.Notes} notes and no instrument, so it is silent. Assign one above.", p).At("trackInstruments");
            }
        }
    }

    [CustomEditor(typeof(AgesMusicClock))]
    [CanEditMultipleObjects]
    internal sealed class AgesMusicClockInspector : AgesInspector
    {
        Label _bar, _detail;
        VisualElement _phase;

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            body.Add(Field("player"));
            body.Add(Field("latencyOffsetMs"));
            if (targets.Length != 1) return;
            var live = new AgesSection("Position", "ages.music.clock.live");
            _bar = new Label("Bar 1 · beat 1.00");
            _bar.AddToClassList("ages-music-big");
            _bar.AddToClassList("ages-mono");
            live.Add(_bar);
            var meter = new ProgressBar { title = "Phase in the beat", highValue = 1 };
            _phase = meter;
            live.Add(meter);
            _detail = new Label("Enter Play mode to see the heard position.");
            _detail.AddToClassList("ages-muted");
            live.Add(_detail);
            body.Add(live);
            body.schedule.Execute(() =>
            {
                if (target == null) return;
                var c = (AgesMusicClock)target;
                if (!Application.isPlaying || c.player == null) return;
                _bar.text = $"Bar {c.Bar} · beat {c.Beat:0.00}";
                ((ProgressBar)_phase).value = c.BeatPhase;
                _detail.text = c.Playing ? $"{c.Bpm:0.#} BPM · next beat in {c.SecondsToNextBeat * 1000f:0} ms" : "Stopped";
            }).Every(50);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesMusicClock)target;
            if (c.player == null)
                yield return AgesIssue.Warning("No player. The clock reads the position of a Music Player.", c).At("player")
                    .WithFix("Use the player on this object", () =>
                    {
                        var p = c.GetComponent<AgesMusicPlayer>();
                        if (p == null) return;
                        Undo.RecordObject(c, "Set Clock Player");
                        c.player = p;
                        EditorUtility.SetDirty(c);
                    });
        }
    }

    [CustomEditor(typeof(AgesMusicBeatSync))]
    [CanEditMultipleObjects]
    internal sealed class AgesMusicBeatSyncInspector : AgesInspector
    {
        VisualElement _lamps;
        int _count;

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            body.Add(Field("clock"));
            body.Add(Field("stepsPerBeat"));
            body.Add(Field("onStep"));
            if (targets.Length != 1) return;
            var live = new AgesSection("Steps", "ages.music.beatsync.live");
            _lamps = new VisualElement();
            _lamps.AddToClassList("ages-row");
            _lamps.AddToClassList("ages-wrap");
            live.Add(_lamps);
            body.Add(live);
            body.schedule.Execute(() =>
            {
                if (target == null) return;
                var b = (AgesMusicBeatSync)target;
                int count = 4 * b.stepsPerBeat;
                if (count != _count)
                {
                    _count = count;
                    _lamps.Clear();
                    for (int i = 0; i < count; i++)
                    {
                        var lamp = new VisualElement();
                        lamp.AddToClassList("ages-music-lamp");
                        _lamps.Add(lamp);
                    }
                }
                int current = Application.isPlaying ? b.CurrentStep : -1;
                for (int i = 0; i < _lamps.childCount; i++) _lamps[i].EnableInClassList("ages-music-lamp--on", i == current);
            }).Every(50);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (AgesMusicBeatSync)target;
            if (b.clock == null)
                yield return AgesIssue.Warning("No clock. Beat Sync fires from a Music Clock.", b).At("clock")
                    .WithFix("Use the clock on this object", () =>
                    {
                        var c = b.GetComponent<AgesMusicClock>();
                        if (c == null) return;
                        Undo.RecordObject(b, "Set Beat Sync Clock");
                        b.clock = c;
                        EditorUtility.SetDirty(b);
                    });
        }
    }

    /// <summary>The world: library status and what is registered with it.</summary>
    [CustomEditor(typeof(AgesMusicWorld))]
    internal sealed class AgesMusicWorldInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.With();
            body.Add(new NativeLibraryStatus(MusicSystem.Name, MusicStyles.Package));
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                if (target == null) return;
                var w = (AgesMusicWorld)target;
                stats.Set("Players", w.PlayerCount.ToString());
                stats.Set("Songs", w.SongCount.ToString());
                stats.Set("Instruments", w.InstrumentCount.ToString());
                stats.Set("Patterns", w.PatternCount.ToString());
                stats.Set("Samples", w.SampleCount.ToString());
                stats.Set("Attached", w.IsAttached ? "yes" : "no", w.IsAttached ? AgesStatus.Ok : AgesStatus.Off);
            }).Every(250);
            var note = new Label("Made automatically when a Music Player starts; one is enough for a scene.");
            note.AddToClassList("ages-muted");
            body.Add(note);
        }
    }
}
