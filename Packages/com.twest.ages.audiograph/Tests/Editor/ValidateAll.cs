// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// Every batch check of the audio graph package in one Unity launch:
    ///   -executeMethod Ages.Audiograph.Tests.ValidateAll.Run
    /// </summary>
    public static class ValidateAll
    {
        /// <summary>The checks that need neither Play mode nor a window.</summary>
        public static int StaticChecks()
        {
            int failures = ValidateCompiler.Check();
            failures += ValidateImporter.Check();
            failures += ValidateFence.Check();
            failures += ValidateGolden.Check();
            failures += ValidateBindings.Check();
            if (!AgesEditorAudit.Print("com.twest.ages.audiograph")) failures++;
            return failures;
        }

        public static void Run()
        {
            int failures = StaticChecks();
            if (!AgesWindowCapture.OpenEachWindow()) failures++;
            Debug.Log(failures == 0
                ? "AGES-PASS audiograph package"
                : $"AGES-FAIL audiograph package | {failures} failed");
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }
    }
}
