// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run for the checks that would each need their own Unity launch: the demo and validator runners of
// volumetrics, post-processing, materials and navigation, the animation graph demo checks, the default pipeline
// assignment, then every EditMode test in the project. The runners are found by type name, so this assembly
// references none of them. Exits 0 only if no AGES-FAIL line, error or failed test was seen.
//
//   Unity -batchmode -projectPath . -executeMethod Ages.Batch.AllChecks.Run     (env AGES_CHAIN=1 is set here)
using System;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;

namespace Ages.Batch
{
    public static class AllChecks
    {
        static int _failures;
        static string _first;

        static void OnLog(string text, string stack, LogType type)
        {
            if (text.Contains("AGES-FAIL") || type == LogType.Exception) { _failures++; _first ??= text; }
        }

        static MethodInfo Find(string type, string method)
        {
            foreach (var a in AppDomain.CurrentDomain.GetAssemblies())
            {
                Type t;
                try { t = a.GetTypes().FirstOrDefault(x => x.Name == type); } catch { continue; }
                var m = t?.GetMethod(method, BindingFlags.Public | BindingFlags.Static);
                if (m != null) return m;
            }
            return null;
        }

        static void Step(string name, string type, string method, bool ignoreResult = false)
        {
            var m = Find(type, method);
            if (m == null) { _failures++; Debug.LogError($"AGES-FAIL batch.{name} | {type}.{method} not found"); return; }
            Debug.Log($"AGES-STEP {name}");
            try
            {
                var r = m.Invoke(null, null);
                if (!ignoreResult && ((r is int i && i != 0) || (r is bool b && !b))) { _failures++; Debug.LogError($"AGES-FAIL batch.{name} | returned {r}"); }
            }
            catch (Exception e) { _failures++; Debug.LogError($"AGES-FAIL batch.{name} | {(e.InnerException ?? e)}"); }
        }

        public static void Run()
        {
            Environment.SetEnvironmentVariable("AGES_CHAIN", "1");
            Environment.SetEnvironmentVariable("AGES_NO_VIDEO", "1");
            Environment.SetEnvironmentVariable("AGES_POST_NOVIDEO", "1");
            Application.logMessageReceived += OnLog;
            // AGES_BATCH_SKIP=volume,post (comma list) leaves steps out; AGES_BATCH_TESTS=Asm1,Asm2 limits the EditMode tests to
            // those assemblies (default: every EditMode test in the project, which takes over an hour).
            var skip = (Environment.GetEnvironmentVariable("AGES_BATCH_SKIP") ?? "").Split(',');
            Step("default_pipeline", "DefaultPipeline", "Ensure", ignoreResult: true);
            var graphics = UnityEngine.Rendering.GraphicsSettings.defaultRenderPipeline;
            if (graphics == null || AssetDatabase.GetAssetPath(graphics) != "Assets/Settings/VG_URP.asset")
            { _failures++; Debug.LogError($"AGES-FAIL batch.default_urp | Graphics default is {(graphics == null ? "none" : AssetDatabase.GetAssetPath(graphics))}"); }
            else Debug.Log("AGES-PASS batch.default_urp | Assets/Settings/VG_URP.asset");
            if (!skip.Contains("audit")) Step("audit", "FixShotChecks", "Audit");
            if (!skip.Contains("animgraph")) Step("animgraph", "AnimGraphDemoRun", "RunChecks");
            if (!skip.Contains("nav")) Step("nav", "NavValidation", "RunChecks");
            if (!skip.Contains("volume")) Step("volume", "VolumeDemoRun", "Run");
            if (!skip.Contains("post")) Step("post", "PostDemoRun", "Run");
            if (!skip.Contains("materials")) Step("materials", "MaterialsDemoRun", "Run");
            Debug.Log($"AGES-STEPS-DONE {_failures} failures so far");

            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            api.RegisterCallbacks(new Done());
            var only = Environment.GetEnvironmentVariable("AGES_BATCH_TESTS");
            var filter = new Filter { testMode = TestMode.EditMode };
            if (!string.IsNullOrEmpty(only)) filter.assemblyNames = only.Split(',');
            api.Execute(new ExecutionSettings(filter));
        }

        sealed class Done : ICallbacks
        {
            int _passed, _failed, _skipped;
            public void RunStarted(ITestAdaptor testsToRun) { }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor r)
            {
                if (r.Test.IsSuite) return;
                switch (r.TestStatus)
                {
                    case TestStatus.Passed: _passed++; Debug.Log($"AGES-TESTPASS {r.Test.FullName}"); break;
                    case TestStatus.Failed: _failed++; Debug.Log($"AGES-TESTFAIL {r.Test.FullName} | {r.Message}"); break;
                    default: _skipped++; break;
                }
            }
            public void RunFinished(ITestResultAdaptor result)
            {
                Debug.Log($"AGES-TESTS passed {_passed}, failed {_failed}, skipped {_skipped}");
                Debug.Log($"AGES-DONE batch | {_failures} failures, {_failed} failed tests{(_first != null ? " | first: " + _first : "")}");
                EditorApplication.Exit(_failures == 0 && _failed == 0 ? 0 : 1);
            }
        }
    }
}
