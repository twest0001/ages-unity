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
    /// Poly Haven (api.polyhaven.com). Public, no account; every request carries our User-Agent as the API asks.
    /// All assets are CC0. The API asks that products built on the live API credit Poly Haven, so the generated
    /// credits add a "Powered by Poly Haven" line. Terms: https://polyhaven.com/our-api
    /// </summary>
    public sealed class PolyHavenSource : IAssetSource
    {
        public const string BaseUrl = "https://api.polyhaven.com";
        public string Id => "polyhaven";
        public string DisplayName => "Poly Haven";
        public string TermsUrl => "https://polyhaven.com/our-api";
        public IReadOnlyList<AssetKind> Kinds { get; } = new[] { AssetKind.Model, AssetKind.Material, AssetKind.Hdri };
        public bool NeedsToken => false;

        // The whole list of one type is one request (a few hundred entries); it is kept for the session and filtered here.
        readonly Dictionary<string, List<RemoteAsset>> _cache = new Dictionary<string, List<RemoteAsset>>();

        static string TypeKey(AssetKind k) => k == AssetKind.Model ? "models" : k == AssetKind.Material ? "textures" : "hdris";

        public async Task<SearchResult> Search(SearchQuery q, CancellationToken ct)
        {
            string key = TypeKey(q.Kind);
            if (!_cache.TryGetValue(key, out var all))
            {
                var reply = await AgesHttp.Current.GetString($"{BaseUrl}/assets?t={key}", null, ct).ConfigureAwait(false);
                if (!reply.Ok) return new SearchResult { Error = Failure("Poly Haven", reply) };
                all = ParseList(reply.Text, q.Kind);
                if (all == null) return new SearchResult { Error = "Poly Haven answered, but the list could not be read." };
                _cache[key] = all;
            }
            return Page(Filter(all, q.Text), q);
        }

        internal static string Failure(string source, HttpReply r) =>
            r.Status == 0 ? $"{source} could not be reached: {r.Error}" : $"{source} answered {r.Status}.";

        public static List<RemoteAsset> Filter(List<RemoteAsset> all, string text)
        {
            string[] words = (text ?? "").ToLowerInvariant().Split(new[] { ' ', ',' }, StringSplitOptions.RemoveEmptyEntries);
            if (words.Length == 0) return all;
            return all.Where(a =>
            {
                string hay = (a.Name + " " + a.Id + " " + string.Join(" ", a.Tags) + " " + string.Join(" ", a.Categories)).ToLowerInvariant();
                return words.All(hay.Contains);
            }).ToList();
        }

        static SearchResult Page(List<RemoteAsset> list, SearchQuery q)
        {
            var r = new SearchResult { Total = list.Count };
            r.Items = list.Skip(q.Page * q.PageSize).Take(q.PageSize).ToList();
            r.HasMore = (q.Page + 1) * q.PageSize < list.Count;
            return r;
        }

        public static List<RemoteAsset> ParseList(string json, AssetKind kind)
        {
            if (!MiniJson.TryParse(json, out object root) || !(root is Dictionary<string, object> d)) return null;
            var list = new List<RemoteAsset>();
            foreach (var kv in d)
            {
                var a = new RemoteAsset
                {
                    SourceId = "polyhaven", Id = kv.Key, Kind = kind,
                    Name = MiniJson.Str(kv.Value, "name") is string n && n.Length > 0 ? n : kv.Key,
                    PageUrl = "https://polyhaven.com/a/" + kv.Key,
                    ThumbnailUrl = $"https://cdn.polyhaven.com/asset_img/thumbs/{kv.Key}.png?width=256&height=256",
                    LicenceId = LicenceCatalog.Cc0, LicenceLabel = "CC0",
                };
                var authors = MiniJson.Dict(MiniJson.At(kv.Value, "authors"));
                if (authors != null) a.Author = string.Join(", ", authors.Keys);
                a.Tags.AddRange(MiniJson.Strings(kv.Value, "tags"));
                a.Categories.AddRange(MiniJson.Strings(kv.Value, "categories"));
                // Model dimensions are millimetres: [x, y, z].
                if (kind == AssetKind.Model && MiniJson.List(MiniJson.At(kv.Value, "dimensions")) is List<object> dim && dim.Count >= 3 &&
                    dim[0] is double dx && dim[1] is double dy && dim[2] is double dz)
                    a.SizeMeters = new Vector3((float)dx, (float)dy, (float)dz) * 0.001f;
                list.Add(a);
            }
            list.Sort((x, y) => string.Compare(x.Name, y.Name, StringComparison.OrdinalIgnoreCase));
            return list;
        }

        public async Task<FetchResult> Fetch(RemoteAsset asset, string folder, FetchOptions options, Action<float> progress, CancellationToken ct)
        {
            var reply = await AgesHttp.Current.GetString($"{BaseUrl}/files/{asset.Id}", null, ct).ConfigureAwait(false);
            if (!reply.Ok) return FetchResult.Fail(Failure("Poly Haven", reply));
            if (!MiniJson.TryParse(reply.Text, out object files)) return FetchResult.Fail("Poly Haven's file list could not be read.");
            var plan = Plan(files, asset.Kind, options.Resolution, options.PreferGltf);
            if (plan.Count == 0) return FetchResult.Fail("Poly Haven lists no files this tool can use for " + asset.Name + ".");

            var result = new FetchResult { Asset = asset };
            for (int i = 0; i < plan.Count; i++)
            {
                var f = plan[i];
                string dest = Path.Combine(folder, f.Path);
                try
                {
                    await AgesHttp.Current.Download(f.Url, dest, null, null, ct).ConfigureAwait(false);
                    if (!string.IsNullOrEmpty(f.Md5) && AssetSources.Md5(dest) != f.Md5)
                    {
                        File.Delete(dest);
                        return FetchResult.Fail("A downloaded file did not match its checksum: " + Path.GetFileName(f.Path));
                    }
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
                catch (Exception e) { return FetchResult.Fail("Download failed: " + e.GetBaseException().Message); }
                result.Files.Add(f.Path);
                progress?.Invoke((i + 1f) / plan.Count);
            }
            result.Ok = true;
            result.Message = $"{plan.Count} file(s) from Poly Haven.";
            return result;
        }

        public sealed class PlannedFile { public string Path, Url, Md5; }

        static readonly string[] s_mapKeys = { "Diffuse", "nor_gl", "arm", "Rough", "Metal", "AO" };

        /// <summary>Which files to download for an asset, from Poly Haven's /files answer.</summary>
        public static List<PlannedFile> Plan(object files, AssetKind kind, string resolution, bool preferGltf = false)
        {
            var plan = new List<PlannedFile>();
            if (kind == AssetKind.Hdri)
            {
                var hdri = MiniJson.Dict(MiniJson.At(files, "hdri"));
                string res = hdri == null ? null : AssetSources.NearestResolution(hdri.Keys, resolution);
                if (res == null) return plan;
                foreach (string ext in new[] { "hdr", "exr" })
                    if (MiniJson.At(hdri[res], ext) is Dictionary<string, object> f)
                    {
                        plan.Add(Make(f, "hdri"));
                        break;
                    }
                return plan;
            }

            if (kind == AssetKind.Model)
            {
                var fbx = MiniJson.Dict(MiniJson.At(files, "fbx"));
                string res = fbx == null ? null : AssetSources.NearestResolution(fbx.Keys, resolution);
                bool haveFbx = res != null && MiniJson.At(fbx[res], "fbx") is Dictionary<string, object>;
                if (preferGltf || !haveFbx)
                {
                    var gltf = PlanGltf(files, resolution);
                    if (gltf != null) return gltf; // the glTF lists its own textures
                }
                if (!haveFbx) return plan;
                plan.Add(Make((Dictionary<string, object>)MiniJson.At(fbx[res], "fbx"), "model"));
            }

            // Texture maps: jpg for colour, png for data; the packed "arm" map (occlusion, roughness, metal) wins over single maps.
            bool hasArm = MiniJson.At(files, "arm") != null;
            foreach (string key in s_mapKeys)
            {
                if (hasArm && (key == "Rough" || key == "Metal" || key == "AO")) continue;
                var byRes = MiniJson.Dict(MiniJson.At(files, key));
                if (byRes == null) continue;
                string res = AssetSources.NearestResolution(byRes.Keys, resolution);
                if (res == null) continue;
                var byExt = MiniJson.Dict(byRes[res]);
                if (byExt == null) continue;
                string ext = new[] { "jpg", "png" }.FirstOrDefault(byExt.ContainsKey);
                if (ext != null && byExt[ext] is Dictionary<string, object> f) plan.Add(Make(f, "textures"));
            }
            if (kind == AssetKind.Model && plan.Count == 1) PlanVariant(files, resolution, plan);
            return plan;
        }

        /// <summary>The glTF and the files it points to (.bin, textures), kept in their relative places next to it. Null if there is no glTF.</summary>
        static List<PlannedFile> PlanGltf(object files, string resolution)
        {
            var gltf = MiniJson.Dict(MiniJson.At(files, "gltf"));
            string res = gltf == null ? null : AssetSources.NearestResolution(gltf.Keys, resolution);
            if (res == null || !(MiniJson.At(gltf[res], "gltf") is Dictionary<string, object> m)) return null;
            var plan = new List<PlannedFile> { Make(m, "model") };
            var include = MiniJson.Dict(MiniJson.At(m, "include"));
            if (include != null)
                foreach (var kv in include)
                    if (kv.Value is Dictionary<string, object> f && !kv.Key.Contains("..") && !Path.IsPathRooted(kv.Key) && !kv.Key.StartsWith("/") && !kv.Key.Contains("\\"))
                        plan.Add(new PlannedFile { Url = MiniJson.Str(f, "url"), Md5 = MiniJson.Str(f, "md5"), Path = "model/" + kv.Key });
            return plan;
        }

        /// <summary>Models sold in colour variants (Barrel_01: explosive, oxide_green, ...) list their maps as "variant_diff", "variant_nor_gl" and so on. The first variant is used.</summary>
        static void PlanVariant(object files, string resolution, List<PlannedFile> plan)
        {
            var all = MiniJson.Dict(files);
            if (all == null) return;
            string variant = all.Keys.Where(k => k.EndsWith("_diff", StringComparison.Ordinal)).Select(k => k.Substring(0, k.Length - 5)).OrderBy(k => k, StringComparer.Ordinal).FirstOrDefault();
            if (variant == null) return;
            bool hasArm = all.ContainsKey(variant + "_arm");
            foreach (string suffix in new[] { "diff", "nor_gl", "arm", "roughness", "metallic" })
            {
                if (hasArm && (suffix == "roughness" || suffix == "metallic")) continue;
                var byRes = MiniJson.Dict(MiniJson.At(files, variant + "_" + suffix));
                if (byRes == null) continue;
                string res = AssetSources.NearestResolution(byRes.Keys, resolution);
                if (res == null) continue;
                var byExt = MiniJson.Dict(byRes[res]);
                string ext = byExt == null ? null : new[] { "jpg", "png" }.FirstOrDefault(byExt.ContainsKey);
                if (ext != null && byExt[ext] is Dictionary<string, object> f) plan.Add(Make(f, "textures"));
            }
        }

        static PlannedFile Make(Dictionary<string, object> f, string folder)
        {
            string url = MiniJson.Str(f, "url");
            return new PlannedFile { Url = url, Md5 = MiniJson.Str(f, "md5"), Path = folder + "/" + Path.GetFileName(new Uri(url).AbsolutePath) };
        }
    }
}
