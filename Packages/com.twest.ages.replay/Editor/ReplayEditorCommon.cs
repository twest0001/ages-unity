// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Replay.Editor
{
    public static class ReplayEditorCommon
    {
        public const string Package = "com.twest.ages.replay";
        public const string Docs = "Packages/com.twest.ages.replay/Documentation~/index.md";

        public static string Bytes(double bytes) => StatsPanel.Bytes(bytes);

        public static string Clock(double seconds)
        {
            seconds = Math.Max(0, seconds);
            int m = (int)(seconds / 60);
            return $"{m}:{seconds - 60 * m:00.0}";
        }

        /// <summary>The first catalog of the project, preferring one with entries.</summary>
        public static ReplayProxyCatalog FindCatalog() =>
            AssetDatabase.FindAssets("t:" + nameof(ReplayProxyCatalog))
                .Select(g => AssetDatabase.LoadAssetAtPath<ReplayProxyCatalog>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(c => c != null)
                .OrderByDescending(c => c.entries.Count).FirstOrDefault();

        /// <summary>Fills a TimelineStrip from a description (keyframes, markers, one range).</summary>
        public static void FillTimeline(TimelineStrip strip, ReplayDescription d)
        {
            strip.SetRange(d.start, d.start + Math.Max(0.001, d.duration));
            strip.SetKeys(d.keyframes);
            strip.SetMarkers(d.markers.Select(m => new TimelineStrip.Marker
            {
                Time = m.start,
                Label = m.name,
                Color = (int)(AgesCore.NameId(m.group ?? "") % 3),
            }));
            strip.SetRanges(new[] { new TimelineStrip.Range { Start = d.start, End = d.start + d.duration, Label = "" } });
        }

        public static VisualElement Row(params string[] cells)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            for (int i = 0; i < cells.Length; i++)
            {
                var label = new Label(cells[i]) { tooltip = cells[i] };
                label.AddToClassList("ages-grow");
                label.AddToClassList("ages-ellipsis");
                label.style.flexBasis = 0;
                if (i == 0) label.AddToClassList("ages-bold");
                row.Add(label);
            }
            return row;
        }

        public static void FillClasses(VisualElement parent, ReplayDescription d)
        {
            parent.Clear();
            if (d.classes.Length == 0) parent.Add(new Label("No classes"));
            foreach (var c in d.classes)
            {
                var section = new AgesSection($"{c.name}  ·  {c.channels.Length} channels", null, false);
                section.Add(Row("Class key", c.classKey.ToString("x16")));
                foreach (var ch in c.channels)
                    section.Add(Row($"{ch.nameId:x8}", ch.kind.ToString(), $"{ch.size} B"));
                parent.Add(section);
            }
        }

        public static void FillMarkers(VisualElement parent, ReplayDescription d, Action<double> clicked = null)
        {
            parent.Clear();
            if (d.markers.Length == 0) parent.Add(new Label("No markers"));
            foreach (var m in d.markers)
            {
                var row = Row(Clock(m.start - d.start), m.name, m.group);
                if (clicked != null)
                {
                    double t = m.start;
                    row.RegisterCallback<ClickEvent>(_ => clicked(t));
                    row.tooltip = "Click to move the playhead here";
                }
                parent.Add(row);
            }
        }

        public static IEnumerable<(string, string)> Facts(ReplayDescription d)
        {
            yield return ("Name", d.friendlyName);
            yield return ("Game version", d.gameVersion);
            yield return ("Recorded", d.createdUnixMs > 0 ? d.Created.ToString("yyyy-MM-dd HH:mm") : "unknown");
            yield return ("Duration", $"{d.duration:0.00} s");
            yield return ("Size", Bytes(d.fileSize));
            yield return ("Tick rate", $"{d.tickRate} Hz");
            yield return ("Keyframes", $"{d.keyframes.Length}, every {d.keyframeInterval:0.##} s");
            yield return ("Segments", d.segmentCount.ToString());
            yield return ("State", d.live ? "being written" : d.finalized ? "final" : "not finalized");
            yield return ("Format", $"{d.formatVersion} (codec {d.codecVersion}{(d.deltaKeyframes ? ", delta keyframes" : "")})");
            foreach (var m in d.metadata) yield return (m.key, m.value);
        }

        public static bool SupportedPlatform =>
            Application.platform == RuntimePlatform.LinuxEditor || Application.platform == RuntimePlatform.WindowsEditor;
    }

    /// <summary>"Play in Play Mode": enter Play mode with a player, camera and timeline for one file.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ReplayPlayModeLauncher
    {
        const string Key = "Ages.Replay.PlayFile";

        public static void Play(string path)
        {
            SessionState.SetString(Key, Path.GetFullPath(path));
            Hook();
            if (EditorApplication.isPlaying) Spawn();
            else EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            EditorApplication.playModeStateChanged -= OnState;
            EditorApplication.playModeStateChanged += OnState;
        }

        static void OnState(PlayModeStateChange change)
        {
            if (change == PlayModeStateChange.EnteredPlayMode) Spawn();
        }

        static void Spawn()
        {
            string path = SessionState.GetString(Key, "");
            if (path.Length == 0) return;
            SessionState.EraseString(Key);

            var player = new GameObject("Replay player (editor)").AddComponent<ReplayPlayer>();
            player.catalog = FindOrNull();
            var ui = new GameObject("Replay timeline (editor)").AddComponent<ReplayTimelineUI>();
            ui.player = player;

            var camera = Camera.main;
            if (camera == null)
            {
                camera = new GameObject("Replay camera (editor)").AddComponent<Camera>();
                camera.transform.SetPositionAndRotation(new Vector3(0, 12, -18), Quaternion.Euler(30, 0, 0));
            }
            if (!camera.TryGetComponent<ReplaySpectatorCamera>(out var spectator))
                spectator = camera.gameObject.AddComponent<ReplaySpectatorCamera>();
            spectator.player = player;
            spectator.mode = ReplayCameraMode.Free;

            try
            {
                player.Open(path);
                player.Play();
                Selection.activeGameObject = player.gameObject;
            }
            catch (Exception e)
            {
                Debug.LogError($"[ages:replay] cannot play {path}: {e.Message}");
            }
        }

        static ReplayProxyCatalog FindOrNull() => ReplayEditorCommon.FindCatalog();
    }

    static class ReplayMenus
    {
        const string GameObjectMenu = "GameObject/AGES/Replay/";

        static GameObject Create(MenuCommand command, string name, params Type[] components)
        {
            var go = new GameObject(name, components);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
            return go;
        }

        [MenuItem(GameObjectMenu + "Recorder", false, 10)]
        static void Recorder(MenuCommand c) => Create(c, "Replay Recorder", typeof(ReplayRecorder), typeof(ReplayRecordableSource));

        [MenuItem(GameObjectMenu + "Player", false, 11)]
        static void Player(MenuCommand c)
        {
            var go = Create(c, "Replay Player", typeof(ReplayPlayer));
            go.GetComponent<ReplayPlayer>().catalog = ReplayEditorCommon.FindCatalog();
        }

        [MenuItem(GameObjectMenu + "Kill Cam", false, 12)]
        static void KillCamera(MenuCommand c)
        {
            var go = Create(c, "Kill Cam", typeof(KillCam));
            var child = new GameObject("Kill cam camera", typeof(Camera));
            child.transform.SetParent(go.transform, false);
            var cam = child.GetComponent<Camera>();
            cam.enabled = false;
            cam.depth = 10;
            var kill = go.GetComponent<KillCam>();
            kill.killCamera = cam;
            kill.liveCamera = Camera.main;
            kill.catalog = ReplayEditorCommon.FindCatalog();
            kill.recorder = UnityEngine.Object.FindAnyObjectByType<ReplayRecorder>();
        }
    }
}
