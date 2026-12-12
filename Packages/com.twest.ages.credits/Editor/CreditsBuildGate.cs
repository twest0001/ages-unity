// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEngine;

namespace Ages.Credits.EditorTools
{
    /// <summary>
    /// Before a build: rewrites the credits files from the records and reports licence problems. With
    /// "Fail build on licence errors" on, an error stops the build. Off by default.
    /// </summary>
    sealed class CreditsBuildGate : IPreprocessBuildWithReport
    {
        public int callbackOrder => 0;

        public void OnPreprocessBuild(BuildReport report)
        {
            var file = LicenceStore.Load();
            if (file.records.Count == 0 && file.settings.scanFolders.Count == 0) return;
            CreditsGenerator.Write(file, LicenceStore.Folder);
            var problems = LicenceChecker.CheckProject();
            int errors = problems.Count(p => p.Severity == AgesSeverity.Error);
            foreach (var p in problems.Where(p => p.Severity != AgesSeverity.Info)) Debug.LogWarning("[AGES Credits] " + LicenceChecker.Describe(p));
            if (errors > 0 && file.settings.failBuildOnErrors)
                throw new BuildFailedException($"AGES Credits: {errors} license error(s). Open Window > AGES > Credits > Licenses, or turn off 'Fail build on license errors'.");
        }
    }

    /// <summary>Batch entry points: <c>-executeMethod Ages.Credits.EditorTools.CreditsBatch.Check</c>.</summary>
    public static class CreditsBatch
    {
        /// <summary>Prints each problem and AGES-PASS or AGES-FAIL; exits 1 on errors in batch mode.</summary>
        public static void Check()
        {
            var problems = LicenceChecker.CheckProject();
            foreach (var p in problems) Debug.Log("  " + LicenceChecker.Describe(p));
            int errors = problems.Count(p => p.Severity == AgesSeverity.Error);
            Debug.Log(errors == 0 ? $"AGES-PASS credits.licenses ({problems.Count} notes)" : $"AGES-FAIL credits.licenses: {errors} errors");
            if (Application.isBatchMode) EditorApplication.Exit(errors == 0 ? 0 : 1);
        }

        /// <summary>Rewrites CREDITS.md and the in-game text from the records.</summary>
        public static void Regenerate()
        {
            CreditsGenerator.Write(LicenceStore.Load(), LicenceStore.Folder);
            if (Application.isBatchMode) EditorApplication.Exit(0);
        }
    }
}
