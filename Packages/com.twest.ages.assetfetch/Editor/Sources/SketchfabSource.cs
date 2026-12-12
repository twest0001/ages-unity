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
    /// Sketchfab Data API v3. Searching is public. Downloading needs the user's own account token (Settings > API token on
    /// sketchfab.com, or an OAuth access token) and only works for models the account may download: its own, purchased
    /// ones, and models whose author enabled downloads. Download links expire after about five minutes, so each is used at once.
    /// Without a token a download is skipped with an explanation. Terms: https://sketchfab.com/developers/guidelines
    /// </summary>
    public sealed class SketchfabSource : IAssetSource
    {
        public const string BaseUrl = "https://api.sketchfab.com/v3";
        public string Id => "sketchfab";
        public string DisplayName => "Sketchfab";
        public string TermsUrl => "https://sketchfab.com/developers/guidelines";
        public IReadOnlyList<AssetKind> Kinds { get; } = new[] { AssetKind.Model };
        public bool NeedsToken => true;

        public static string SearchUrl(SearchQuery q)
        {
            string url = $"{BaseUrl}/search?type=models&downloadable=true&count={q.PageSize}&q={Uri.EscapeDataString(q.Text ?? "")}";
            if (!string.IsNullOrEmpty(q.LicenceFilter)) url += "&license=" + Uri.EscapeDataString(q.LicenceFilter);
            if (!string.IsNullOrEmpty(q.Cursor)) url += "&cursor=" + Uri.EscapeDataString(q.Cursor);
            return url;
        }

        public async Task<SearchResult> Search(SearchQuery q, CancellationToken ct)
        {
            var reply = await AgesHttp.Current.GetString(SearchUrl(q), null, ct).ConfigureAwait(false);
            if (!reply.Ok) return new SearchResult { Error = PolyHavenSource.Failure("Sketchfab", reply) };
            var r = ParseSearch(reply.Text);
            return r ?? new SearchResult { Error = "Sketchfab answered, but the list could not be read." };
        }

        public static SearchResult ParseSearch(string json)
        {
            if (!MiniJson.TryParse(json, out object root) || !(root is Dictionary<string, object>)) return null;
            var result = new SearchResult();
            if (MiniJson.List(MiniJson.At(root, "results")) is List<object> list)
                foreach (object m in list) result.Items.Add(ParseModel(m));
            string next = MiniJson.Str(root, "cursors", "next");
            result.NextCursor = next;
            result.HasMore = next.Length > 0;
            return result;
        }

        public static RemoteAsset ParseModel(object m)
        {
            var a = new RemoteAsset
            {
                SourceId = "sketchfab", Id = MiniJson.Str(m, "uid"), Name = MiniJson.Str(m, "name"),
                Author = MiniJson.Str(m, "user", "displayName") is string d && d.Length > 0 ? d : MiniJson.Str(m, "user", "username"),
                AuthorUrl = MiniJson.Str(m, "user", "profileUrl"),
                PageUrl = MiniJson.Str(m, "viewerUrl"), Kind = AssetKind.Model,
                Downloadable = MiniJson.Bool(m, "isDownloadable"),
            };
            if (a.Name.Length == 0) a.Name = a.Id;
            // Licences come as {"slug": "cc0", "label": "CC0 Public Domain"} (the list gives the label, a single model both).
            string slug = MiniJson.Str(m, "license", "slug"), label = MiniJson.Str(m, "license", "label");
            a.LicenceLabel = label.Length > 0 ? label : slug;
            a.LicenceId = LicenceCatalog.Parse(slug.Length > 0 ? (slug.StartsWith("cc") || slug == "st" || slug == "ed" ? slug : "cc-" + slug) : label);
            if (slug == "st") a.LicenceId = LicenceCatalog.SketchfabStandard;
            if (slug == "ed") a.LicenceId = LicenceCatalog.SketchfabEditorial;
            foreach (object t in MiniJson.List(MiniJson.At(m, "tags")) ?? new List<object>())
                if (MiniJson.Str(t, "name") is string tn && tn.Length > 0) a.Tags.Add(tn);
            foreach (object c in MiniJson.List(MiniJson.At(m, "categories")) ?? new List<object>())
                if (MiniJson.Str(c, "name") is string cn && cn.Length > 0) a.Categories.Add(cn);
            // The thumbnail closest to 256 px wide.
            int best = int.MaxValue;
            foreach (object img in MiniJson.List(MiniJson.At(m, "thumbnails", "images")) ?? new List<object>())
            {
                int w = (int)MiniJson.Num(img, 0, "width");
                if (w > 0 && Math.Abs(w - 256) < best) { best = Math.Abs(w - 256); a.ThumbnailUrl = MiniJson.Str(img, "url"); }
            }
            return a;
        }

        public static Dictionary<string, string> AuthHeaders(string source = "sketchfab")
        {
            string token = TokenStore.Get(source);
            return new Dictionary<string, string> { ["Authorization"] = TokenStore.Scheme(source) + " " + token };
        }

        public async Task<FetchResult> Fetch(RemoteAsset asset, string folder, FetchOptions options, Action<float> progress, CancellationToken ct)
        {
            if (!TokenStore.Has(Id))
                return FetchResult.Skip("Sketchfab downloads need your own account token. Add it under Accounts (Sketchfab > Settings > API token). Skipped.");
            var headers = AuthHeaders();

            // Fill in the licence and author from the model's own page when the search did not carry them.
            if (asset.LicenceId == LicenceCatalog.Unknown || asset.Author.Length == 0)
            {
                var detail = await AgesHttp.Current.GetString($"{BaseUrl}/models/{Uri.EscapeDataString(asset.Id)}", null, ct).ConfigureAwait(false);
                if (detail.Ok && MiniJson.TryParse(detail.Text, out object model))
                {
                    var full = ParseModel(model);
                    if (full.LicenceId != LicenceCatalog.Unknown) { asset.LicenceId = full.LicenceId; asset.LicenceLabel = full.LicenceLabel; }
                    if (asset.Author.Length == 0) { asset.Author = full.Author; asset.AuthorUrl = full.AuthorUrl; }
                }
            }

            var reply = await AgesHttp.Current.GetString($"{BaseUrl}/models/{Uri.EscapeDataString(asset.Id)}/download", headers, ct).ConfigureAwait(false);
            if (reply.Status == 401) return FetchResult.Skip("Sketchfab rejected the token. Check it under Accounts. Skipped.");
            if (reply.Status == 403) return FetchResult.Skip("Your Sketchfab account may not download this model (the author has not enabled downloads, or it was not purchased). Skipped.");
            if (reply.Status == 429) return FetchResult.Fail("Sketchfab says too many requests. Try again in a few minutes.");
            if (!reply.Ok) return FetchResult.Fail(PolyHavenSource.Failure("Sketchfab", reply));
            if (!MiniJson.TryParse(reply.Text, out object links)) return FetchResult.Fail("Sketchfab's download answer could not be read.");

            string url = null;
            foreach (string format in new[] { "gltf", "glb" })
            {
                url = MiniJson.Str(links, format, "url");
                if (url.Length > 0) break;
            }
            if (string.IsNullOrEmpty(url)) return FetchResult.Fail("Sketchfab offers no glTF download for this model.");

            string zip = Path.Combine(folder, "_download.zip");
            try
            {
                // The link is already signed: no Authorization header is sent to the storage host.
                await AgesHttp.Current.Download(url, zip, null, (d, t) => { if (t > 0) progress?.Invoke(d / (float)t * 0.9f); }, ct).ConfigureAwait(false);
                var files = SafeZip.Extract(zip, folder);
                File.Delete(zip);
                progress?.Invoke(1f);
                return new FetchResult { Ok = true, Asset = asset, Files = files, Message = $"{files.Count} file(s) from Sketchfab." };
            }
            catch (InvalidDataException)
            {
                // A single .glb served directly rather than a zip.
                string glb = Path.Combine(folder, AssetSources.SafeName(asset.Name) + ".glb");
                if (File.Exists(zip)) File.Move(zip, glb);
                return new FetchResult { Ok = true, Asset = asset, Files = { Path.GetFileName(glb) }, Message = "1 file from Sketchfab." };
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
            catch (Exception e) { return FetchResult.Fail("Download failed: " + e.GetBaseException().Message); }
        }
    }
}
