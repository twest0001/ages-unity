// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>One installable AGES package in the Hub's catalog (generated from its package.json).</summary>
    [Serializable]
    public sealed class CatalogEntry
    {
        public string name;
        public string displayName;
        public string description;
        public string category;
        public string version;
        /// <summary>AGES packages this one needs (not Unity packages: Unity resolves those itself).</summary>
        public string[] dependencies = Array.Empty<string>();
        /// <summary>A few plain-text steps to a first result, shown under the system in the Hub.</summary>
        public string gettingStarted;
        /// <summary>Docs file inside the package (Documentation~/index.md, else README.md).</summary>
        public string docsPath;
        /// <summary>Web address of that file in the public repository.</summary>
        public string docsUrl;
        /// <summary>The package ships importable samples (Package Manager samples).</summary>
        public bool hasSamples;
        /// <summary>Menu command that builds the system's sample scene, for packages without importable samples.</summary>
        public string sampleMenu;

        public bool HasSample => hasSamples || !string.IsNullOrEmpty(sampleMenu);

        /// <summary>The two packages every project installs by hand; the Hub itself lives in them.</summary>
        public bool IsCore => category == AgesCatalog.CoreCategory;
    }

    /// <summary>
    /// The list of AGES systems the Hub can install, shipped inside this package as
    /// Editor/Hub/AgesCatalog.json. Regenerate it with scripts/gen_hub_catalog.py after any
    /// package.json change; scripts/release_check.sh and the catalog test fail when it is stale.
    /// </summary>
    public sealed class AgesCatalog
    {
        public const string CoreCategory = "Core";
        public const string CorePackage = "com.twest.ages";
        public const string EditorPackage = "com.twest.ages.editor";
        public const string FileName = "AgesCatalog.json";

        [Serializable]
        sealed class Document { public int schema; public List<CatalogEntry> packages = new List<CatalogEntry>(); }

        readonly Dictionary<string, CatalogEntry> _byName = new Dictionary<string, CatalogEntry>();

        public IReadOnlyList<CatalogEntry> Entries { get; }

        public AgesCatalog(IEnumerable<CatalogEntry> entries)
        {
            Entries = entries.OrderBy(e => e.name, StringComparer.Ordinal).ToList();
            foreach (var e in Entries) _byName[e.name] = e;
        }

        public CatalogEntry Find(string name) => name != null && _byName.TryGetValue(name, out var e) ? e : null;
        public bool Contains(string name) => name != null && _byName.ContainsKey(name);

        /// <summary>Categories in display order (Core excluded), by name.</summary>
        public IEnumerable<string> Categories =>
            Entries.Where(e => !e.IsCore).Select(e => e.category).Distinct().OrderBy(c => c == "Tools" ? 1 : 0).ThenBy(c => c, StringComparer.Ordinal);

        public static AgesCatalog Parse(string json)
        {
            var doc = JsonUtility.FromJson<Document>(json);
            if (doc == null || doc.packages == null || doc.packages.Count == 0) throw new InvalidDataException("The AGES catalog is empty or unreadable.");
            return new AgesCatalog(doc.packages);
        }

        public static AgesCatalog Load(string path) => Parse(File.ReadAllText(path));

        /// <summary>The catalog shipped with this editor package (resolved wherever the package is installed).</summary>
        public static AgesCatalog LoadShipped()
        {
            var pkg = UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(AgesCatalog).Assembly);
            string root = pkg != null ? pkg.resolvedPath : Path.GetFullPath("Packages/" + EditorPackage);
            return Load(Path.Combine(root, "Editor", "Hub", FileName));
        }
    }
}
