// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    public enum AssetKind { Model, Material, Hdri }

    /// <summary>An asset listed by a source, before it is downloaded.</summary>
    public sealed class RemoteAsset
    {
        public string SourceId = "";
        /// <summary>The source's own id (a Poly Haven slug, a Sketchfab uid).</summary>
        public string Id = "";
        public string Name = "";
        public string Author = "";
        public string AuthorUrl = "";
        /// <summary>A licence id from the credits catalog (CC0-1.0, CC-BY-4.0, ...).</summary>
        public string LicenceId = "UNKNOWN";
        public string LicenceLabel = "";
        public string PageUrl = "";
        public string ThumbnailUrl = "";
        public AssetKind Kind;
        public List<string> Tags = new List<string>();
        public List<string> Categories = new List<string>();
        public bool Downloadable = true;
        /// <summary>Real-world size in metres when the source states it (zero when unknown).</summary>
        public Vector3 SizeMeters;
        public long SizeBytes;
    }

    public sealed class SearchQuery
    {
        public string Text = "";
        public AssetKind Kind = AssetKind.Model;
        public int PageSize = 24;
        /// <summary>Page number (Poly Haven, ambientCG) starting at 0.</summary>
        public int Page;
        /// <summary>Opaque cursor (Sketchfab); empty for the first page.</summary>
        public string Cursor = "";
        /// <summary>Sketchfab licence filter: "cc0", "by", "by-sa", "" for any downloadable licence.</summary>
        public string LicenceFilter = "cc0";
    }

    public sealed class SearchResult
    {
        public List<RemoteAsset> Items = new List<RemoteAsset>();
        public bool HasMore;
        public string NextCursor = "";
        public int Total;
        /// <summary>Set when the search failed; the window shows it.</summary>
        public string Error = "";
    }

    public sealed class FetchOptions
    {
        /// <summary>"1k", "2k", "4k", "8k": the nearest the source has is used.</summary>
        public string Resolution = "2k";
        /// <summary>Take a source's glTF instead of its FBX where it offers both. glTF always wins when there is no FBX.</summary>
        public bool PreferGltf;
    }

    public sealed class FetchResult
    {
        public bool Ok;
        /// <summary>True when nothing was tried because the source needs an account the user has not added: not an error.</summary>
        public bool Skipped;
        public string Message = "";
        /// <summary>Files written, relative to the destination folder.</summary>
        public List<string> Files = new List<string>();
        /// <summary>The asset as the source describes it after download (licence and author filled in when the search lacked them).</summary>
        public RemoteAsset Asset;

        public static FetchResult Skip(string why) => new FetchResult { Skipped = true, Message = why };
        public static FetchResult Fail(string why) => new FetchResult { Message = why };
    }

    /// <summary>A place assets come from.</summary>
    public interface IAssetSource
    {
        string Id { get; }
        string DisplayName { get; }
        /// <summary>The source's terms page; shown in the window.</summary>
        string TermsUrl { get; }
        /// <summary>The kinds this source lists.</summary>
        IReadOnlyList<AssetKind> Kinds { get; }
        /// <summary>True for sources that need an account token to download.</summary>
        bool NeedsToken { get; }
        Task<SearchResult> Search(SearchQuery query, CancellationToken ct);
        /// <summary>Downloads into <paramref name="folder"/> (an absolute folder). Runs off the main thread: no Unity API.</summary>
        Task<FetchResult> Fetch(RemoteAsset asset, string folder, FetchOptions options, Action<float> progress, CancellationToken ct);
    }

    public static class AssetSources
    {
        public static readonly IAssetSource PolyHaven = new PolyHavenSource();
        public static readonly IAssetSource AmbientCg = new AmbientCgSource();
        public static readonly IAssetSource Sketchfab = new SketchfabSource();

        public static IReadOnlyList<IAssetSource> Online { get; } = new[] { PolyHaven, AmbientCg, Sketchfab };

        public static IAssetSource Find(string id)
        {
            foreach (var s in Online) if (s.Id == id) return s;
            return null;
        }

        /// <summary>Resolution keys in order, "1k" to "16k".</summary>
        static readonly string[] s_res = { "1k", "2k", "3k", "4k", "6k", "8k", "12k", "16k", "20k" };

        /// <summary>The wanted resolution if offered, else the nearest lower one, else the nearest higher.</summary>
        public static string NearestResolution(IEnumerable<string> offered, string wanted)
        {
            var have = new List<string>(offered);
            if (have.Contains(wanted)) return wanted;
            int w = Array.IndexOf(s_res, wanted);
            string best = null;
            int bestScore = int.MaxValue;
            foreach (string r in have)
            {
                int i = Array.IndexOf(s_res, r);
                if (i < 0) continue;
                int score = i <= w ? (w - i) : 100 + (i - w);
                if (score < bestScore) { bestScore = score; best = r; }
            }
            return best ?? (have.Count > 0 ? have[0] : null);
        }

        /// <summary>A name safe to use as a folder or file name.</summary>
        public static string SafeName(string name)
        {
            var sb = new System.Text.StringBuilder();
            foreach (char c in name ?? "")
                sb.Append(char.IsLetterOrDigit(c) || c == '_' || c == '-' || c == ' ' ? c : '_');
            string s = sb.ToString().Trim().Trim('.');
            return s.Length == 0 ? "Asset" : (s.Length > 60 ? s.Substring(0, 60).TrimEnd() : s);
        }

        public static string Md5(string file)
        {
            using (var md5 = System.Security.Cryptography.MD5.Create())
            using (var f = File.OpenRead(file))
            {
                var h = md5.ComputeHash(f);
                return BitConverter.ToString(h).Replace("-", "").ToLowerInvariant();
            }
        }
    }
}
