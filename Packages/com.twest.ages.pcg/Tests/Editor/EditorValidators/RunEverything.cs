// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Tests
{
    public static partial class Validators
    {
        const string EverythingKey = "Ages.Pcg.Tests.Everything";

        /// <summary>
        /// Every pcg check in one batch run (without -quit):
        ///   -force-vulkan -executeMethod Ages.Pcg.Tests.Validators.RunEverything
        /// The runtime validators, the runtime domain reload, then <see cref="RunEditorAll"/>
        /// (editor checks, a reload with the graph window open, the screenshots).
        /// </summary>
        public static void RunEverything() => OrExit(() =>
        {
            SessionState.SetBool(EverythingKey, true);
            SessionState.SetBool(AllKey, true);
            Watchdog();
            s_Failures = s_ConsoleErrors = 0;
            Application.logMessageReceived += CountErrors;
            try
            {
                foreach (var check in new Action[] { LayoutCheck, DeterminismCheck, IncrementalSplineCheck, IncrementalTerrainCheck,
                                                     RuntimeGenCheck, QueriesCheck, HotSwapCheck, PerfCheck, RenderCheck })
                    check();
            }
            finally { Application.logMessageReceived -= CountErrors; }
            Debug.Log($"AGES-INFO pcg.runtime: {s_Failures} failure(s), {s_ConsoleErrors} console error(s)");
            DomainReload(); // continues in AfterReload, which hands over to RunEditorAll
        });

        // Called by AfterReload: true when the editor checks follow instead of exiting.
        static bool ContinueEverything()
        {
            if (!SessionState.GetBool(EverythingKey, false)) return false;
            SessionState.EraseBool(EverythingKey);
            Application.logMessageReceived -= CountReloadErrors;
            RunEditorAll();
            return true;
        }
    }
}
