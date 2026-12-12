// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;

namespace Ages.AssetFetch.EditorTools
{
    public enum MapKind
    {
        None, Albedo, Normal, NormalDX, Roughness, Gloss, Metallic, Occlusion,
        /// <summary>Packed: R occlusion, G roughness, B metallic (Poly Haven "arm", glTF "ORM").</summary>
        Packed,
        Height, Opacity, Emissive,
    }

    /// <summary>The maps of one material, found by file name.</summary>
    public sealed class TextureSet
    {
        public string Key = "";
        public readonly Dictionary<MapKind, string> Maps = new Dictionary<MapKind, string>();
        public bool Has(MapKind k) => Maps.ContainsKey(k);
        public string Get(MapKind k) => Maps.TryGetValue(k, out var p) ? p : null;
    }

    /// <summary>Reads texture file names from the common sources (ambientCG, Poly Haven, Megascans, glTF exports) into material sets.</summary>
    public static class TextureSets
    {
        public static readonly string[] Extensions = { ".png", ".jpg", ".jpeg", ".tga", ".exr", ".tif", ".tiff", ".bmp" };

        static readonly Dictionary<string, MapKind> s_words = new Dictionary<string, MapKind>
        {
            ["color"] = MapKind.Albedo, ["colour"] = MapKind.Albedo, ["albedo"] = MapKind.Albedo, ["basecolor"] = MapKind.Albedo,
            ["diffuse"] = MapKind.Albedo, ["diff"] = MapKind.Albedo, ["col"] = MapKind.Albedo, ["alb"] = MapKind.Albedo, ["base"] = MapKind.Albedo,
            ["normal"] = MapKind.Normal, ["nor"] = MapKind.Normal, ["nrm"] = MapKind.Normal, ["norm"] = MapKind.Normal,
            ["normalgl"] = MapKind.Normal, ["normalopengl"] = MapKind.Normal, ["normaldx"] = MapKind.NormalDX,
            ["rough"] = MapKind.Roughness, ["roughness"] = MapKind.Roughness, ["gloss"] = MapKind.Gloss, ["glossiness"] = MapKind.Gloss,
            ["metal"] = MapKind.Metallic, ["metallic"] = MapKind.Metallic, ["metalness"] = MapKind.Metallic,
            ["ao"] = MapKind.Occlusion, ["occlusion"] = MapKind.Occlusion, ["ambientocclusion"] = MapKind.Occlusion,
            ["arm"] = MapKind.Packed, ["orm"] = MapKind.Packed,
            ["displacement"] = MapKind.Height, ["disp"] = MapKind.Height, ["height"] = MapKind.Height,
            ["opacity"] = MapKind.Opacity, ["alpha"] = MapKind.Opacity,
            ["emissive"] = MapKind.Emissive, ["emission"] = MapKind.Emissive, ["emit"] = MapKind.Emissive,
        };

        static readonly Regex s_resolution = new Regex(@"^(\d+)k$", RegexOptions.IgnoreCase);
        static readonly HashSet<string> s_noise = new HashSet<string> { "jpg", "png", "jpeg", "tga", "exr", "t", "tex", "texture", "textures" };

        /// <summary>The kind of a texture file and the material key (its name without the map word and resolution).</summary>
        public static MapKind Classify(string fileName, out string key, out int resolutionK)
        {
            string stem = Path.GetFileNameWithoutExtension(fileName);
            stem = Regex.Replace(stem, "([a-z])([A-Z])", "$1_$2");
            var tokens = Regex.Split(stem.ToLowerInvariant(), "[^a-z0-9]+").Where(t => t.Length > 0).ToList();
            resolutionK = 0;
            foreach (string t in tokens)
            {
                var m = s_resolution.Match(t);
                if (m.Success) resolutionK = int.Parse(m.Groups[1].Value);
            }
            key = stem.ToLowerInvariant();
            for (int i = tokens.Count - 1; i >= 0; i--)
            {
                MapKind kind = MapKind.None;
                int used = 1;
                if (i > 0 && (tokens[i] == "gl" || tokens[i] == "ogl") && s_words.TryGetValue(tokens[i - 1], out var n1) && n1 == MapKind.Normal) { kind = MapKind.Normal; used = 2; }
                else if (i > 0 && tokens[i] == "dx" && s_words.TryGetValue(tokens[i - 1], out var n2) && n2 == MapKind.Normal) { kind = MapKind.NormalDX; used = 2; }
                else if (i > 0 && tokens[i] == "color" && tokens[i - 1] == "base") { kind = MapKind.Albedo; used = 2; }
                else if (i > 0 && tokens[i] == "occlusion" && tokens[i - 1] == "ambient") { kind = MapKind.Occlusion; used = 2; }
                else if (s_words.TryGetValue(tokens[i], out var k)) kind = k;
                if (kind == MapKind.None) continue;
                var rest = tokens.Take(i - used + 1).Concat(tokens.Skip(i + 1)).Where(t => !s_resolution.IsMatch(t) && !s_noise.Contains(t));
                key = string.Join("_", rest);
                return kind;
            }
            return MapKind.None;
        }

        /// <summary>Groups texture files into material sets. A file that is no known map is left out.</summary>
        public static List<TextureSet> Group(IEnumerable<string> files)
        {
            var sets = new Dictionary<string, TextureSet>();
            var best = new Dictionary<(string, MapKind), int>();
            foreach (string f in files.Where(IsTexture).OrderBy(f => f, StringComparer.Ordinal))
            {
                var kind = Classify(f, out string key, out int res);
                if (kind == MapKind.None) continue;
                if (!sets.TryGetValue(key, out var set)) sets[key] = set = new TextureSet { Key = key };
                // Same map twice (a 1k and a 4k): keep the higher resolution.
                if (best.TryGetValue((key, kind), out int old) && old >= res) continue;
                best[(key, kind)] = res;
                set.Maps[kind] = f;
            }
            foreach (var s in sets.Values) Prefer(s);
            return sets.Values.OrderBy(s => s.Key, StringComparer.Ordinal).ToList();
        }

        /// <summary>A set that only has a DirectX normal map keeps it (the packer flips its green channel).</summary>
        static void Prefer(TextureSet s)
        {
            if (!s.Has(MapKind.Normal) && s.Has(MapKind.NormalDX)) { /* kept as NormalDX; MaterialBuilder flips it */ }
        }

        public static bool IsTexture(string path) =>
            Extensions.Contains(Path.GetExtension(path).ToLowerInvariant());

        /// <summary>The set that fits a material name best: a set whose key is part of the name or the other way round; else the only set; else null.</summary>
        public static TextureSet Match(IReadOnlyList<TextureSet> sets, string materialName)
        {
            if (sets.Count == 0) return null;
            string m = Regex.Replace((materialName ?? "").ToLowerInvariant(), "[^a-z0-9]+", "");
            TextureSet best = null;
            int bestLen = 0;
            foreach (var s in sets)
            {
                string k = Regex.Replace(s.Key, "[^a-z0-9]+", "");
                if (k.Length == 0 || m.Length == 0) continue;
                if ((m.Contains(k) || k.Contains(m)) && Math.Min(k.Length, m.Length) > bestLen) { best = s; bestLen = Math.Min(k.Length, m.Length); }
            }
            if (best != null) return best;
            return sets.Count == 1 ? sets[0] : null;
        }
    }
}
