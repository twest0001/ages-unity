// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Ages.Credits.EditorTools;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>
    /// ambientCG, API v2 (public, no account; v3 needs a Patreon-linked token and v2 is frozen but still served).
    /// All assets are CC0. Downloads are zip files from ambientCG.com/get. Terms: https://docs.ambientcg.com/api/v2/
    /// </summary>
    public sealed class AmbientCgSource : IAssetSource
    {
        public const string BaseUrl = "https://ambientcg.com/api/v2/full_json";
        public string Id => "ambientcg";
        public string DisplayName => "ambientCG";
        public string TermsUrl => "https://docs.ambientcg.com/license/";
        public IReadOnlyList<AssetKind> Kinds { get; } = new[] { AssetKind.Material, AssetKind.Model, AssetKind.Hdri };
        public bool NeedsToken => false;

        static string TypeName(AssetKind k) => k == AssetKind.Material ? "Material" : k == AssetKind.Model ? "3DModel" : "HDRI";

        public static string QueryUrl(SearchQuery q) =>
            $"{BaseUrl}?type={TypeName(q.Kind)}&q={Uri.EscapeDataString(q.Text ?? "")}&sort=Popular&limit={q.PageSize}&offset={q.Page * q.PageSize}" +
            "&include=downloadData,imageData,tagData,displayData";

        public async Task<SearchResult> Search(SearchQuery q, CancellationToken ct)
        {
            var reply = await AgesHttp.Current.GetString(QueryUrl(q), null, ct).ConfigureAwait(false);
            if (!reply.Ok) return new SearchResult { Error = PolyHavenSource.Failure("ambientCG", reply) };
            var r = ParseSearch(reply.Text, q);
            if (r == null) return new SearchResult { Error = "ambientCG answered, but the list could not be read." };
            return r;
        }

        public static SearchResult ParseSearch(string json, SearchQuery q)
        {
            if (!MiniJson.TryParse(json, out object root) || !(root is Dictionary<string, object>)) return null;
            var result = new SearchResult { Total = (int)MiniJson.Num(root, 0, "numberOfResults") };
            if (MiniJson.List(MiniJson.At(root, "foundAssets")) is List<object> found)
                foreach (object a in found)
                {
                    string id = MiniJson.Str(a, "assetId");
                    if (id.Length == 0) continue;
                    var item = new RemoteAsset
                    {
                        SourceId = "ambientcg", Id = id, Kind = q.Kind,
                        Name = MiniJson.Str(a, "displayName") is string n && n.Length > 0 ? n : id,
                        Author = "ambientCG", AuthorUrl = "https://ambientcg.com",
                        PageUrl = MiniJson.Str(a, "shortLink") is string l && l.Length > 0 ? l : "https://ambientcg.com/a/" + id,
                        LicenceId = LicenceCatalog.Cc0, LicenceLabel = "CC0",
                        ThumbnailUrl = MiniJson.Str(a, "previewImage", "256-PNG"),
                    };
                    item.Tags.AddRange(MiniJson.Strings(a, "tags"));
                    string cat = MiniJson.Str(a, "displayCategory");
                    if (cat.Length > 0) item.Categories.Add(cat);
                    // dimensionX/Y/Z are centimetres (the real size of the tile or the model).
                    if (q.Kind == AssetKind.Model)
                        item.SizeMeters = new Vector3((float)MiniJson.Num(a, 0, "dimensionX"), (float)MiniJson.Num(a, 0, "dimensionZ"), (float)MiniJson.Num(a, 0, "dimensionY")) * 0.01f;
                    item.SizeBytes = (long)MiniJson.Num(PickDownload(a, "2K"), 0, "size");
                    result.Items.Add(item);
                }
            result.HasMore = (q.Page + 1) * q.PageSize < result.Total;
            return result;
        }

        /// <summary>The zip download entry that best matches a resolution ("2K" picks "2K-JPG").</summary>
        public static Dictionary<string, object> PickDownload(object asset, string resolution)
        {
            var downloads = MiniJson.List(MiniJson.At(asset, "downloadFolders", "default", "downloadFiletypeCategories", "zip", "downloads"));
            if (downloads == null) return null;
            string want = resolution.ToUpperInvariant();
            Dictionary<string, object> best = null;
            foreach (object d in downloads)
            {
                string attr = MiniJson.Str(d, "attribute").ToUpperInvariant();
                if (attr == want + "-JPG") return (Dictionary<string, object>)d;
                if (attr.StartsWith(want + "-") && best == null && !attr.Contains("PNG")) best = (Dictionary<string, object>)d;
            }
            if (best != null) return best;
            foreach (object d in downloads) // otherwise the smallest JPG zip
                if (MiniJson.Str(d, "attribute").EndsWith("-JPG")) return (Dictionary<string, object>)d;
            return downloads.Count > 0 ? downloads[0] as Dictionary<string, object> : null;
        }

        public async Task<FetchResult> Fetch(RemoteAsset asset, string folder, FetchOptions options, Action<float> progress, CancellationToken ct)
        {
            // The list answer carries the links; ask for just this asset.
            var reply = await AgesHttp.Current.GetString(
                $"{BaseUrl}?id={Uri.EscapeDataString(asset.Id)}&include=downloadData", null, ct).ConfigureAwait(false);
            if (!reply.Ok) return FetchResult.Fail(PolyHavenSource.Failure("ambientCG", reply));
            if (!MiniJson.TryParse(reply.Text, out object root)) return FetchResult.Fail("ambientCG's answer could not be read.");
            var first = MiniJson.List(MiniJson.At(root, "foundAssets"))?.FirstOrDefault();
            var pick = first == null ? null : PickDownload(first, options.Resolution);
            string url = MiniJson.Str(pick, "downloadLink");
            if (url.Length == 0) return FetchResult.Fail("ambientCG lists no download for " + asset.Name + ".");
            if (!url.StartsWith("https://ambientcg.com/", StringComparison.Ordinal)) return FetchResult.Fail("ambientCG gave a download link on another site; refused.");

            string zip = Path.Combine(folder, "_download.zip");
            try
            {
                await AgesHttp.Current.Download(url, zip, null, (d, t) => { if (t > 0) progress?.Invoke(d / (float)t * 0.9f); }, ct).ConfigureAwait(false);
                var files = SafeZip.Extract(zip, folder);
                File.Delete(zip);
                progress?.Invoke(1f);
                return new FetchResult { Ok = true, Asset = asset, Files = files, Message = $"{files.Count} file(s) from ambientCG." };
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
            catch (Exception e) { return FetchResult.Fail("Download failed: " + e.GetBaseException().Message); }
        }
    }
}
