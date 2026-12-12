// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>What a setup run did.</summary>
    public sealed class AgesSetupResult
    {
        public readonly List<string> Package = new List<string>();
        public readonly List<string> Applied = new List<string>();
        public readonly List<string> Errors = new List<string>();
        /// <summary>Assets that did not exist before the run (deleted again by Undo).</summary>
        public readonly List<string> CreatedAssets = new List<string>();
        public int UndoGroup = -1;
        internal readonly List<Action> Reverts = new List<Action>();
        public bool Changed => Applied.Count > 0;
    }

    /// <summary>
    /// The per-system setup behind the Hub's Set up button: finds every system's steps (editor assemblies implementing
    /// <see cref="IAgesSystemSetup"/>, plus the built-in table for the systems that need only a renderer feature,
    /// a scene object or a default asset), reports whether a system is ready and runs what is open as one Undo step.
    /// Every step looks before it acts, so a second run changes nothing.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesSetups
    {
        static List<IAgesSystemSetup> s_Providers;

        /// <summary>Forget the discovered providers (tests).</summary>
        public static void Reset() => s_Providers = null;

        static List<IAgesSystemSetup> Providers()
        {
            if (s_Providers != null) return s_Providers;
            var list = new List<IAgesSystemSetup>();
            foreach (var t in TypeCache.GetTypesDerivedFrom<IAgesSystemSetup>())
            {
                if (t.IsAbstract || t.IsInterface || t.GetConstructor(Type.EmptyTypes) == null) continue;
                try { list.Add((IAgesSystemSetup)Activator.CreateInstance(t)); }
                catch (Exception e) { Debug.LogError($"[ages] Setup provider {t.Name} could not start: {e.Message}"); }
            }
            list.AddRange(AgesBuiltInSetups.Create());
            return s_Providers = list;
        }

        /// <summary>All steps of a package, done or not.</summary>
        public static List<AgesSetupStep> Steps(string package)
        {
            var steps = new List<AgesSetupStep>();
            foreach (var p in Providers().Where(p => p.Package == package))
            {
                try { steps.AddRange(p.Steps().Where(s => s != null)); }
                catch (Exception e) { Debug.LogError($"[ages] Setup of {package} could not be read: {e.Message}"); }
            }
            return steps;
        }

        /// <summary>The steps still open.</summary>
        public static List<AgesSetupStep> Pending(string package) => Steps(package).Where(s => !IsDone(s)).ToList();

        /// <summary>True when the system has any step (done or not); false means there is nothing to set up.</summary>
        public static bool HasSetup(string package) => Providers().Any(p => p.Package == package) && Steps(package).Count > 0;

        /// <summary>True when every step is done (also when there are none).</summary>
        public static bool IsReady(string package) => Pending(package).Count == 0;

        static bool IsDone(AgesSetupStep s)
        {
            try { return s.IsDone == null || s.IsDone(); }
            catch (Exception e) { Debug.LogError($"[ages] Setup check '{s.Name}' failed: {e.Message}"); return true; }
        }

        /// <summary>Runs the open steps of the packages as one Undo group. Errors are collected, not thrown.</summary>
        public static AgesSetupResult Run(params string[] packages) => Run((IEnumerable<string>)packages);

        public static AgesSetupResult Run(IEnumerable<string> packages)
        {
            var result = new AgesSetupResult();
            result.Package.AddRange(packages);
            var work = new List<(string package, AgesSetupStep step)>();
            foreach (var p in result.Package)
                foreach (var s in Pending(p)) work.Add((p, s));
            if (work.Count == 0) return result;

            var before = new HashSet<string>(AssetGuids());
            UnityEditor.Undo.IncrementCurrentGroup();
            UnityEditor.Undo.SetCurrentGroupName("Set up AGES systems");
            result.UndoGroup = UnityEditor.Undo.GetCurrentGroup();
            int progress = Progress.Start("AGES: setting up systems");
            Application.LogCallback capture = (message, stack, type) =>
            {
                if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) result.Errors.Add(message);
            };
            Application.logMessageReceived += capture;
            try
            {
                for (int i = 0; i < work.Count; i++)
                {
                    var (package, step) = work[i];
                    Progress.Report(progress, i / (float)work.Count, step.Name);
                    // A step an earlier step already did (two systems sharing a renderer feature) is skipped.
                    if (IsDone(step)) continue;
                    try
                    {
                        step.Apply();
                        result.Applied.Add(step.Name);
                        if (step.Revert != null) result.Reverts.Add(step.Revert);
                    }
                    catch (Exception e)
                    {
                        result.Errors.Add($"{package}: {step.Name}: {e.Message}");
                        Debug.LogError($"[ages] Setup step '{step.Name}' failed: {e.Message}");
                    }
                }
            }
            finally
            {
                Application.logMessageReceived -= capture;
                Progress.Finish(progress);
            }
            UnityEditor.Undo.CollapseUndoOperations(result.UndoGroup);
            AssetDatabase.SaveAssets();
            foreach (var g in AssetGuids().Where(g => !before.Contains(g))) result.CreatedAssets.Add(AssetDatabase.GUIDToAssetPath(g));
            if (result.Applied.Count > 0 && !Application.isPlaying)
                for (int i = 0; i < EditorSceneManager.sceneCount; i++)
                {
                    var scene = EditorSceneManager.GetSceneAt(i);
                    if (scene.isLoaded) EditorSceneManager.MarkSceneDirty(scene);
                }
            if (result.Applied.Count > 0)
                Debug.Log($"[ages] Set up {string.Join(", ", result.Package)}: {string.Join(", ", result.Applied)}.");
            return result;
        }

        /// <summary>Takes back a run: the Undo group, the assets the run created and every step that has a revert.</summary>
        public static void Undo(AgesSetupResult result)
        {
            if (result == null || !result.Changed) return;
            foreach (var revert in Enumerable.Reverse(result.Reverts))
                try { revert(); } catch (Exception e) { Debug.LogError($"[ages] Setup undo failed: {e.Message}"); }
            if (result.UndoGroup >= 0) UnityEditor.Undo.RevertAllDownToGroup(result.UndoGroup);
            foreach (var path in result.CreatedAssets)
                if (!AssetDatabase.IsValidFolder(path)) AssetDatabase.DeleteAsset(path);
            // Folders the run made, deepest first, when nothing is left in them.
            foreach (var folder in result.CreatedAssets.Where(AssetDatabase.IsValidFolder).OrderByDescending(f => f.Length))
                if (AssetDatabase.FindAssets("", new[] { folder }).Length == 0) AssetDatabase.DeleteAsset(folder);
            // The pipeline and renderer assets were changed back in memory; write them.
            var data = AgesFixes.DefaultRendererData();
            if (data != null) EditorUtility.SetDirty(data);
            var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
            if (pipeline != null) EditorUtility.SetDirty(pipeline);
            AssetDatabase.SaveAssets();
        }

        /// <summary>A text fingerprint of what setup changes (scene objects, AGES assets, renderer features), for tests.</summary>
        public static string Fingerprint()
        {
            var sb = new System.Text.StringBuilder();
            for (int i = 0; i < EditorSceneManager.sceneCount; i++)
            {
                var scene = EditorSceneManager.GetSceneAt(i);
                if (!scene.isLoaded) continue;
                foreach (var root in scene.GetRootGameObjects())
                    foreach (var t in root.GetComponentsInChildren<Transform>(true))
                        sb.Append(t.name).Append(':').Append(t.GetComponents<Component>().Length).Append(';');
            }
            foreach (var g in AssetGuids().OrderBy(g => g)) sb.Append(g).Append(';');
            var data = AgesFixes.DefaultRendererData();
            var features = data != null ? new SerializedObject(data).FindProperty("m_RendererFeatures") : null;
            if (features != null) sb.Append("features=").Append(features.arraySize);
            return sb.ToString();
        }

        static IEnumerable<string> AssetGuids()
        {
            string root = AgesPaths.Root;
            return AssetDatabase.IsValidFolder(root) ? AssetDatabase.FindAssets("", new[] { root }) : Array.Empty<string>();
        }
    }
}
