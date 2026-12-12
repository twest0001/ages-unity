// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: validators, edit mode tests, then the demo capture in Play mode.
// AGES_RECORD=<folder> [AGES_STILLS=1] [AGES_SKIP_CHECKS=1]
// -batchmode -force-vulkan -executeMethod Ages.Samples.Hair.EditorTools.HairDemoRun.Run   (no -quit)
using System;
using Ages.Hair.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Samples.Hair.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class HairDemoRun
    {
        const string PendingKey = "Ages.HairDemo.Record", FailureKey = "Ages.HairDemo.Failures";

        public static void Run()
        {
            int failures = 0;
            if (Environment.GetEnvironmentVariable("AGES_SKIP_CHECKS") != "1")
                failures = AgesHairValidators.Run() + RunTests();
            SessionState.SetInt(FailureKey, failures);

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            ShadowQuality();
            new GameObject("Hair Demo").AddComponent<HairDemo>();
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        // In memory only: the editor exits without saving the pipeline asset.
        static void ShadowQuality()
        {
            var asset = GraphicsSettings.currentRenderPipeline;
            var so = new SerializedObject(asset);
            void Int(string name, int value) { var p = so.FindProperty(name); if (p != null) p.intValue = value; else Debug.LogWarning($"no {name}"); }
            Int("m_MainLightShadowmapResolution", 4096);
            Int("m_ShadowCascadeCount", 4);
            Int("m_SoftShadowsSupported", 1);
            Int("m_SoftShadowQuality", 3);
            var distance = so.FindProperty("m_ShadowDistance");
            if (distance != null) distance.floatValue = 3.5f;
            var split = so.FindProperty("m_Cascade4Split");
            if (split != null) split.vector3Value = new Vector3(0.4f, 0.55f, 0.75f);
            so.ApplyModifiedPropertiesWithoutUndo();
        }

        sealed class Results : ICallbacks
        {
            public int Failures = 1; // stays if the run never finishes

            public void RunStarted(ITestAdaptor tests) { }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor result)
            {
                if (!result.HasChildren && result.TestStatus == TestStatus.Failed)
                    Debug.Log($"AGES-FAIL test {result.Name}: {result.Message}");
            }
            public void RunFinished(ITestResultAdaptor result)
            {
                Failures = result.FailCount + (result.PassCount == 0 ? 1 : 0);
                Debug.Log($"{(Failures == 0 ? "AGES-PASS" : "AGES-FAIL")} hair editmode tests: {result.PassCount} passed, " +
                          $"{result.FailCount} failed, {result.SkipCount} skipped");
            }
        }

        static int RunTests()
        {
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            var results = new Results();
            api.RegisterCallbacks(results);
            var filter = new Filter { testMode = TestMode.EditMode, assemblyNames = new[] { "Ages.Hair.Tests" } };
            api.Execute(new ExecutionSettings(filter) { runSynchronously = true });
            api.UnregisterCallbacks(results);
            return results.Failures;
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            if (HairDemo.Finished is int code)
            {
                SessionState.SetBool(PendingKey, false);
                EditorApplication.Exit(code != 0 || SessionState.GetInt(FailureKey, 0) != 0 ? 1 : 0);
            }
        }
    }
}
