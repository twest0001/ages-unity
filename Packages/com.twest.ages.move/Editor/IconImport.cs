// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;

namespace Ages.Move.EditorTools
{
    /// <summary>The package's icons are GUI textures: no mipmaps, no compression.</summary>
    sealed class IconImport : AssetPostprocessor
    {
        void OnPreprocessTexture()
        {
            if (!assetPath.StartsWith("Packages/com.twest.ages.move/Editor/Icons/")) return;
            var importer = (TextureImporter)assetImporter;
            importer.textureType = TextureImporterType.GUI;
            importer.textureCompression = TextureImporterCompression.Uncompressed;
            importer.mipmapEnabled = false;
        }
    }
}
