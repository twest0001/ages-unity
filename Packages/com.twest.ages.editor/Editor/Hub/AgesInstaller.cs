// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.PackageManager;
using UnityEditor.PackageManager.Requests;
using UpmPackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Ages.EditorKit
{
    /// <summary>What the Hub knows about an installed package.</summary>
    public sealed class InstalledPackage
    {
        public string Name, Version;
        public PackageSourceKind Source;
        /// <summary>Git packages: the commit the package is locked to (packages-lock.json), and the address as written in manifest.json.</summary>
        public string GitHash, ManifestValue, RepositoryUrl;
    }

    /// <summary>The Package Manager calls the installer needs, behind an interface so tests can mock them.</summary>
    public interface IPackageClient
    {
        IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove);
    }

    public interface IPackageOperation
    {
        bool IsDone { get; }
        bool Succeeded { get; }
        /// <summary>The raw message from the Package Manager when it failed.</summary>
        string Error { get; }
    }

    /// <summary>The real client: one UnityEditor.PackageManager.Client.AddAndRemove call, so Unity resolves everything together.</summary>
    public sealed class UpmPackageClient : IPackageClient
    {
        sealed class Op : IPackageOperation
        {
            readonly AddAndRemoveRequest _r;
            public Op(AddAndRemoveRequest r) { _r = r; }
            public bool IsDone => _r.IsCompleted;
            public bool Succeeded => _r.Status == StatusCode.Success;
            public string Error => _r.Error?.message;
        }

        public IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove) =>
            new Op(Client.AddAndRemove(add?.ToArray(), remove?.ToArray()));
    }

    /// <summary>An ordered change to the project's packages, or the reason it cannot be made.</summary>
    public sealed class InstallPlan
    {
        /// <summary>Package names to add, dependencies first.</summary>
        public readonly List<string> AddNames = new List<string>();
        /// <summary>Package Manager identifiers for <see cref="AddNames"/> (git URLs with the core's #ref, file: paths, ...).</summary>
        public readonly List<string> AddIds = new List<string>();
        public readonly List<string> RemoveNames = new List<string>();
        /// <summary>Why the plan cannot run; null when it can.</summary>
        public string Error;
        /// <summary>The packages are added again to move to newer commits (shown as "Updating").</summary>
        public bool Update;

        public bool IsEmpty => AddNames.Count == 0 && RemoveNames.Count == 0;
        public bool Ok => Error == null;

        public string Describe(AgesCatalog catalog)
        {
            string N(string n) => catalog?.Find(n)?.displayName ?? n;
            var parts = new List<string>();
            if (AddNames.Count > 0) parts.Add((Update ? "Updating " : "Installing ") + string.Join(", ", AddNames.Select(N)));
            if (RemoveNames.Count > 0) parts.Add("Removing " + string.Join(", ", RemoveNames.Select(N)));
            return string.Join("; ", parts);
        }
    }

    /// <summary>
    /// Plans installs, updates and removals of AGES systems. No Unity API is touched here
    /// (the folder check is injected), so the dependency order and the #ref handling are unit tested.
    /// </summary>
    public static class AgesInstaller
    {
        /// <summary>Systems that cannot be removed from the Hub: it lives in them.</summary>
        public static bool IsProtected(string name) => name == AgesCatalog.CorePackage || name == AgesCatalog.EditorPackage;

        /// <summary>
        /// Plan to add <paramref name="requested"/> and every missing AGES dependency before it.
        /// With <paramref name="reinstall"/> the requested packages are added again even when installed (an update).
        /// </summary>
        public static InstallPlan PlanInstall(AgesCatalog catalog, IEnumerable<string> requested, IReadOnlyDictionary<string, InstalledPackage> installed,
            AgesPackageSource source, string packagesDir, Func<string, bool> folderExists = null, bool reinstall = false)
        {
            var plan = new InstallPlan();
            var want = new HashSet<string>(requested);
            var state = new Dictionary<string, int>(); // 1 visiting, 2 done
            var path = new List<string>();

            bool Visit(string name, bool requestedHere)
            {
                if (state.TryGetValue(name, out int st))
                {
                    if (st == 1) { plan.Error = "Circular dependency: " + string.Join(" > ", path.SkipWhile(p => p != name).Append(name)) + "."; return false; }
                    return true;
                }
                var entry = catalog.Find(name);
                if (entry == null) { plan.Error = $"{name} is not in the AGES catalog."; return false; }
                state[name] = 1;
                path.Add(name);
                foreach (string dep in entry.dependencies.OrderBy(d => d, StringComparer.Ordinal))
                    if (!Visit(dep, false)) return false;
                path.RemoveAt(path.Count - 1);
                state[name] = 2;
                bool have = installed != null && installed.ContainsKey(name);
                if (!have || (reinstall && requestedHere)) plan.AddNames.Add(name);
                return true;
            }

            foreach (string name in want.OrderBy(n => n, StringComparer.Ordinal))
                if (!Visit(name, true)) { plan.AddNames.Clear(); return plan; }

            if (plan.AddNames.Count == 0) return plan;
            if (source == null || source.Kind == PackageSourceKind.Unknown)
            {
                plan.Error = source?.Problem ?? "The Hub cannot tell how core was installed.";
                return plan;
            }
            foreach (string name in plan.AddNames)
            {
                if (source.UsesFolders)
                {
                    string folder = source.FolderFor(name, packagesDir);
                    bool exists = folderExists != null ? folderExists(folder) : System.IO.Directory.Exists(folder);
                    if (!exists)
                    {
                        plan.Error = $"{catalog.Find(name).displayName} was not found next to core ({folder}). A file: install needs the package folder beside the core package.";
                        return plan;
                    }
                }
                plan.AddIds.Add(source.IdentifierFor(name, catalog.Find(name).version));
            }
            return plan;
        }

        /// <summary>Installed packages that need <paramref name="name"/>, directly or through another package; those furthest from it first.</summary>
        public static List<string> Dependents(AgesCatalog catalog, IReadOnlyDictionary<string, InstalledPackage> installed, string name)
        {
            var found = new List<string>();
            var set = new HashSet<string> { name };
            bool grew = true;
            while (grew)
            {
                grew = false;
                foreach (var e in catalog.Entries)
                {
                    if (set.Contains(e.name) || !installed.ContainsKey(e.name)) continue;
                    if (e.dependencies.Any(set.Contains)) { set.Add(e.name); found.Add(e.name); grew = true; }
                }
            }
            return found.OrderBy(n => n, StringComparer.Ordinal).ToList();
        }

        /// <summary>Plan to remove <paramref name="name"/>; with <paramref name="withDependents"/>, also everything installed that needs it.</summary>
        public static InstallPlan PlanRemove(AgesCatalog catalog, string name, IReadOnlyDictionary<string, InstalledPackage> installed, bool withDependents)
        {
            var plan = new InstallPlan();
            string disp = catalog.Find(name)?.displayName ?? name;
            if (IsProtected(name)) { plan.Error = $"{disp} holds the Hub and cannot be removed here. Use the Package Manager."; return plan; }
            if (!installed.TryGetValue(name, out var inst)) { plan.Error = disp + " is not installed."; return plan; }
            var names = new List<string>();
            if (withDependents) names.AddRange(Dependents(catalog, installed, name));
            names.Add(name);
            foreach (string n in names)
            {
                if (installed.TryGetValue(n, out var p) && p.Source == PackageSourceKind.Embedded)
                {
                    plan.Error = $"{catalog.Find(n)?.displayName ?? n} is embedded in this project's Packages folder; removing it would delete the folder. Delete it yourself if you mean to.";
                    plan.RemoveNames.Clear();
                    return plan;
                }
                plan.RemoveNames.Add(n);
            }
            return plan;
        }

        /// <summary>True when the catalog version is newer than the installed one.</summary>
        public static bool UpdateAvailable(string installedVersion, string catalogVersion) => CompareVersions(catalogVersion, installedVersion) > 0;

        public static int CompareVersions(string a, string b)
        {
            int[] Parse(string v)
            {
                var r = new int[3];
                string core = (v ?? "").Split('-', '+')[0];
                var parts = core.Split('.');
                for (int i = 0; i < 3 && i < parts.Length; i++) int.TryParse(parts[i], out r[i]);
                return r;
            }
            var x = Parse(a); var y = Parse(b);
            for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i].CompareTo(y[i]);
            return 0;
        }

        /// <summary>Turns a Package Manager failure into a sentence a user can act on.</summary>
        public static string FriendlyError(string raw)
        {
            string r = raw ?? "";
            string l = r.ToLowerInvariant();
            if (l.Contains("git") && (l.Contains("executable") || l.Contains("no 'git'") || l.Contains("not installed") || l.Contains("cannot run program") || l.Contains("is not recognized")))
                return "Git is not installed, or Unity cannot find it. Install Git (https://git-scm.com/downloads), make sure `git --version` works in a terminal, then restart Unity and the Hub.";
            if (l.Contains("could not resolve host") || l.Contains("unable to access") || l.Contains("network") || l.Contains("timed out") || l.Contains("connection") || l.Contains("name or service not known") || l.Contains("offline"))
                return "The network request failed, so the package could not be downloaded. Check the internet connection and that github.com is reachable, then try again. Details: " + r;
            if (l.Contains("authentication") || l.Contains("could not read username") || l.Contains("permission denied"))
                return "Git could not sign in to the repository. The repository must be public, or Git must have credentials for it. Details: " + r;
            if (l.Contains("repository not found") || l.Contains("not found"))
                return "The repository, tag or package path was not found. Check the #ref of the core package in Packages/manifest.json. Details: " + r;
            return string.IsNullOrEmpty(r) ? "The Package Manager reported an unknown error." : r;
        }

        /// <summary>The installed AGES packages, from the Package Manager's registered list.</summary>
        public static Dictionary<string, InstalledPackage> ReadInstalled()
        {
            var d = new Dictionary<string, InstalledPackage>();
            string manifest = System.IO.Path.Combine(System.IO.Path.GetDirectoryName(UnityEngine.Application.dataPath) ?? ".", "Packages", "manifest.json");
            foreach (var p in UpmPackageInfo.GetAllRegisteredPackages())
            {
                if (!p.name.StartsWith("com.twest.ages") && p.name != "com.twest.virtualgeometry") continue;
                d[p.name] = new InstalledPackage
                {
                    Name = p.name, Version = p.version, Source = Kind(p.source),
                    GitHash = p.git?.hash,
                    ManifestValue = p.source == PackageSource.Git ? AgesPackageSource.ManifestValue(manifest, p.name) : null,
                    RepositoryUrl = p.source == PackageSource.Git ? p.packageId : null,
                };
            }
            return d;
        }

        static PackageSourceKind Kind(PackageSource s)
        {
            switch (s)
            {
                case PackageSource.Git: return PackageSourceKind.Git;
                case PackageSource.Local: return PackageSourceKind.Local;
                case PackageSource.Embedded: return PackageSourceKind.Embedded;
                case PackageSource.Registry: return PackageSourceKind.Registry;
                default: return PackageSourceKind.Unknown;
            }
        }
    }

    /// <summary>A running install, update or removal: starts one client call and reports its progress until it ends.</summary>
    public sealed class InstallJob
    {
        public enum State { Idle, Running, Succeeded, Failed }

        public readonly InstallPlan Plan;
        public State Status { get; private set; }
        /// <summary>User-facing failure text (set when Status is Failed).</summary>
        public string Error { get; private set; }
        public string RawError { get; private set; }
        public double StartedAt { get; private set; }

        readonly AgesCatalog _catalog;
        readonly IPackageClient _client;
        IPackageOperation _op;

        public InstallJob(AgesCatalog catalog, InstallPlan plan, IPackageClient client)
        {
            _catalog = catalog; Plan = plan; _client = client;
        }

        public string Description => Plan.Describe(_catalog);

        public void Start(double now = 0)
        {
            if (Status != State.Idle) return;
            StartedAt = now;
            if (!Plan.Ok) { Fail(Plan.Error); return; }
            if (Plan.IsEmpty) { Status = State.Succeeded; return; }
            try
            {
                _op = _client.AddAndRemove(Plan.AddIds, Plan.RemoveNames);
                Status = State.Running;
            }
            catch (Exception e) { RawError = e.Message; Fail(AgesInstaller.FriendlyError(e.Message)); }
        }

        /// <summary>Polls the client; true while still running.</summary>
        public bool Tick()
        {
            if (Status != State.Running) return false;
            if (!_op.IsDone) return true;
            if (_op.Succeeded) Status = State.Succeeded;
            else { RawError = _op.Error; Fail(AgesInstaller.FriendlyError(_op.Error)); }
            return false;
        }

        void Fail(string message) { Error = message; Status = State.Failed; }
    }
}
