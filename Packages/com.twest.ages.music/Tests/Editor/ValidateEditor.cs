// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.EditorKit;
using Ages.Music.EditorTools;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Music.Tests
{
    /// <summary>
    /// The music editor tools: library song report, audition renders, validation fixes,
    /// inspector construction, and undo and redo of one edit in each inspector:
    ///   -executeMethod Ages.Music.Tests.ValidateEditor.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ValidateEditor
    {
        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        static int s_Failures;

        static void Report(string name, bool ok, string detail)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} music.editor.{name} | {detail}");
        }

        public static int Check()
        {
            s_Failures = 0;
            var made = new System.Collections.Generic.List<Object>();
            try
            {
                var song = Make<AgesSong>(made);
                song.Midi = ValidatePlayback.Midi();
                var report = MusicInfo.Read(song);
                Report("song_report", report.Ok && report.Tracks.Count(t => t.Notes == 8) == 1 && Mathf.Abs(report.Bpm - 140) < 0.1f && report.Bars >= 2,
                       report.Ok ? $"{report.Bpm} bpm, {report.Bars} bars, {report.Tracks.Count} tracks" : report.Error);
                var broken = Make<AgesSong>(made);
                broken.Midi = new byte[] { 1, 2, 3, 4 };
                Report("song_report_rejects_bad_file", !MusicInfo.Read(broken).Ok, "a file that is not MIDI is reported, not thrown");

                var clip = AudioClip.Create("sine", 24000, 1, 48000, false);
                clip.SetData(Enumerable.Range(0, 24000).Select(i => 0.8f * Mathf.Sin(2 * Mathf.PI * 261.63f * i / 48000f)).ToArray(), 0);
                clip.hideFlags = HideFlags.HideAndDontSave;
                made.Add(clip);
                var instrument = Make<AgesInstrument>(made);
                instrument.zones = new[] { new AgesInstrument.Zone { clip = clip, rootNote = 60, minNote = 0, maxNote = 127, minVelocity = 1, maxVelocity = 127 } };
                float note = MusicPreview.Peak(MusicPreview.Note(instrument, 60, 100));
                Report("audition_note", note > 0.05f, $"peak {note:0.00}");
                var pattern = Make<AgesPattern>(made);
                pattern.rows = new[] { new AgesPattern.Row { note = 60, velocity = 100, on = 0b1000100010001 } };
                float steps = MusicPreview.Peak(MusicPreview.Pattern(pattern, instrument, 2));
                Report("audition_pattern", steps > 0.05f, $"peak {steps:0.00}");
                var silent = Make<AgesInstrument>(made);
                Report("audition_without_zones_is_silent", MusicPreview.Peak(MusicPreview.Note(silent, 60, 100)) < 0.0001f, "an instrument with no zones renders silence");

                var bad = Make<AgesInstrument>(made);
                bad.zones = new[] { new AgesInstrument.Zone { clip = null, minNote = 10, maxNote = 20, minVelocity = 1, maxVelocity = 127 },
                                    new AgesInstrument.Zone { clip = clip, minNote = 50, maxNote = 40, minVelocity = 1, maxVelocity = 127 } };
                var issues = InstrumentChecks.Validate(bad).ToList();
                Report("instrument_issues", issues.Count(i => i.Severity == AgesSeverity.Error) == 2 && issues.All(i => i.Fix != null), $"{issues.Count} issues, each with a fix");
                foreach (var issue in Enumerable.Reverse(issues)) issue.Fix();
                Report("instrument_fixes", !InstrumentChecks.Validate(bad).Any(i => i.Severity == AgesSeverity.Error) && bad.zones.Length == 1 && bad.zones[0].minNote == 40,
                       $"after the fixes: {bad.zones.Length} zone, keys {bad.zones[0].minNote} to {bad.zones[0].maxNote}");
                var odd = Make<AgesPattern>(made);
                odd.pages = 2;
                odd.rows = new AgesPattern.Row[3];
                Report("pattern_pad_fix", PatternChecks.Validate(odd).Any(i => i.Fix != null) && Fixed(odd), $"{odd.rows.Length} rows after the fix");

                var go = new GameObject("music editor check");
                made.Add(go);
                var player = go.AddComponent<AgesMusicPlayer>();
                var clock = go.AddComponent<AgesMusicClock>();
                var sync = go.AddComponent<AgesMusicBeatSync>();
                var world = go.AddComponent<AgesMusicWorld>();
                var all = new Object[] { song, instrument, pattern, player, clock, sync, world };
                int built = 0;
                foreach (var target in all)
                {
                    var editor = UnityEditor.Editor.CreateEditor(target);
                    try
                    {
                        var root = editor.CreateInspectorGUI();
                        if (root != null && root.Query<VisualElement>().ToList().Count > 5) built++;
                    }
                    finally { Object.DestroyImmediate(editor); }
                }
                Report("inspectors", built == all.Length, $"{built} of {all.Length} inspectors built");

                int undone = 0;
                undone += Undoes(instrument, "volumeDb", so => so.floatValue = -9f, so => so.floatValue);
                undone += Undoes(pattern, "pages", so => so.intValue = 3, so => so.intValue);
                undone += Undoes(player, "playOnEnable", so => so.boolValue = false, so => so.boolValue ? 1 : 0);
                undone += Undoes(clock, "latencyOffsetMs", so => so.floatValue = 40f, so => so.floatValue);
                undone += Undoes(sync, "stepsPerBeat", so => so.intValue = 4, so => so.intValue);
                undone += Undoes(song, "defaultBpm", so => so.floatValue = 99f, so => so.floatValue);
                Report("undo", undone == 6, $"{undone} of 6 edits undid and redid");
            }
            catch (Exception e) { Report("exception", false, e.ToString()); }
            finally { foreach (var o in made) if (o != null) Object.DestroyImmediate(o); }
            Debug.Log(s_Failures == 0 ? "AGES-PASS music editor tools" : $"AGES-FAIL music editor tools | {s_Failures} failed");
            return s_Failures;
        }

        static T Make<T>(System.Collections.Generic.List<Object> made) where T : ScriptableObject
        {
            var o = ScriptableObject.CreateInstance<T>();
            o.hideFlags = HideFlags.HideAndDontSave;
            made.Add(o);
            return o;
        }

        static bool Fixed(AgesPattern p)
        {
            foreach (var issue in PatternChecks.Validate(p).ToList()) issue.Fix?.Invoke();
            return p.rows.Length == 4 && !PatternChecks.Validate(p).Any(i => i.Severity == AgesSeverity.Error);
        }

        // Edit through a SerializedObject, undo it, redo it.
        static int Undoes(Object target, string path, Action<SerializedProperty> set, Func<SerializedProperty, float> read)
        {
            var so = new SerializedObject(target);
            var property = so.FindProperty(path);
            float before = read(property);
            Undo.IncrementCurrentGroup();
            set(property);
            so.ApplyModifiedProperties();
            float after = read(so.FindProperty(path));
            Undo.IncrementCurrentGroup();
            Undo.PerformUndo();
            so.Update();
            float undone = read(so.FindProperty(path));
            Undo.PerformRedo();
            so.Update();
            float redone = read(so.FindProperty(path));
            bool ok = after != before && Mathf.Approximately(undone, before) && Mathf.Approximately(redone, after);
            if (!ok) Debug.Log($"  undo of {target.GetType().Name}.{path}: before {before}, after {after}, undone {undone}, redone {redone}");
            return ok ? 1 : 0;
        }
    }
}
