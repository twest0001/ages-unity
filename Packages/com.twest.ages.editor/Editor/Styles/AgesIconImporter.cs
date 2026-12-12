// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;

namespace Ages.EditorKit
{
    /// <summary>
    /// Imports every PNG under Packages/com.twest.ages*/Editor/Icons/ as an editor GUI
    /// texture (2D, no mipmaps, no compression, alpha as transparency), so the icons that
    /// [Icon] points at stay crisp in the Project, Hierarchy and Inspector on both skins.
    /// Draw new icons with scripts/gen_editor_icons.py (docs/EDITOR-UX.md section 3).
    /// </summary>
    sealed class AgesIconImporter : AssetPostprocessor
    {
        public override uint GetVersion() => 2;

        public static bool IsAgesIcon(string path) =>
            path.StartsWith("Packages/com.twest.ages") && path.Contains("/Editor/Icons/") && path.EndsWith(".png");

        void OnPreprocessTexture()
        {
            if (!IsAgesIcon(assetPath)) return;
            var t = (TextureImporter)assetImporter;
            t.textureType = TextureImporterType.GUI;
            // A path-only .meta can import as a cubemap, which [Icon] lookups fail to cast to Texture2D.
            t.textureShape = TextureImporterShape.Texture2D;
            t.mipmapEnabled = false;
            t.alphaIsTransparency = true;
            t.npotScale = TextureImporterNPOTScale.None;
            t.textureCompression = TextureImporterCompression.Uncompressed;
            t.filterMode = UnityEngine.FilterMode.Bilinear;
            t.wrapMode = UnityEngine.TextureWrapMode.Clamp;
        }
    }
}
