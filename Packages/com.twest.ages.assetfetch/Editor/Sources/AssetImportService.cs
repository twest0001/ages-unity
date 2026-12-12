// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    public sealed class ImportOutcome
    {
        public bool Ok;
        public bool Skipped;
        public string Message = "";
        public string Folder = "";
        public SetupResult Setup;
        public LicenceRecord Record;
    }

    /// <summary>
    /// Download, set up and record, in that order. <see cref="Download"/> runs off the main thread and uses no Unity API;
    /// <see cref="Finish"/> is the main-thread half. <see cref="ImportBlocking"/> does both for batch runs and tests.
    /// </summary>
    public static class AssetImportService
    {
        public static string LibrarySystem => "Asset Library";
        /// <summary>Tests point the library at a scratch folder; null uses <see cref="AgesPaths"/>.</summary>
        public static string LibraryRootOverride;
        public static string LibraryRoot => LibraryRootOverride ?? AgesPaths.Shared(LibrarySystem);

        /// <summary>The project folder for an asset: the same one when it was imported before (re-import), else a free name.</summary>
        public static string FolderFor(RemoteAsset a)
        {
            string root = LibraryRoot;
            var known = LicenceStore.Load().records.FirstOrDefault(r => r.assetId == a.Id && r.source == SourceName(a) && r.paths.Count > 0);
            if (known != null && AssetDatabase.IsValidFolder(known.paths[0])) return known.paths[0];
            string name = AssetSources.SafeName(a.Name);
            string path = root + "/" + name;
            for (int i = 2; Directory.Exists(Path.Combine(LicenceStore.ProjectRoot, path)); i++) path = root + "/" + name + " " + i;
            return path;
        }

        public static string SourceName(RemoteAsset a) =>
            AssetSources.Find(a.SourceId)?.DisplayName ?? (a.SourceId == "downloads" ? (a.LicenceId == LicenceCatalog.FabStandard ? "Fab" : "Download") : a.SourceId);

        /// <summary>
        /// Downloads into <c>&lt;folder&gt;/Source</c>. Call it on the main thread (a source may read the account token before its first
        /// await); everything after that runs without Unity API, so awaiting it with .GetAwaiter().GetResult() cannot deadlock.
        /// </summary>
        public static async Task<FetchResult> Download(IAssetSource source, RemoteAsset asset, string folder, FetchOptions options, Action<float> progress, CancellationToken ct)
        {
            string dest = Path.Combine(LicenceStore.ProjectRoot, folder, AssetAutoSetup.SourceDir);
            Directory.CreateDirectory(dest);
            return await source.Fetch(asset, dest, options, progress, ct).ConfigureAwait(false);
        }

        /// <summary>Main thread: sets the downloaded files up and writes the licence record and credits.</summary>
        public static ImportOutcome Finish(IAssetSource source, RemoteAsset asset, string folder, FetchResult fetched, AssetSetupOptions options)
        {
            var outcome = new ImportOutcome { Folder = folder };
            if (fetched.Skipped) { outcome.Skipped = true; outcome.Message = fetched.Message; return outcome; }
            if (!fetched.Ok) { outcome.Message = fetched.Message; return outcome; }

            var shown = fetched.Asset ?? asset;
            var record = AddRecord(shown, folder);
            var setup = AssetAutoSetup.Run(new SetupRequest
            {
                Folder = folder, Name = asset.Name, Kind = asset.Kind, StatedSizeMeters = asset.SizeMeters,
                Words = asset.Tags.Concat(asset.Categories).ToList(), Options = options,
                SourceName = SourceName(asset), SourceAssetId = asset.Id, LicenceRecordId = record.id,
            });
            outcome.Setup = setup;
            outcome.Record = record;
            outcome.Ok = setup.Ok;
            outcome.Message = setup.Ok ? $"{asset.Name}: set up ({setup.Category})." : $"{asset.Name}: setup failed. {setup.Error}";
            return outcome;
        }

        public static LicenceRecord AddRecord(RemoteAsset a, string folder) =>
            LicenceStore.AddOrUpdate(new LicenceRecord
            {
                name = a.Name, source = SourceName(a), assetId = a.Id, author = a.Author, authorUrl = a.AuthorUrl, sourceUrl = a.PageUrl,
                licenceId = a.LicenceId, paths = new List<string> { folder },
                notes = a.LicenceLabel.Length > 0 && LicenceCatalog.Get(a.LicenceId).Id != a.LicenceLabel ? "Source says: " + a.LicenceLabel : "",
            });

        /// <summary>Download, set up and record, waiting for the network. For batch methods and tests; the window uses the two halves.</summary>
        public static ImportOutcome ImportBlocking(IAssetSource source, RemoteAsset asset, FetchOptions fetch, AssetSetupOptions options, string folder = null)
        {
            folder = folder ?? FolderFor(asset);
            AgesPaths.Ensure(folder);
            var fetched = Download(source, asset, folder, fetch, null, CancellationToken.None).GetAwaiter().GetResult();
            return Finish(source, asset, folder, fetched, options);
        }
    }
}
