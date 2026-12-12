// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch checks: -batchmode -executeMethod Ages.Ability.EditorTools.Validation.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Ability.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // one batch run
    public static class Validation
    {
        public const string ArenaFolder = "Assets/AgesSamples/AbilityArena";
        const string ArenaScene = ArenaFolder + "/AbilityArena.unity";
        const string Golden = ArenaFolder + "/Validation/golden.json";
        const int Frames = 600, SwapFrame = 300, CheckEvery = 60, CrowdActors = 10000, CrowdFrames = 120;
        const float Dt = 1f / 60f, CrowdBudgetMs = 6f;

        [Serializable]
        sealed class GoldenFile
        {
            public string id;
            public int frames;
            public List<string> checksums = new List<string>();
        }

        static int s_Failures;

        static void Result(bool ok, string what)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {what}");
        }

        [MenuItem("Tools/AGES/Abilities/Validate All")]
        public static void ValidateAllAssets()
        {
            s_Failures = 0;
            CheckAssets();
            Exit(Report());
        }

        public static void Run() => Exit(Check());

        /// <summary>Every check of <see cref="Run"/>, without closing the editor.</summary>
        public static bool Check()
        {
            s_Failures = 0;
            var errors = new List<string>();
            void OnLog(string text, string stack, LogType type)
            {
                if (type != LogType.Log && type != LogType.Warning) errors.Add(text);
            }
            Application.logMessageReceived += OnLog;
            try
            {
                CheckAssets();
                Result(AgesEditorAudit.Print("com.twest.ages.ability"), "editor audit com.twest.ages.ability");
                Result(AgesWindowCapture.OpenEachWindow(), "editor windows open, build and close");
                CheckScene();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Result(false, "validation threw " + e.GetType().Name);
            }
            finally { Application.logMessageReceived -= OnLog; }
            Result(errors.Count == 0, errors.Count == 0 ? "no errors in the log" : $"{errors.Count} errors in the log, first: {errors[0]}");
            return Report();
        }

        static bool Report()
        {
            Debug.Log(s_Failures == 0 ? "AGES-PASS ability validation" : $"AGES-FAIL ability validation ({s_Failures} failed)");
            return s_Failures == 0;
        }

        static void Exit(bool ok)
        {
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        static void CheckAssets()
        {
            var assets = AbilityProject.Assets();
            var problems = AbilityProject.Link(assets, AbilityProject.MergedTags(), AbilityProject.MergedCues());
            foreach (var p in problems)
            {
                string where = p.Asset != null ? AssetDatabase.GetAssetPath(p.Asset) : "(project)";
                if (p.Error) Debug.LogWarning($"{where}: {p.Message}", p.Asset);
                else Debug.Log($"warning: {where}: {p.Message}", p.Asset);
            }
            int errors = problems.Count(p => p.Error);
            Result(errors == 0, $"assets: {assets.Count} cooked and linked, {errors} errors, {problems.Count - errors} warnings");

            var known = Importers.KnownTags();
            var clips = AssetDatabase.FindAssets("t:AnimationClip", new[] { "Assets" })
                .Select(g => AssetDatabase.LoadAssetAtPath<AnimationClip>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(c => c != null).SelectMany(c => Importers.CheckClip(c, known)).ToList();
            foreach (var c in clips) Debug.LogWarning(c);
            Result(clips.Count == 0, $"animation events: {clips.Count} problems");
        }

        static IAbilityValidationScene OpenArena()
        {
            EditorSceneManager.OpenScene(ArenaScene, OpenSceneMode.Single);
            return UnityEngine.Object.FindObjectsByType<MonoBehaviour>().OfType<IAbilityValidationScene>().FirstOrDefault();
        }

        static List<string> Fight(IAbilityValidationScene scene, bool swap, out bool swapped, out bool bursted)
        {
            var sums = new List<string>();
            swapped = false;
            var world = scene.Begin();
            world.AutoStep = false;
            for (int frame = 1; frame <= Frames; frame++)
            {
                if (swap && frame == SwapFrame)
                {
                    var record = HotSwap.Swap("ability");
                    swapped = record != null && record.Succeeded;
                }
                scene.Tick(Dt);
                if (frame % CheckEvery == 0) sums.Add(scene.Checksum().ToString("x16"));
            }
            bursted = world.LastJobWasBursted;
            scene.End();
            return sums;
        }

        static void CheckScene()
        {
            if (!File.Exists(ArenaScene))
            {
                Result(false, "the Ability Arena sample is missing at " + ArenaScene);
                return;
            }
            var scene = OpenArena();
            if (scene == null)
            {
                Result(false, "the Arena scene has no IAbilityValidationScene");
                return;
            }
            var first = Fight(scene, false, out _, out bool bursted);
            var second = Fight(OpenArena(), false, out _, out _);
            Result(first.SequenceEqual(second), $"fight is deterministic over {Frames} frames");

            if (!File.Exists(Golden))
            {
                Directory.CreateDirectory(Path.GetDirectoryName(Golden));
                File.WriteAllText(Golden, JsonUtility.ToJson(new GoldenFile { id = scene.ValidationId, frames = Frames, checksums = first }, true) + "\n");
                Debug.Log("wrote " + Golden);
            }
            var golden = JsonUtility.FromJson<GoldenFile>(File.ReadAllText(Golden));
            Result(golden.frames == Frames && golden.checksums.SequenceEqual(first), "attribute checksums match golden.json");

            var third = Fight(OpenArena(), true, out bool swapped, out _);
            Result(swapped, "hot swap at frame " + SwapFrame);
            Result(third.SequenceEqual(first), "the fight continues unchanged across the swap");

            // Crowd: timed after a warm-up so Burst compilation is not counted.
            var crowd = OpenArena();
            var world = crowd.Begin();
            world.AutoStep = false;
            crowd.BeginCrowd(CrowdActors);
            for (int i = 0; i < 30; i++) world.Step(Dt);
            var times = new List<double>(CrowdFrames);
            var clock = new Stopwatch();
            for (int i = 0; i < CrowdFrames; i++)
            {
                clock.Restart();
                world.Step(Dt);
                times.Add(clock.Elapsed.TotalMilliseconds);
            }
            bursted = world.LastJobWasBursted;
            crowd.End();
            times.Sort();
            double mean = times.Average(), p95 = times[(int)(times.Count * 0.95)];
            Result(bursted, "the frame job runs as Burst code");
            Result(mean <= CrowdBudgetMs, $"crowd of {CrowdActors}: mean {mean:F2} ms, p95 {p95:F2} ms per frame (budget {CrowdBudgetMs} ms)");
        }
    }
}
