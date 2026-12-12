// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Credits.EditorTools
{
    /// <summary>One imported asset (or a folder of them): where it came from and what the licence allows.</summary>
    [Serializable]
    public sealed class LicenceRecord
    {
        public string id = Guid.NewGuid().ToString("N");
        public string name = "";
        /// <summary>Where it came from: "Poly Haven", "ambientCG", "Sketchfab", "Fab", "Unity Asset Store", "Own", ...</summary>
        public string source = "";
        /// <summary>The source's own id for the asset (a Sketchfab uid, a Poly Haven slug).</summary>
        public string assetId = "";
        public string author = "";
        public string authorUrl = "";
        /// <summary>Page of the asset on the source.</summary>
        public string sourceUrl = "";
        /// <summary>An id from <see cref="LicenceCatalog"/>.</summary>
        public string licenceId = LicenceCatalog.Unknown;
        public string licenceUrl = "";
        /// <summary>The licence text or a snapshot of it, saved so it survives the source page changing.</summary>
        public string licenceText = "";
        /// <summary>Project path of a screenshot or text file of the licence page (optional).</summary>
        public string proofPath = "";
        /// <summary>ISO date (UTC) the asset was imported.</summary>
        public string importedUtc = "";
        /// <summary>Project folders and files the record covers.</summary>
        public List<string> paths = new List<string>();
        /// <summary>Replaces the generated credit line.</summary>
        public string creditText = "";
        public string notes = "";
        /// <summary>False for assets used only while building (they stay out of the credits).</summary>
        public bool inGame = true;

        public LicenceInfo Licence => LicenceCatalog.Get(licenceId);

        public bool Covers(string path)
        {
            if (string.IsNullOrEmpty(path)) return false;
            foreach (string p in paths)
                if (path == p || path.StartsWith(p.TrimEnd('/') + "/", StringComparison.Ordinal)) return true;
            return false;
        }
    }

    /// <summary>Project-wide choices for the licence checks and the generated files.</summary>
    [Serializable]
    public sealed class CreditsSettings
    {
        public string gameName = "";
        /// <summary>The game is sold or earns money: non-commercial licences are errors.</summary>
        public bool commercialGame = true;
        /// <summary>A build stops while a licence error is open.</summary>
        public bool failBuildOnErrors;
        /// <summary>Also write CREDITS.md next to Assets.</summary>
        public bool writeRootCredits = true;
        /// <summary>Folders whose sub-folders must each have a record.</summary>
        public List<string> scanFolders = new List<string> { "Assets/AGES/Asset Library" };
        /// <summary>Lines added at the top of the credits (studio, thanks).</summary>
        public string extraCredits = "";
    }

    [Serializable]
    public sealed class LicenceFile
    {
        public int version = 1;
        public CreditsSettings settings = new CreditsSettings();
        public List<LicenceRecord> records = new List<LicenceRecord>();

        public LicenceRecord Find(string id) => records.FirstOrDefault(r => r.id == id);
    }

    /// <summary>
    /// Reads and writes the licence records: a JSON file next to the other generated AGES files
    /// (<c>Assets/AGES/Credits/licences.json</c>), easy to diff and merge. Every save rewrites the credits files.
    /// </summary>
    public static class LicenceStore
    {
        public const string System = "Credits";
        public const string FileName = "licences.json";

        /// <summary>Tests point this at a scratch folder; null uses <see cref="AgesPaths"/>.</summary>
        public static string FolderOverride;
        /// <summary>Tests turn this off to skip writing CREDITS files on every save.</summary>
        public static bool AutoWrite = true;

        public static string Folder => FolderOverride ?? AgesPaths.Shared(System);
        public static string FilePath => Folder + "/" + FileName;

        public static string ProjectRoot => Path.GetDirectoryName(Application.dataPath);

        public static bool Exists => File.Exists(Path.Combine(ProjectRoot, FilePath));

        public static LicenceFile Load()
        {
            string full = Path.Combine(ProjectRoot, FilePath);
            if (!File.Exists(full)) return new LicenceFile();
            try
            {
                var f = JsonUtility.FromJson<LicenceFile>(File.ReadAllText(full));
                if (f == null) return new LicenceFile();
                f.settings ??= new CreditsSettings();
                f.records ??= new List<LicenceRecord>();
                foreach (var r in f.records) r.paths ??= new List<string>();
                return f;
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[AGES Credits] {FilePath} could not be read ({e.Message}). Starting with an empty list; the file is left untouched until you save.");
                return new LicenceFile();
            }
        }

        public static void Save(LicenceFile file)
        {
            string folder = AgesPaths.Ensure(Folder);
            string full = Path.Combine(ProjectRoot, folder, FileName);
            string json = JsonUtility.ToJson(file, true);
            if (!File.Exists(full) || File.ReadAllText(full) != json)
            {
                File.WriteAllText(full, json);
                AssetDatabase.ImportAsset(folder + "/" + FileName, ImportAssetOptions.ForceSynchronousImport);
            }
            if (AutoWrite) CreditsGenerator.Write(file, Folder);
        }

        /// <summary>
        /// Adds a record, or updates the one for the same source asset (same source and asset id) or the same folder.
        /// Returns the stored record.
        /// </summary>
        public static LicenceRecord AddOrUpdate(LicenceRecord record)
        {
            var file = Load();
            var existing = file.records.FirstOrDefault(r => r.id == record.id) ??
                           file.records.FirstOrDefault(r => record.assetId.Length > 0 && r.source == record.source && r.assetId == record.assetId) ??
                           file.records.FirstOrDefault(r => record.paths.Count > 0 && r.paths.Count > 0 && r.paths.Intersect(record.paths).Any());
            if (record.importedUtc.Length == 0) record.importedUtc = DateTime.UtcNow.ToString("yyyy-MM-dd");
            if (record.licenceText.Length == 0 && record.licenceId != LicenceCatalog.Unknown)
                record.licenceText = LicenceCatalog.Snapshot(record.licenceId, DateTime.UtcNow);
            if (record.licenceUrl.Length == 0) record.licenceUrl = LicenceCatalog.Get(record.licenceId).Url;
            if (existing != null)
            {
                record.id = existing.id;
                file.records[file.records.IndexOf(existing)] = record;
            }
            else file.records.Add(record);
            Save(file);
            return record;
        }

        public static bool Remove(string id)
        {
            var file = Load();
            int n = file.records.RemoveAll(r => r.id == id);
            if (n > 0) Save(file);
            return n > 0;
        }

        /// <summary>The record whose paths cover an asset path, or null.</summary>
        public static LicenceRecord FindForAsset(string assetPath) => Load().records.FirstOrDefault(r => r.Covers(assetPath));
    }
}
