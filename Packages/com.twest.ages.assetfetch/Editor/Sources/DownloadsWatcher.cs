// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>A file the owner downloaded by hand (from Fab, a Megascans export, or any site) that is waiting to be imported.</summary>
    public sealed class PendingDownload
    {
        public string File;
        public string Name;
        public long Bytes;
        public bool Megascans;
    }

    /// <summary>
    /// Fab has no public API and its terms do not allow automating the signed-in site, so assets downloaded in the browser are picked up
    /// from a folder instead: a watched Downloads folder. New .zip, .fbx, .glb, .gltf, .obj, .unitypackage and texture files that stopped
    /// growing are listed; with "Import automatically" on they are set up as soon as they are complete. The watcher is off until the user
    /// turns it on and only looks at files newer than that moment. It never reads account pages and never logs in anywhere.
    /// </summary>
    [InitializeOnLoad]
    public static class DownloadsWatcher
    {
        const string KeyOn = "AGES.AssetFetch.Watch.On", KeyFolder = "AGES.AssetFetch.Watch.Folder", KeyAuto = "AGES.AssetFetch.Watch.Auto",
            KeySince = "AGES.AssetFetch.Watch.Since", KeyLicence = "AGES.AssetFetch.Watch.Licence";
        static readonly string[] s_ext = { ".zip", ".fbx", ".glb", ".gltf", ".obj", ".dae", ".png", ".jpg", ".jpeg", ".exr", ".hdr", ".tga" };

        static readonly Dictionary<string, (long size, DateTime seen)> s_seen = new Dictionary<string, (long, DateTime)>();
        static readonly HashSet<string> s_done = new HashSet<string>();
        static double _next;

        public static event Action Changed;
        public static List<PendingDownload> Pending { get; } = new List<PendingDownload>();

        static DownloadsWatcher() => EditorApplication.update += Tick;

        public static bool Enabled
        {
            get => EditorPrefs.GetBool(KeyOn, false);
            set
            {
                EditorPrefs.SetBool(KeyOn, value);
                if (value) EditorPrefs.SetString(KeySince, DateTime.UtcNow.ToString("o"));
                s_seen.Clear();
                Pending.Clear();
                Changed?.Invoke();
            }
        }

        public static bool AutoImport { get => EditorPrefs.GetBool(KeyAuto, false); set => EditorPrefs.SetBool(KeyAuto, value); }

        public static string Folder
        {
            get => EditorPrefs.GetString(KeyFolder, DefaultFolder());
            set { EditorPrefs.SetString(KeyFolder, value ?? ""); Pending.Clear(); s_seen.Clear(); Changed?.Invoke(); }
        }

        /// <summary>Licence given to a watched download that is not recognisably Megascans. UNKNOWN makes the Credits window ask for it.</summary>
        public static string DefaultLicence { get => EditorPrefs.GetString(KeyLicence, LicenceCatalog.Unknown); set => EditorPrefs.SetString(KeyLicence, value); }

        public static string DefaultFolder() => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Downloads");

        static DateTime Since
        {
            get
            {
                return DateTime.TryParse(EditorPrefs.GetString(KeySince, ""), null, System.Globalization.DateTimeStyles.RoundtripKind, out var d) ? d : DateTime.UtcNow;
            }
        }

        /// <summary>Megascans exports are named like <c>xdkvbfcs_4K_Albedo.jpg</c> or <c>xdkvbfcs_8K.zip</c> (an 8-letter id, then the size).</summary>
        public static bool LooksLikeMegascans(string fileName) =>
            System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileName(fileName), @"^[a-z0-9]{6,9}_(\d+K|LOD\d|Preview)", System.Text.RegularExpressions.RegexOptions.IgnoreCase) ||
            System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileName(fileName), @"^[a-z0-9]{6,9}_\d+K_", System.Text.RegularExpressions.RegexOptions.IgnoreCase);

        static void Tick()
        {
            if (!Enabled || EditorApplication.isCompiling || EditorApplication.isUpdating) return;
            if (EditorApplication.timeSinceStartup < _next) return;
            _next = EditorApplication.timeSinceStartup + 3;
            Poll(Folder, DateTime.UtcNow);
            if (AutoImport && Pending.Count > 0) ImportAll();
        }

        /// <summary>One look at the folder: files that are new and have kept one size for two looks become pending. Public for tests.</summary>
        public static void Poll(string folder, DateTime now)
        {
            if (!Directory.Exists(folder)) return;
            DateTime since = Since;
            bool changed = false;
            foreach (string f in Directory.EnumerateFiles(folder))
            {
                string ext = Path.GetExtension(f).ToLowerInvariant();
                if (!s_ext.Contains(ext) || s_done.Contains(f)) continue;
                var info = new FileInfo(f);
                if (info.LastWriteTimeUtc < since) continue;
                if (s_seen.TryGetValue(f, out var prev) && prev.size == info.Length && info.Length > 0)
                {
                    if (Pending.Any(p => p.File == f)) continue;
                    Pending.Add(new PendingDownload { File = f, Name = Path.GetFileNameWithoutExtension(f), Bytes = info.Length, Megascans = LooksLikeMegascans(f) });
                    changed = true;
                }
                s_seen[f] = (info.Length, now);
            }
            if (changed) Changed?.Invoke();
        }

        public static void Ignore(PendingDownload p) { s_done.Add(p.File); Pending.Remove(p); Changed?.Invoke(); }

        public static void ImportAll()
        {
            foreach (var p in Pending.ToList()) Import(p);
        }

        /// <summary>Copies the file (or unpacks the zip) into the asset library, sets it up and records it.</summary>
        public static ImportOutcome Import(PendingDownload p)
        {
            s_done.Add(p.File);
            Pending.Remove(p);
            Changed?.Invoke();
            var a = new RemoteAsset
            {
                SourceId = "downloads", Id = Path.GetFileName(p.File), Name = CleanName(p.Name), Kind = AssetKind.Model,
                LicenceId = p.Megascans ? LicenceCatalog.FabStandard : DefaultLicence,
                LicenceLabel = p.Megascans ? "Megascans on Fab" : "",
            };
            string folder = AssetImportService.FolderFor(a);
            AgesPaths.Ensure(folder);
            string src = Path.Combine(LicenceStore.ProjectRoot, folder, AssetAutoSetup.SourceDir);
            Directory.CreateDirectory(src);
            try
            {
                if (p.File.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) SafeZip.Extract(p.File, src);
                else File.Copy(p.File, Path.Combine(src, Path.GetFileName(p.File)), true);
            }
            catch (Exception e) { return new ImportOutcome { Message = "Could not read " + Path.GetFileName(p.File) + ": " + e.Message, Folder = folder }; }

            // Model or surface: setup decides from the files. Megascans surface packs are materials, 3D packs are models.
            a.Kind = Directory.GetFiles(src, "*", SearchOption.AllDirectories).Any(f => new[] { ".fbx", ".glb", ".gltf", ".obj", ".dae" }.Contains(Path.GetExtension(f).ToLowerInvariant()))
                ? AssetKind.Model : AssetKind.Material;
            var meta = ReadMegascansJson(src);
            if (meta != null)
            {
                if (meta.name.Length > 0) a.Name = meta.name;
                a.Tags.AddRange(meta.tags);
                a.LicenceId = LicenceCatalog.FabStandard;
                a.Author = "Quixel Megascans";
                a.PageUrl = "https://www.fab.com/";
                p.Megascans = true;
            }
            AssetDatabase.Refresh();
            var fetched = new FetchResult { Ok = true, Asset = a, Message = "Imported from Downloads." };
            return AssetImportService.Finish(null, a, folder, fetched, AssetSetupOptions.Load());
        }

        static string CleanName(string stem)
        {
            string n = System.Text.RegularExpressions.Regex.Replace(stem, @"[_-]+", " ").Trim();
            return n.Length == 0 ? "Download" : n;
        }

        sealed class MegascansMeta { public string name = ""; public List<string> tags = new List<string>(); }

        /// <summary>Megascans exports carry a .json next to the maps with the asset's name and tags.</summary>
        static MegascansMeta ReadMegascansJson(string folder)
        {
            foreach (string f in Directory.GetFiles(folder, "*.json", SearchOption.AllDirectories))
            {
                if (!MiniJson.TryParse(File.ReadAllText(f), out object root) || !(root is Dictionary<string, object>)) continue;
                if (MiniJson.At(root, "semanticTags") == null && MiniJson.At(root, "meta") == null) continue;
                var m = new MegascansMeta { name = MiniJson.Str(root, "name") };
                if (m.name.Length == 0) m.name = MiniJson.Str(root, "semanticTags", "name");
                m.tags.AddRange(MiniJson.Strings(root, "tags"));
                m.tags.AddRange(MiniJson.Strings(root, "categories"));
                string type = MiniJson.Str(root, "semanticTags", "asset_type");
                if (type.Length > 0) m.tags.Add(type);
                return m;
            }
            return null;
        }
    }

    /// <summary>
    /// Assets bought on the Unity Asset Store. Unity offers no scripting call that lists "My Assets", so this reads the folder
    /// the Package Manager downloads to (the cache location in Preferences > Package Manager) for .unitypackage files and imports
    /// them with <see cref="AssetDatabase.ImportPackage"/>. Opening "My Assets" itself stays a click in the Package Manager.
    /// </summary>
    public static class AssetStoreCache
    {
        public sealed class Entry
        {
            public string File, Name, Publisher, Category;
            public long Bytes;
        }

        public static string DefaultFolder()
        {
            string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            if (Application.platform == RuntimePlatform.WindowsEditor)
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Unity", "Asset Store-5.x");
            if (Application.platform == RuntimePlatform.OSXEditor) return Path.Combine(home, "Library", "Unity", "Asset Store-5.x");
            return Path.Combine(home, ".local", "share", "unity3d", "Asset Store-5.x");
        }

        /// <summary>The cache layout is <c>&lt;root&gt;/&lt;publisher&gt;/&lt;category&gt;/&lt;name&gt;.unitypackage</c>.</summary>
        public static List<Entry> List(string root)
        {
            var list = new List<Entry>();
            if (!Directory.Exists(root)) return list;
            foreach (string f in Directory.EnumerateFiles(root, "*.unitypackage", SearchOption.AllDirectories))
            {
                string rel = f.Substring(root.Length).TrimStart(Path.DirectorySeparatorChar, '/');
                var parts = rel.Split(new[] { Path.DirectorySeparatorChar, '/' });
                list.Add(new Entry
                {
                    File = f, Name = Path.GetFileNameWithoutExtension(f), Bytes = new FileInfo(f).Length,
                    Publisher = parts.Length > 2 ? parts[0] : "", Category = parts.Length > 2 ? parts[1] : "",
                });
            }
            return list.OrderBy(e => e.Name, StringComparer.OrdinalIgnoreCase).ToList();
        }

        static HashSet<string> Snapshot()
        {
            var set = new HashSet<string>();
            foreach (string top in AssetDatabase.GetSubFolders("Assets"))
            {
                set.Add(top);
                foreach (string sub in AssetDatabase.GetSubFolders(top)) set.Add(sub);
            }
            return set;
        }

        /// <summary>Imports the package without a dialog and records it. The record covers the folders the import added.</summary>
        public static LicenceRecord Import(Entry e)
        {
            var before = Snapshot();
            AssetDatabase.ImportPackage(e.File, false);
            AssetDatabase.Refresh();
            var added = Snapshot().Except(before).OrderBy(p => p, StringComparer.Ordinal).ToList();
            // Keep the top-most new folders only.
            var top = added.Where(p => !added.Any(o => o != p && p.StartsWith(o + "/"))).ToList();
            return LicenceStore.AddOrUpdate(new LicenceRecord
            {
                name = e.Name, source = "Unity Asset Store", author = e.Publisher, assetId = Path.GetFileName(e.File),
                licenceId = LicenceCatalog.UnityAssetStore, paths = top,
                sourceUrl = "https://assetstore.unity.com/search#q=" + Uri.EscapeDataString(e.Name),
                notes = "Imported from the Package Manager cache. The author is the publisher folder name.",
            });
        }

        public static void OpenMyAssets() => EditorApplication.ExecuteMenuItem("Window/Package Management/Package Manager");
    }
}
