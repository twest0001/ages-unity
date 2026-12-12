// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Opens documentation: a URL, or a page in a package's Documentation~ folder, or a
    /// path relative to the project (repo docs during development).
    /// </summary>
    public static class AgesDocs
    {
        /// <summary>Opens Packages/&lt;package&gt;/Documentation~/&lt;page&gt;.md.</summary>
        public static void Open(string package, string page) =>
            Open($"Packages/{package}/Documentation~/{(string.IsNullOrEmpty(page) ? "index" : page)}.md");

        public static void Open(string target)
        {
            if (string.IsNullOrEmpty(target)) target = $"Packages/{AgesStyles.PackageName}/Documentation~/index.md";
            if (target.StartsWith("http://") || target.StartsWith("https://"))
            {
                Application.OpenURL(target);
                return;
            }
            string full = Path.GetFullPath(target);
            if (File.Exists(full)) EditorUtility.OpenWithDefaultApp(full);
            else Debug.LogWarning($"[ages] documentation page not found: {target}");
        }
    }
}
