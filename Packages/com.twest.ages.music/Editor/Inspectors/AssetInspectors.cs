// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Music.EditorTools
{
    /// <summary>The song: what the library read from the file (tempo, length, sections, tracks).</summary>
    [CustomEditor(typeof(AgesSong))]
    [CanEditMultipleObjects]
    internal sealed class AgesSongInspector : AgesInspector
    {
        VisualElement _info;
        int _stamp = -1;

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            if (targets.Length == 1)
            {
                _info = new VisualElement();
                body.Add(_info);
                Rebuild();
                body.schedule.Execute(() =>
                {
                    if (target == null) return;
                    var song = (AgesSong)target;
                    int stamp = song.Midi.Length * 31 + (int)(song.defaultBpm * 100) + song.countInBars * 7 + song.lengthBars;
                    if (stamp != _stamp) Rebuild();
                }).Every(500);
            }
            string path = AssetDatabase.GetAssetPath(target);
            if (path.EndsWith(".mid", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".midi", StringComparison.OrdinalIgnoreCase))
            {
                var note = new Label("Tempo, count-in, length and loop are import settings: select the .mid file to change them.");
                note.AddToClassList("ages-muted");
                note.style.whiteSpace = WhiteSpace.Normal;
                body.Add(note);
                return;
            }
            var settings = new AgesSection("Settings", "ages.music.song.settings");
            settings.Add(Field("defaultBpm"));
            settings.Add(Field("countInBars"));
            settings.Add(Field("lengthBars"));
            settings.Add(Field("loop"));
            body.Add(settings);
        }

        void Rebuild()
        {
            var song = (AgesSong)target;
            _stamp = song.Midi.Length * 31 + (int)(song.defaultBpm * 100) + song.countInBars * 7 + song.lengthBars;
            _info.Clear();
            var report = MusicInfo.Read(song);
            if (!report.Ok)
            {
                var box = new HelpBox(report.Error ?? "The song could not be read.", HelpBoxMessageType.Error);
                _info.Add(box);
                return;
            }
            var summary = new Label(song.Midi.Length == 0
                ? $"Bare clock · {report.Bpm:0.#} BPM · {report.Numerator}/{report.Denominator}"
                : $"{report.Bpm:0.#} BPM · {report.Numerator}/{report.Denominator} · {report.Bars:0.#} bars · {report.Seconds:0.#} s · {report.Tracks.Count} tracks");
            summary.AddToClassList("ages-mono");
            _info.Add(summary);

            if (report.Bars > 0)
            {
                var line = new TimelineStrip { Interactive = false };
                line.style.height = 52;
                line.SetRange(1, report.Bars + 1);
                const double TicksPerBar = 3840.0;
                line.SetRanges(report.Sections.Select(s => new TimelineStrip.Range
                {
                    Start = 1 + s.Tick / TicksPerBar,
                    End = 1 + (s.Tick + (s.Length > 0 ? s.Length : (int)(report.Bars * TicksPerBar) - s.Tick)) / TicksPerBar,
                    Label = s.Name,
                }));
                _info.Add(line);
            }
            if (report.Tracks.Count > 0)
            {
                var card = new AgesCard("Tracks");
                foreach (var t in report.Tracks)
                {
                    var row = new VisualElement();
                    row.AddToClassList("ages-row");
                    var name = new Label($"{t.Index}  {(string.IsNullOrEmpty(t.Name) ? "(unnamed)" : t.Name)}");
                    name.AddToClassList("ages-grow");
                    row.Add(name);
                    var notes = new Label(t.Notes == 0 ? "no notes" : $"{t.Notes} notes · {MusicNames.Note(t.MinNote)} to {MusicNames.Note(t.MaxNote)}");
                    notes.AddToClassList("ages-muted");
                    notes.AddToClassList("ages-mono");
                    row.Add(notes);
                    card.Add(row);
                }
                _info.Add(card);
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var song = (AgesSong)target;
            if (song.Midi.Length == 0) yield break;
            var report = MusicInfo.Read(song);
            if (!report.Ok) { yield return AgesIssue.Error(report.Error, song); yield break; }
            var sections = report.Sections.OrderBy(s => s.Tick).ToList();
            for (int i = 1; i < sections.Count; i++)
                if (sections[i].Tick == sections[i - 1].Tick)
                    yield return AgesIssue.Warning($"Sections '{sections[i - 1].Name}' and '{sections[i].Name}' start at the same tick. Edit the SECTION track in the MIDI file.", song);
            if (report.Tracks.Count(t => t.Notes > 0) == 0)
                yield return AgesIssue.Warning("The file has no notes. It plays as a clock only.", song);
        }
    }

    /// <summary>Import settings of .mid files, with Apply and Revert.</summary>
    [CustomEditor(typeof(AgesSongImporter))]
    internal sealed class AgesSongImporterEditor : ScriptedImporterEditor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.style.backgroundColor = Color.clear;
            root.Add(new PropertyField(serializedObject.FindProperty("defaultBpm")));
            root.Add(new PropertyField(serializedObject.FindProperty("countInBars")));
            root.Add(new PropertyField(serializedObject.FindProperty("lengthBars")));
            root.Add(new PropertyField(serializedObject.FindProperty("loop")));
            root.Add(new IMGUIContainer(ApplyRevertGUI)); // Apply/Revert has no UI Toolkit form
            return root;
        }
    }

    /// <summary>The instrument: sound, an envelope preview, the zone list and an audition button.</summary>
    [CustomEditor(typeof(AgesInstrument))]
    [CanEditMultipleObjects]
    internal sealed class AgesInstrumentInspector : AgesInspector
    {
        PlotView _envelope;
        int _series;

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            var sound = new AgesSection("Sound", "ages.music.instrument.sound");
            sound.Add(Field("volumeDb"));
            sound.Add(Field("attack"));
            sound.Add(Field("decay"));
            sound.Add(Field("sustain"));
            sound.Add(Field("release"));
            if (targets.Length == 1)
            {
                _envelope = new PlotView { MinY = 0, MaxY = 1, Unit = "" };
                _envelope.style.height = 130;
                _envelope.style.flexShrink = 0;
                _envelope.style.marginBottom = 6;
                _series = _envelope.AddSeries("Level", 64);
                sound.Add(_envelope);
                DrawEnvelope();
                body.TrackSerializedObjectValue(serializedObject, _ => DrawEnvelope());
            }
            body.Add(sound);

            var zones = new AgesSection("Zones", "ages.music.instrument.zones");
            zones.Add(Field("zones"));
            body.Add(zones);

            if (targets.Length == 1)
            {
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.AddToClassList("ages-wrap");
                row.Add(new Button(() => InstrumentEditorWindow.Open((AgesInstrument)target)) { text = "Open instrument editor" });
                var audition = new Button(Audition) { text = "Audition", tooltip = "Play the middle of the first zone through the library" };
                row.Add(audition);
                body.Add(row);
            }
        }

        void Audition()
        {
            try
            {
                var i = (AgesInstrument)target;
                var zone = i.zones.FirstOrDefault(z => z.clip != null);
                MusicAudition.Play(MusicPreview.Note(i, zone.clip != null ? zone.rootNote : 60, 100));
            }
            catch (Exception e) { Debug.LogWarning("Audition failed: " + e.Message); }
        }

        void DrawEnvelope()
        {
            if (_envelope == null || target == null) return;
            var i = (AgesInstrument)target;
            float hold = 0.25f * (i.attack + i.decay + i.release + 0.4f);
            float total = i.attack + i.decay + hold + i.release;
            if (total <= 0) total = 1;
            var values = new float[64];
            for (int n = 0; n < values.Length; n++)
            {
                float t = total * n / (values.Length - 1);
                float v;
                if (t < i.attack) v = i.attack > 0 ? t / i.attack : 1;
                else if (t < i.attack + i.decay) v = 1 - (1 - i.sustain) * (i.decay > 0 ? (t - i.attack) / i.decay : 1);
                else if (t < i.attack + i.decay + hold) v = i.sustain;
                else v = i.sustain * (1 - (i.release > 0 ? (t - i.attack - i.decay - hold) / i.release : 1));
                values[n] = Mathf.Clamp01(v);
            }
            _envelope.SetValues(_series, values);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => InstrumentChecks.Validate((AgesInstrument)target);
    }

    /// <summary>Instrument rules of docs/systems/music/EDITOR.md section 6, each with a fix where one exists.</summary>
    internal static class InstrumentChecks
    {
        public static IEnumerable<AgesIssue> Validate(AgesInstrument instrument)
        {
            var zones = instrument.zones;
            if (zones.Length == 0)
                yield return AgesIssue.Warning("The instrument has no zones, so it makes no sound. Drop audio clips onto the instrument editor's key map.", instrument);
            if (zones.Length > 512)
                yield return AgesIssue.Error($"{zones.Length} zones; the library takes at most 512.", instrument)
                    .WithFix("Trim to 512 zones", () => Edit(instrument, "Trim Zones", i => Array.Resize(ref i.zones, 512)));
            for (int n = 0; n < zones.Length; n++)
            {
                int index = n;
                var z = zones[n];
                string where = $"Zone {n + 1}";
                if (z.clip == null)
                {
                    yield return AgesIssue.Error($"{where} has no clip.", instrument).At($"zones.Array.data[{n}].clip")
                        .WithFix("Remove the zone", () => Edit(instrument, "Remove Zone", i => i.zones = i.zones.Where((_, k) => k != index).ToArray()));
                    continue;
                }
                if (z.minNote > z.maxNote || z.minVelocity > z.maxVelocity)
                    yield return AgesIssue.Error($"{where}: the lowest {(z.minNote > z.maxNote ? "key" : "velocity")} is above the highest.", instrument)
                        .At($"zones.Array.data[{n}]")
                        .WithFix("Swap them", () => Edit(instrument, "Swap Zone Limits", i =>
                        {
                            var zz = i.zones[index];
                            if (zz.minNote > zz.maxNote) (zz.minNote, zz.maxNote) = (zz.maxNote, zz.minNote);
                            if (zz.minVelocity > zz.maxVelocity) (zz.minVelocity, zz.maxVelocity) = (zz.maxVelocity, zz.minVelocity);
                            i.zones[index] = zz;
                        }));
                if (z.clip.channels > 2)
                    yield return AgesIssue.Error($"{where}: {z.clip.name} has {z.clip.channels} channels; the sampler plays 1 or 2.", instrument)
                        .WithFix("Force to mono", () => Reimport(z.clip, forceMono: true));
                else if (z.clip.loadType != AudioClipLoadType.DecompressOnLoad)
                    yield return AgesIssue.Error($"{where}: {z.clip.name} is not Decompress On Load, so its samples cannot be read.", instrument)
                        .WithFix("Set Decompress On Load", () => Reimport(z.clip, forceMono: false));
            }
        }

        static void Edit(AgesInstrument instrument, string name, Action<AgesInstrument> change)
        {
            Undo.RecordObject(instrument, name);
            change(instrument);
            EditorUtility.SetDirty(instrument);
        }

        static void Reimport(AudioClip clip, bool forceMono)
        {
            string path = AssetDatabase.GetAssetPath(clip);
            if (AssetImporter.GetAtPath(path) is not AudioImporter importer) return;
            var settings = importer.defaultSampleSettings;
            settings.loadType = AudioClipLoadType.DecompressOnLoad;
            importer.defaultSampleSettings = settings;
            if (forceMono) importer.forceToMono = true;
            importer.SaveAndReimport();
        }
    }

    /// <summary>The step pattern: settings, a read-only thumbnail of page 1, and a way into the editor.</summary>
    [CustomEditor(typeof(AgesPattern))]
    [CanEditMultipleObjects]
    internal sealed class AgesPatternInspector : AgesInspector
    {
        VisualElement _thumb;

        protected override void BuildBody(VisualElement body)
        {
            body.With();
            var settings = new AgesSection("Pattern", "ages.music.pattern.settings");
            foreach (var f in new[] { "pages", "stepsPerPage", "step", "loop", "autoPage" }) settings.Add(Field(f));
            body.Add(settings);
            if (targets.Length != 1) { body.Add(Field("rows")); return; }

            _thumb = new VisualElement();
            body.Add(_thumb);
            DrawThumbnail();
            body.TrackSerializedObjectValue(serializedObject, _ => DrawThumbnail());
            var rows = new AgesSection("Rows", "ages.music.pattern.rows", open: false);
            rows.Add(Field("rows"));
            body.Add(rows);
            body.Add(new Button(() => PatternEditorWindow.Open((AgesPattern)target)) { text = "Open pattern editor" });
        }

        void DrawThumbnail()
        {
            if (_thumb == null || target == null) return;
            var p = (AgesPattern)target;
            _thumb.Clear();
            int perPage = p.rows.Length / Math.Max(1, p.pages);
            var card = new AgesCard($"Page 1 · {perPage} rows · {p.stepsPerPage} steps");
            card.With();
            var grid = new VisualElement();
            grid.AddToClassList("ages-music-grid");
            for (int r = 0; r < perPage && r < 16; r++)
            {
                var row = new VisualElement();
                row.AddToClassList("ages-music-gridrow");
                for (int s = 0; s < p.stepsPerPage; s++)
                {
                    var cell = new VisualElement();
                    cell.AddToClassList("ages-music-cell");
                    cell.AddToClassList("ages-music-cell--small");
                    if ((p.rows[r].on >> s & 1) != 0) cell.AddToClassList("ages-music-cell--on");
                    else if ((p.rows[r].tie >> s & 1) != 0) cell.AddToClassList("ages-music-cell--tie");
                    row.Add(cell);
                }
                grid.Add(row);
            }
            card.Add(grid);
            _thumb.Add(card);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => PatternChecks.Validate((AgesPattern)target);
    }

    internal static class PatternChecks
    {
        public static IEnumerable<AgesIssue> Validate(AgesPattern p)
        {
            if (p.pages > 0 && p.rows.Length % p.pages != 0)
                yield return AgesIssue.Error($"{p.rows.Length} rows do not divide into {p.pages} pages.", p)
                    .WithFix("Pad with empty rows", () =>
                    {
                        Undo.RecordObject(p, "Pad Pattern Rows");
                        int per = (p.rows.Length + p.pages - 1) / p.pages;
                        var old = p.rows;
                        p.rows = new AgesPattern.Row[per * p.pages];
                        Array.Copy(old, p.rows, old.Length);
                        for (int i = old.Length; i < p.rows.Length; i++) p.rows[i] = new AgesPattern.Row { note = 60, velocity = 100 };
                        EditorUtility.SetDirty(p);
                    });
            int perPage = p.pages > 0 ? p.rows.Length / p.pages : p.rows.Length;
            if (perPage > 64)
                yield return AgesIssue.Error($"{perPage} rows a page; the library takes at most 64. Lower the rows per page in the pattern editor.", p);
            if (p.rows.Length == 0)
                yield return AgesIssue.Warning("The pattern has no rows. Open the pattern editor and add one.", p);
            if (p.stepsPerPage < 64)
                foreach (var row in p.rows)
                    if (row.on >> p.stepsPerPage != 0)
                    {
                        yield return AgesIssue.Warning($"A row has steps beyond step {p.stepsPerPage}; they never play.", p)
                            .WithFix("Clear them", () =>
                            {
                                Undo.RecordObject(p, "Clear Extra Steps");
                                ulong keep = (1UL << p.stepsPerPage) - 1;
                                for (int i = 0; i < p.rows.Length; i++) { p.rows[i].on &= keep; p.rows[i].tie &= keep; }
                                EditorUtility.SetDirty(p);
                            });
                        break;
                    }
        }
    }
}
