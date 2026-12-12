// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.PackageManager;
using UpmPackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Ages.EditorKit
{
    public enum PackageSourceKind { Git, Local, Embedded, Registry, Unknown }

    /// <summary>
    /// Where the core package came from, and so how to add any other AGES package "the same way":
    /// a git URL keeps its #tag/#commit, a file: path stays next to core, a registry keeps the version.
    /// Pure string logic apart from <see cref="Detect"/>, so it is unit tested without Unity's client.
    /// </summary>
    public sealed class AgesPackageSource
    {
        public const string DefaultGitBase = "https://github.com/twest0001/ages-unity.git";

        public PackageSourceKind Kind { get; private set; }
        /// <summary>The manifest value as the user wrote it (URL, file: path or version).</summary>
        public string Value { get; private set; }
        /// <summary>Git: the part after '#' (tag, branch or commit), or "".</summary>
        public string Ref { get; private set; } = "";
        /// <summary>Local: the folder that holds the core package, as written (relative to the project's Packages folder, or absolute).</summary>
        public string LocalParent { get; private set; } = "";
        public string Problem { get; private set; }

        public bool IsGit => Kind == PackageSourceKind.Git;
        public bool UsesFolders => Kind == PackageSourceKind.Local || Kind == PackageSourceKind.Embedded;

        static readonly Regex PathParam = new Regex(@"(?<head>[?&]path=)(?<dir>[^&#]*?/)?(?<name>[^/&#]+)(?<tail>&[^#]*)?$", RegexOptions.Compiled);
        static readonly Regex VersionLike = new Regex(@"^\d+\.\d+", RegexOptions.Compiled);

        /// <summary>The default for a project that did not install core from a recognisable place.</summary>
        public static AgesPackageSource Default() => FromManifestValue(DefaultGitBase + "?path=Packages/" + AgesCatalog.CorePackage);

        public static AgesPackageSource Embedded() => new AgesPackageSource { Kind = PackageSourceKind.Embedded, Value = "", LocalParent = "" };

        /// <summary>Parses the value of "com.twest.ages" in Packages/manifest.json.</summary>
        public static AgesPackageSource FromManifestValue(string value)
        {
            value = (value ?? "").Trim();
            var s = new AgesPackageSource { Value = value };
            if (value.StartsWith("file:", StringComparison.OrdinalIgnoreCase))
            {
                string path = value.Substring(5);
                if (path.EndsWith(".tgz", StringComparison.OrdinalIgnoreCase)) return s.Fail(PackageSourceKind.Unknown, "Core was installed from a tarball; add other systems from git URLs or file: folders.");
                path = path.TrimEnd('/', '\\');
                int cut = path.LastIndexOfAny(new[] { '/', '\\' });
                s.Kind = PackageSourceKind.Local;
                s.LocalParent = cut >= 0 ? path.Substring(0, cut) : "";
                return s;
            }
            if (VersionLike.IsMatch(value))
            {
                s.Kind = PackageSourceKind.Registry;
                return s;
            }
            if (value.Contains("://") || value.StartsWith("git@") || value.StartsWith("git+"))
            {
                int hash = value.LastIndexOf('#');
                if (hash >= 0) s.Ref = value.Substring(hash + 1);
                string url = hash >= 0 ? value.Substring(0, hash) : value;
                if (!PathParam.IsMatch(url)) return s.Fail(PackageSourceKind.Unknown, "Core's git URL has no ?path=Packages/<name> part, so the other systems' URLs cannot be derived. Add them by hand.");
                s.Kind = PackageSourceKind.Git;
                return s;
            }
            return s.Fail(PackageSourceKind.Unknown, $"Core's source '{value}' is not a git URL, a file: path or a registry version.");
        }

        AgesPackageSource Fail(PackageSourceKind kind, string problem) { Kind = kind; Problem = problem; return this; }

        /// <summary>The Package Manager identifier that adds <paramref name="package"/> from the same source as core.</summary>
        public string IdentifierFor(string package, string catalogVersion)
        {
            switch (Kind)
            {
                case PackageSourceKind.Git:
                    int hash = Value.LastIndexOf('#');
                    string url = hash >= 0 ? Value.Substring(0, hash) : Value;
                    url = PathParam.Replace(url, m => m.Groups["head"].Value + m.Groups["dir"].Value + package + m.Groups["tail"].Value);
                    return string.IsNullOrEmpty(Ref) ? url : url + "#" + Ref;
                case PackageSourceKind.Local:
                case PackageSourceKind.Embedded:
                    return "file:" + (string.IsNullOrEmpty(LocalParent) ? "" : LocalParent + "/") + package;
                case PackageSourceKind.Registry:
                    return package + "@" + catalogVersion;
                default:
                    throw new InvalidOperationException(Problem ?? "Unknown package source.");
            }
        }

        /// <summary>Folder that must exist for a file: install (relative paths resolve against the project's Packages folder).</summary>
        public string FolderFor(string package, string packagesDir)
        {
            string parent = LocalParent;
            if (string.IsNullOrEmpty(parent)) return Path.GetFullPath(Path.Combine(packagesDir, package));
            return Path.GetFullPath(Path.Combine(Path.IsPathRooted(parent) ? parent : Path.Combine(packagesDir, parent), package));
        }

        public string Describe()
        {
            switch (Kind)
            {
                case PackageSourceKind.Git: return string.IsNullOrEmpty(Ref) ? "git (default branch)" : "git, pinned to " + Ref;
                case PackageSourceKind.Local: return "local folder " + (string.IsNullOrEmpty(LocalParent) ? "(Packages)" : LocalParent);
                case PackageSourceKind.Embedded: return "this project's Packages folder";
                case PackageSourceKind.Registry: return "registry";
                default: return "unknown";
            }
        }

        /// <summary>Reads how the installed core package was added.</summary>
        public static AgesPackageSource Detect(string manifestPath = null)
        {
            var core = UpmPackageInfo.FindForPackageName(AgesCatalog.CorePackage);
            if (core == null) return Default();
            switch (core.source)
            {
                case PackageSource.Embedded: return Embedded();
                case PackageSource.Git:
                case PackageSource.Local:
                case PackageSource.Registry:
                    string v = ManifestValue(manifestPath ?? Path.Combine(Path.GetDirectoryName(UnityEngine.Application.dataPath) ?? ".", "Packages", "manifest.json"), AgesCatalog.CorePackage);
                    if (string.IsNullOrEmpty(v) && core.packageId != null)
                    {
                        int at = core.packageId.IndexOf('@');
                        v = at >= 0 ? core.packageId.Substring(at + 1) : core.packageId;
                    }
                    return FromManifestValue(v);
                default:
                    return new AgesPackageSource { Kind = PackageSourceKind.Unknown, Value = "", Problem = "Core was installed in a way the Hub cannot copy (" + core.source + ")." };
            }
        }

        /// <summary>The string value of a dependency in a manifest.json text (null when absent).</summary>
        public static string ManifestValue(string manifestPath, string package)
        {
            if (!File.Exists(manifestPath)) return null;
            var m = Regex.Match(File.ReadAllText(manifestPath), "\"" + Regex.Escape(package) + "\"\\s*:\\s*\"(?<v>(?:[^\"\\\\]|\\\\.)*)\"");
            return m.Success ? Regex.Unescape(m.Groups["v"].Value) : null;
        }
    }
}
