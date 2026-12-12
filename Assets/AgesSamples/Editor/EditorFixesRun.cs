// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;

namespace Ages.EditorTools
{
    /// <summary>
    /// One batch run for the editor checks that do not exit the editor: the editor audit of every
    /// AGES package, the cloth validation, the EditMode tests, the PlayMode tests, then screenshots
    /// of the inspectors and windows named on the command line (dark skin).
    ///   Unity -batchmode -force-vulkan -projectPath . -executeMethod Ages.EditorTools.EditorFixesRun.Run
    ///         -agesShotDir DIR -agesShotPackages com.twest.ages.a,com.twest.ages.b -agesShotWindows texgraph-export
    /// Log lines: AGES-PASS / AGES-FAIL.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class EditorFixesRun
    {
        const string Key = "Ages.EditorFixes.Running";
        const string PlayKey = "Ages.EditorFixes.Play";
        const string FailedKey = "Ages.EditorFixes.Failed";

        public static void Run()
        {
            try
            {
                SessionState.SetBool(Key, true);
                SessionState.SetBool(PlayKey, false);
                SessionState.SetBool(FailedKey, false);

                bool ok = Audit();
                ok &= Cloth();
                UnityEditor.SceneManagement.EditorSceneManager.NewScene(UnityEditor.SceneManagement.NewSceneSetup.EmptyScene, UnityEditor.SceneManagement.NewSceneMode.Single);
                if (!ok) SessionState.SetBool(FailedKey, true);
                Execute(Register(), TestMode.EditMode);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(1);
            }
        }

        static bool Audit()
        {
            bool ok = true;
            int errors = 0, warnings = 0;
            foreach (var p in UnityEditor.PackageManager.PackageInfo.GetAllRegisteredPackages()
                         .Where(p => p.name.StartsWith("com.twest.ages")).OrderBy(p => p.name))
            {
                var issues = AgesEditorAudit.Run(p.name);
                int e = issues.Count(i => i.Severity == AgesSeverity.Error);
                errors += e;
                warnings += issues.Count - e;
                foreach (var i in issues) Debug.Log($"  {p.name} {i.Severity}: {i.Message}");
                ok &= e == 0;
            }
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} editor.audit all packages: {errors} errors, {warnings} warnings");
            return ok;
        }

        static bool Cloth()
        {
            var type = Type.GetType("Ages.Cloth.Editor.ClothValidation, Ages.Cloth.Editor");
            var run = type?.GetMethod("Run", BindingFlags.Public | BindingFlags.Static, null, Type.EmptyTypes, null);
            if (run == null)
            {
                Debug.Log("AGES-FAIL cloth.validation: ClothValidation.Run not found");
                return false;
            }
            return (bool)run.Invoke(null, null);
        }

        static void Execute(TestRunnerApi api, TestMode mode) =>
            api.Execute(new ExecutionSettings(new Filter { testMode = mode }));

        static TestRunnerApi Register()
        {
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            api.RegisterCallbacks(new Results { Api = api });
            return api;
        }

        // A test that enters Play mode may reload the scripts: listen again.
        [InitializeOnLoadMethod]
        static void Resume()
        {
            if (SessionState.GetBool(Key, false)) Register();
        }

        sealed class Results : ICallbacks
        {
            public TestRunnerApi Api;

            public void RunStarted(ITestAdaptor tests) { }
            public void TestStarted(ITestAdaptor test) { }

            public void TestFinished(ITestResultAdaptor result)
            {
                if (!result.Test.IsSuite && result.TestStatus == TestStatus.Failed)
                    Debug.Log($"AGES-FAIL test {result.Test.FullName}: {result.Message}");
            }

            public void RunFinished(ITestResultAdaptor result)
            {
                bool play = SessionState.GetBool(PlayKey, false);
                bool ok = result.FailCount == 0 && result.PassCount > 0;
                Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} tests {(play ? "PlayMode" : "EditMode")}: " +
                          $"{result.PassCount} passed, {result.FailCount} failed, {result.SkipCount} skipped, {result.InconclusiveCount} inconclusive");
                if (!ok) SessionState.SetBool(FailedKey, true);
                if (!play)
                {
                    SessionState.SetBool(PlayKey, true);
                    Later(() => Execute(Api, TestMode.PlayMode));
                    return;
                }
                SessionState.SetBool(Key, false);
                Later(() =>
                {
                    bool failed = SessionState.GetBool(FailedKey, false);
                    Debug.Log($"{(failed ? "AGES-FAIL" : "AGES-PASS")} editor-fixes before screenshots");
                    AgesWindowCapture.CaptureFixes(); // exits when done
                    SessionState.SetBool("Ages.Capture.Failed", failed);
                });
            }

            // The runner has to restore its scene before anything else starts.
            static void Later(Action action)
            {
                int updates = 0;
                void Tick()
                {
                    if (++updates < 60 || EditorApplication.isPlayingOrWillChangePlaymode) return;
                    EditorApplication.update -= Tick;
                    action();
                }
                EditorApplication.update += Tick;
            }
        }
    }
}
