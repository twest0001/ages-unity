// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using Ages.Destruct.Editor;
using Ages.EditorTools;
using UnityEditor;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Samples.Destruction.Editor
{
    /// <summary>
    /// Batch: -executeMethod Ages.Samples.Destruction.Editor.DestructBenchRun.Run (no -quit).
    /// Runs the destruction checks, builds a Linux player of <see cref="DestructBenchmark"/>
    /// into $AGES_BENCH_DIR (default ~/ages-tmp/destruct-bench), runs it headless and logs
    /// its AGES-BENCH lines. The scene is temporary, and the build gate setting is
    /// switched off only for this build and restored after. With -agesThenValidate it
    /// goes on with Ages.EditorTools.Validation.Run, which exits; otherwise it exits.
    /// </summary>
    public static class DestructBenchRun
    {
        const string ScenePath = "Assets/AgesSamples/Destruction/DestructBenchTemp.unity";
        const string SettingsPath = "ProjectSettings/AgesSettings.json";

        public static void Run()
        {
            int failures = DestructValidation.Checks();
            Debug.Log($"AGES-{(failures == 0 ? "PASS" : "FAIL")} destruct validation | {failures} failed");
            bool bench = false;
            try { bench = Bench(); }
            catch (Exception e) { Debug.LogException(e); }
            Debug.Log($"AGES-{(bench ? "PASS" : "FAIL")} destruct benchmark player");
            if (Environment.GetCommandLineArgs().Contains("-agesThenValidate"))
            {
                // The whole-project validator (Ages.Samples.Editor), found by name to keep the assemblies apart.
                var validation = TypeCache.GetTypesWithAttribute<Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanupAttribute>()
                    .FirstOrDefault(t => t.FullName == "Ages.EditorTools.Validation");
                if (validation != null)
                {
                    validation.GetMethod("Run").Invoke(null, null);
                    return;
                }
                Debug.Log("AGES-FAIL destruct: Ages.EditorTools.Validation not found");
                failures++;
            }
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 && bench ? 0 : 1);
        }

        static bool Bench()
        {
            string dir = Environment.GetEnvironmentVariable("AGES_BENCH_DIR");
            if (string.IsNullOrEmpty(dir))
                dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "ages-tmp", "destruct-bench");
            Directory.CreateDirectory(dir);
            string player = Path.Combine(dir, "DestructBench.x86_64");

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            new GameObject("Benchmark").AddComponent<DestructBenchmark>();
            EditorSceneManager.SaveScene(EditorSceneManager.GetActiveScene(), ScenePath);
            string savedSettings = File.Exists(SettingsPath) ? File.ReadAllText(SettingsPath) : null;
            BuildReport report;
            try
            {
                AgesLicenseGate.blockBuildsUntilAccepted = false;
                report = BuildPipeline.BuildPlayer(new BuildPlayerOptions
                {
                    scenes = new[] { ScenePath },
                    locationPathName = player,
                    target = BuildTarget.StandaloneLinux64,
                });
            }
            finally
            {
                if (savedSettings != null) File.WriteAllText(SettingsPath, savedSettings);
                else if (File.Exists(SettingsPath)) File.Delete(SettingsPath);
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                AssetDatabase.DeleteAsset(ScenePath);
            }
            Debug.Log($"AGES-INFO bench player build: {report.summary.result}, {report.summary.totalErrors} errors");
            if (report.summary.result != BuildResult.Succeeded) return false;

            string log = Path.Combine(dir, "player.log");
            File.Delete(log);
            var start = new ProcessStartInfo(player, $"-batchmode -nographics -logFile \"{log}\"") { UseShellExecute = false };
            start.Environment["PULSE_SINK"] = "tests_mute"; // never play on the owner's speakers
            using (var p = Process.Start(start))
            {
                if (!p.WaitForExit(600000))
                {
                    p.Kill();
                    Debug.Log("AGES-INFO bench player timed out");
                }
            }
            var lines = File.Exists(log) ? File.ReadAllLines(log).Where(l => l.StartsWith("AGES-BENCH")).ToList() : new System.Collections.Generic.List<string>();
            foreach (var l in lines) Debug.Log(l);
            return lines.Any(l => l == "AGES-BENCH done");
        }
    }
}
