// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Reads textures into <see cref="Pixels"/> and writes generated maps, and sets import settings by map kind.</summary>
    public static class TexturePixels
    {
        /// <summary>Reads an image file in the project. PNG and JPG are decoded from the file; others go through a temporary readable import.</summary>
        public static Pixels Load(string assetPath)
        {
            string full = Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);
            string ext = Path.GetExtension(assetPath).ToLowerInvariant();
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg")
            {
                var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
                try
                {
                    if (!ImageConversion.LoadImage(tex, File.ReadAllBytes(full), false)) return null;
                    return new Pixels(tex.width, tex.height, tex.GetPixels32());
                }
                finally { Object.DestroyImmediate(tex); }
            }
            var imp = AssetImporter.GetAtPath(assetPath) as TextureImporter;
            if (imp == null) return null;
            bool was = imp.isReadable;
            if (!was) { imp.isReadable = true; imp.SaveAndReimport(); }
            try
            {
                var t = AssetDatabase.LoadAssetAtPath<Texture2D>(assetPath);
                return t == null ? null : new Pixels(t.width, t.height, t.GetPixels32());
            }
            finally { if (!was) { imp.isReadable = false; imp.SaveAndReimport(); } }
        }

        /// <summary>Copies any texture (even an unreadable sub-asset) through the GPU. Returns null without a graphics device.</summary>
        public static Pixels FromTexture(Texture src)
        {
            if (src == null || SystemInfo.graphicsDeviceType == UnityEngine.Rendering.GraphicsDeviceType.Null) return null;
            var rt = RenderTexture.GetTemporary(src.width, src.height, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
            var prev = RenderTexture.active;
            try
            {
                Graphics.Blit(src, rt);
                RenderTexture.active = rt;
                var t = new Texture2D(src.width, src.height, TextureFormat.RGBA32, false, true);
                t.ReadPixels(new Rect(0, 0, src.width, src.height), 0, 0);
                var p = new Pixels(t.width, t.height, t.GetPixels32());
                Object.DestroyImmediate(t);
                return p;
            }
            finally { RenderTexture.active = prev; RenderTexture.ReleaseTemporary(rt); }
        }

        /// <summary>Writes a PNG into the project and imports it with the settings of <paramref name="kind"/>. Returns the asset path.</summary>
        public static string Save(Pixels p, string assetPath, MapKind kind)
        {
            var t = new Texture2D(p.Width, p.Height, TextureFormat.RGBA32, false, true);
            t.SetPixels32(p.Data);
            byte[] png = t.EncodeToPNG();
            Object.DestroyImmediate(t);
            string full = Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);
            Directory.CreateDirectory(Path.GetDirectoryName(full));
            File.WriteAllBytes(full, png);
            AssetDatabase.ImportAsset(assetPath, ImportAssetOptions.ForceSynchronousImport);
            Configure(assetPath, kind);
            return assetPath;
        }

        /// <summary>Colour maps are sRGB, normal maps are normal maps, everything else is linear data.</summary>
        public static void Configure(string assetPath, MapKind kind)
        {
            var imp = AssetImporter.GetAtPath(assetPath) as TextureImporter;
            if (imp == null) return;
            bool changed = false;
            bool srgb = kind == MapKind.Albedo || kind == MapKind.Emissive;
            if (kind == MapKind.Normal || kind == MapKind.NormalDX)
            {
                if (imp.textureType != TextureImporterType.NormalMap) { imp.textureType = TextureImporterType.NormalMap; changed = true; }
            }
            else
            {
                if (imp.textureType != TextureImporterType.Default) { imp.textureType = TextureImporterType.Default; changed = true; }
                if (imp.sRGBTexture != srgb) { imp.sRGBTexture = srgb; changed = true; }
                if (kind == MapKind.Albedo && imp.alphaSource == TextureImporterAlphaSource.None && imp.DoesSourceTextureHaveAlpha()) { imp.alphaSource = TextureImporterAlphaSource.FromInput; changed = true; }
            }
            if (changed) imp.SaveAndReimport();
        }
    }
}
