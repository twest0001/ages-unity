// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using NUnit.Framework;

namespace Ages.Neighborhood.Tests
{
    /// <summary>The shared editor audit (custom inspectors, icons, no modal dialogs, no UnityEditor in runtime code) passes for this package.</summary>
    public sealed class NeighborhoodAuditTests
    {
        [Test]
        public void EditorAuditHasNoErrors()
        {
            var issues = AgesEditorAudit.Run("com.twest.ages.neighborhood");
            var errors = issues.Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList();
            Assert.IsEmpty(errors, string.Join("\n", errors));
        }
    }
}
