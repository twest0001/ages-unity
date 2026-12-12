// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every ability check in one editor process, so a merge needs one Unity run:
//   -batchmode -nographics -executeMethod Ages.Ability.Netcode.Tests.AbilityChecks.Run   (no -quit)
// 1. the ability validator (assets, editor audit, windows, scene, swap) and the editor audits
//    of the packages it shares; 2. the netcode base smoke; 3. the ability EditMode tests and the
//    Arena PlayMode tests; 4. the Arena net smoke (ABL-C-7), which exits the editor.
// Every result is an AGES-PASS / AGES-FAIL line; the exit code is the net smoke's, so read the log.
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;

namespace Ages.Ability.Netcode.Tests
{
    public static class AbilityChecks
    {
        const string StageKey = "Ages.Ability.Checks.Stage";
        const string FailKey = "Ages.Ability.Checks.Fail";

        static void Result(bool ok, string what)
        {
            if (!ok) SessionState.SetInt(FailKey, SessionState.GetInt(FailKey, 0) + 1);
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {what}");
        }

        public static void Run()
        {
            SessionState.SetInt(FailKey, 0);
            Unity.Burst.BurstCompiler.Options.EnableBurstCompileSynchronously = true;
            try
            {
                Result(EditorTools.Validation.Check(), "ability validator");
                foreach (var package in new[] { "com.twest.ages", "com.twest.ages.smartobjects", "com.twest.ages.netcode",
                                                "com.twest.ages.ability.netcode" })
                    Result(AgesEditorAudit.Print(package), "editor audit " + package);
                Ages.Netcode.Tests.Smoke.Run(); // logs its own AGES-PASS, exits on failure
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Result(false, "checks threw " + e.GetType().Name);
            }
            SessionState.SetString(StageKey, "tests");
            Hook();
            var edit = new Filter { testMode = TestMode.EditMode, assemblyNames = new[] { "Ages.Ability.Tests.Editor" } };
            var play = new Filter { testMode = TestMode.PlayMode, assemblyNames = new[] { "Ages.Samples.AbilityArena.Tests" } };
            ScriptableObject.CreateInstance<TestRunnerApi>().Execute(new ExecutionSettings(edit, play));
        }

        // PlayMode tests reload scripts; the callbacks are registered again from here.
        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (SessionState.GetString(StageKey, "") != "tests") return;
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            api.UnregisterCallbacks(Callbacks.Instance);
            api.RegisterCallbacks(Callbacks.Instance);
        }

        sealed class Callbacks : ICallbacks
        {
            public static readonly Callbacks Instance = new Callbacks();

            public void RunStarted(ITestAdaptor testsToRun) { }
            public void TestStarted(ITestAdaptor test) { }

            public void TestFinished(ITestResultAdaptor result)
            {
                if (!result.HasChildren && result.TestStatus == TestStatus.Failed)
                    Debug.Log($"AGES-FAIL test {result.FullName}: {result.Message}");
            }

            public void RunFinished(ITestResultAdaptor result)
            {
                if (SessionState.GetString(StageKey, "") != "tests") return;
                SessionState.SetString(StageKey, "");
                Result(result.FailCount == 0 && result.PassCount > 0,
                       $"unity tests: {result.PassCount} passed, {result.FailCount} failed, {result.SkipCount} skipped");
                Debug.Log($"AGES-INFO checks before the net smoke: {SessionState.GetInt(FailKey, 0)} failed");
                EditorApplication.delayCall += Smoke.Run; // exits the editor when done
            }
        }
    }
}
