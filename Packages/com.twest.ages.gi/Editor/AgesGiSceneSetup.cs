// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;

namespace Ages.Gi.Editor
{
    /// <summary>Finds the scenes of the project that have no GI World and adds one with automatic objects.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class AgesGiSceneSetup
    {
        static List<string> s_Missing;
        static double s_At;

        /// <summary>Scene assets under Assets/ whose file has no AGES GI World, cached for a minute.</summary>
        public static IReadOnlyList<string> ScenesWithoutWorld(bool refresh = false)
        {
            if (s_Missing != null && !refresh && EditorApplication.timeSinceStartup - s_At < 60) return s_Missing;
            s_At = EditorApplication.timeSinceStartup;
            s_Missing = new List<string>();
            string guid = WorldScriptGuid();
            if (guid == null) return s_Missing;
            foreach (var sceneGuid in AssetDatabase.FindAssets("t:Scene", new[] { "Assets" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(sceneGuid);
                if (!HasWorld(path, guid)) s_Missing.Add(path);
            }
            return s_Missing;
        }

        public static void Invalidate() => s_Missing = null;

        static string WorldScriptGuid()
        {
            foreach (var g in AssetDatabase.FindAssets("AgesGIWorld t:MonoScript"))
                if (AssetDatabase.GUIDToAssetPath(g).EndsWith("/AgesGIWorld.cs")) return g;
            return null;
        }

        static bool HasWorld(string scenePath, string guid)
        {
            try { return File.ReadAllText(scenePath).Contains("guid: " + guid); }
            catch (IOException) { return true; }
        }

        public static IEnumerable<AgesIssue> ProjectIssues()
        {
            var open = new HashSet<string>();
            for (int i = 0; i < SceneManager.sceneCount; i++) open.Add(SceneManager.GetSceneAt(i).path);
            int others = ScenesWithoutWorld().Count(p => !open.Contains(p));
            if (others > 0)
                yield return AgesIssue.Info($"{others} other scene{(others == 1 ? "" : "s")} in the project {(others == 1 ? "has" : "have")} no GI World.")
                    .WithFix("Set up all scenes…", AgesGiScenesWindow.Open);
        }

        /// <summary>Adds a GI World with automatic objects to a scene file, unless it has one. Saves the scene.</summary>
        public static bool SetUpScene(string path)
        {
            var scene = SceneManager.GetSceneByPath(path);
            bool wasOpen = scene.IsValid() && scene.isLoaded;
            if (!wasOpen) scene = EditorSceneManager.OpenScene(path, OpenSceneMode.Additive);
            try
            {
                var go = new GameObject("GI World");
                SceneManager.MoveGameObjectToScene(go, scene);
                var world = go.AddComponent<AgesGIWorld>();
                world.AutomaticObjects = true;
                EditorSceneManager.MarkSceneDirty(scene);
                return EditorSceneManager.SaveScene(scene);
            }
            finally
            {
                if (!wasOpen) EditorSceneManager.CloseScene(scene, true);
            }
        }
    }

    /// <summary>Lists the scenes without a GI World; one button adds a GI World with automatic objects to the ticked ones.</summary>
    public sealed class AgesGiScenesWindow : EditorWindow
    {
        readonly List<(string Path, Toggle Toggle)> _rows = new List<(string, Toggle)>();
        Button _go;

        public static void Open()
        {
            var w = GetWindow<AgesGiScenesWindow>();
            w.titleContent = new GUIContent("GI: Set Up All Scenes");
            w.minSize = new Vector2(420, 260);
        }

        void CreateGUI()
        {
            var root = rootVisualElement;
            AgesStyles.Apply(root);
            root.style.paddingLeft = root.style.paddingRight = root.style.paddingTop = 6;
            root.Add(new Label("Add a GI World with automatic objects to these scenes. Each scene is opened, saved and closed; scenes you have open stay open.")
                { style = { whiteSpace = WhiteSpace.Normal, marginBottom = 6 } });
            var list = new ScrollView { style = { flexGrow = 1 } };
            root.Add(list);
            foreach (var path in AgesGiSceneSetup.ScenesWithoutWorld(true))
            {
                var t = new Toggle(path) { value = true };
                _rows.Add((path, t));
                list.Add(t);
            }
            if (_rows.Count == 0) list.Add(new Label("Every scene in the project already has a GI World."));
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            _go = new Button(Run) { text = "Set up scenes" };
            _go.SetEnabled(_rows.Count > 0);
            bar.Add(_go);
            root.Add(bar);
        }

        void Run()
        {
            var chosen = _rows.Where(r => r.Toggle.value).Select(r => r.Path).ToList();
            int task = Progress.Start("AGES GI: set up scenes");
            int done = 0;
            using (AgesUndo.Group("Set up GI in scenes"))
                foreach (var path in chosen)
                {
                    Progress.Report(task, (float)done++ / chosen.Count, path);
                    try { AgesGiSceneSetup.SetUpScene(path); }
                    catch (Exception e) { Debug.LogException(e); }
                }
            Progress.Remove(task);
            AgesGiSceneSetup.Invalidate();
            Debug.Log($"[ages:gi] added a GI World to {chosen.Count} scene(s)");
            Close();
        }
    }
}
