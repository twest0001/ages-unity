// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.EditorKit;

namespace Ages.Batch
{
    /// <summary>The editor.audit check of the packages named in AGES_AUDIT_PACKAGES (comma separated). Found by name from AllChecks.</summary>
    public static class FixShotChecks
    {
        public static bool Audit()
        {
            var packages = (Environment.GetEnvironmentVariable("AGES_AUDIT_PACKAGES") ?? "com.twest.ages.editor,com.twest.ages.gi,com.twest.ages.sdf")
                .Split(new[] { ',' }, StringSplitOptions.RemoveEmptyEntries);
            bool ok = true;
            foreach (var p in packages) ok &= AgesEditorAudit.Print(p.Trim());
            return ok;
        }
    }
}
