// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UpmPackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Ages.EditorKit.Tests
{
    /// <summary>
    /// Whole-project checks of the editor quality rules (docs/EDITOR-UX.md): the editor audit finds no error and no
    /// type without an icon in any installed AGES package.
    /// </summary>
    public sealed class EditorQualityTests
    {
        static IEnumerable<string> AgesPackages() =>
            UpmPackageInfo.GetAllRegisteredPackages().Where(p => p.name.StartsWith("com.twest.ages")).Select(p => p.name).OrderBy(n => n);

        [Test]
        public void EditorAuditFindsNoErrorsAndNoMissingIcons()
        {
            var errors = new List<string>();
            var noIcon = new List<string>();
            int warnings = 0;
            foreach (string package in AgesPackages())
                foreach (var issue in AgesEditorAudit.Run(package))
                {
                    if (issue.Severity == AgesSeverity.Error) errors.Add($"{package}: {issue.Message}");
                    else warnings++;
                    if (issue.Message.Contains("has no icon")) noIcon.Add($"{package}: {issue.Message}");
                }
            TestContext.Out.WriteLine($"editor audit: {errors.Count} errors, {warnings} warnings, {noIcon.Count} types without an icon");
            CollectionAssert.IsEmpty(noIcon, "types without an icon:\n" + string.Join("\n", noIcon));
            CollectionAssert.IsEmpty(errors, "audit errors:\n" + string.Join("\n", errors));
        }
    }
}
