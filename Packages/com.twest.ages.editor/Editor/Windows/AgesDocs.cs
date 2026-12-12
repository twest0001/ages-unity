// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Opens documentation. A target is a URL, a page inside a package (Packages/&lt;name&gt;/...),
    /// or a repository docs path (docs/systems/...). It always opens something real: the page
    /// itself, else the package README, else the same page in the public repository.
    /// </summary>
    public static class AgesDocs
    {
        public const string Repository = "https://github.com/twest0001/ages-unity";
        const string Blob = Repository + "/blob/main/";
        const string Tree = Repository + "/tree/main/";

        /// <summary>Where a target resolves: a file on this machine, or a web address.</summary>
        public readonly struct Resolution
        {
            public readonly string Path;
            public readonly string Url;
            public Resolution(string path, string url) { Path = path; Url = url; }
            public bool IsLocal => !string.IsNullOrEmpty(Path);
            public string Target => IsLocal ? Path : Url;
        }

        /// <summary>Opens Packages/&lt;package&gt;/Documentation~/&lt;page&gt;.md, or what stands in for it.</summary>
        public static void Open(string package, string page) =>
            Open($"Packages/{package}/Documentation~/{(string.IsNullOrEmpty(page) ? "index" : page)}.md");

        public static void Open(string target)
        {
            var r = Resolve(target);
            if (r.IsLocal) EditorUtility.OpenWithDefaultApp(r.Path);
            else Application.OpenURL(r.Url);
        }

        public static Resolution Resolve(string target) =>
            Resolve(target, PackageRoot, File.Exists, ProjectRoot(), CatalogUrl);

        /// <summary>The resolver with its inputs given, so a test can pretend a package is not installed.</summary>
        public static Resolution Resolve(string target, Func<string, string> packageRoot, Func<string, bool> exists,
            string projectRoot, Func<string, string> catalogUrl)
        {
            if (string.IsNullOrEmpty(target)) target = $"Packages/{AgesStyles.PackageName}/Documentation~/index.md";
            if (target.StartsWith("http://") || target.StartsWith("https://")) return new Resolution(null, target);

            target = target.Replace('\\', '/');
            int hash = target.IndexOf('#');
            string anchor = hash >= 0 ? target.Substring(hash) : "";
            string path = hash >= 0 ? target.Substring(0, hash) : target;

            if (path.StartsWith("Packages/"))
            {
                string rest = path.Substring("Packages/".Length);
                int slash = rest.IndexOf('/');
                string package = slash < 0 ? rest : rest.Substring(0, slash);
                string page = slash < 0 ? "" : rest.Substring(slash + 1);
                string root = packageRoot(package);
                if (!string.IsNullOrEmpty(root))
                {
                    string file = page.Length == 0 ? null : System.IO.Path.Combine(root, page);
                    if (file != null && exists(file)) return new Resolution(file, null);
                    string readme = System.IO.Path.Combine(root, "README.md");
                    if (exists(readme)) return new Resolution(readme, null);
                }
                return new Resolution(null, (catalogUrl(package) ?? Tree + "Packages/" + package) + anchor);
            }

            string local = System.IO.Path.Combine(projectRoot ?? "", path);
            if (exists(local)) return new Resolution(local, null);
            return new Resolution(null, Blob + path + anchor);
        }

        static string ProjectRoot() => System.IO.Path.GetDirectoryName(Application.dataPath);

        static string PackageRoot(string package)
        {
            var info = UnityEditor.PackageManager.PackageInfo.FindForPackageName(package);
            if (info != null) return info.resolvedPath;
            string dev = System.IO.Path.Combine(ProjectRoot(), "Packages", package);
            return Directory.Exists(dev) ? dev : null;
        }

        static string CatalogUrl(string package)
        {
            try { return AgesCatalog.LoadShipped().Find(package)?.docsUrl; }
            catch (Exception) { return null; }
        }
    }
}
