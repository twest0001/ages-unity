// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.Sky.Editor.NoiseGen
{
    /// <summary>
    /// Writes the cloud textures into the package.
    /// Batch mode: -executeMethod Ages.Sky.Editor.NoiseGen.AgesSkyCloudNoiseAssets.Generate
    /// </summary>
    public static class AgesSkyCloudNoiseAssets
    {
        public const string Folder = "Packages/com.twest.ages.sky/Textures";
        public const string ShapePath = Folder + "/AgesSkyCloudShapeNoise.asset";
        public const string DetailPath = Folder + "/AgesSkyCloudDetailNoise.asset";
        public const string CoveragePath = Folder + "/AgesSkyCloudCoverageMap.asset";
        public const string BlueNoisePath = Folder + "/AgesSkyBlueNoise.asset";

        /// <summary>The seed of the committed textures (ages_sky_cloud_model.seed defaults to it).</summary>
        public const uint DefaultSeed = 0;

        [MenuItem("Tools/AGES/Sky/Generate cloud textures")]
        public static void Generate()
        {
            Directory.CreateDirectory(Folder);
            Volume(ShapePath, AgesSkyCloudNoise.ShapeSize, AgesSkyCloudNoise.Shape(DefaultSeed));
            Volume(DetailPath, AgesSkyCloudNoise.DetailSize, AgesSkyCloudNoise.Detail(DefaultSeed));
            Plane(CoveragePath, AgesSkyCloudNoise.CoverageSize, AgesSkyCloudNoise.Coverage(DefaultSeed), FilterMode.Bilinear);
            Plane(BlueNoisePath, AgesSkyCloudNoise.BlueNoiseSize, AgesSkyCloudNoise.BlueNoise(DefaultSeed), FilterMode.Point);
            AssetDatabase.SaveAssets();
            Debug.Log("AGES sky: cloud textures written to " + Folder);
        }

        static void Volume(string path, int size, byte[] texels)
        {
            var texture = new Texture3D(size, size, size, TextureFormat.R8, false)
            {
                name = Path.GetFileNameWithoutExtension(path),
                wrapMode = TextureWrapMode.Repeat,
                filterMode = FilterMode.Bilinear
            };
            texture.SetPixelData(texels, 0);
            texture.Apply(false);
            Save(path, texture);
        }

        static void Plane(string path, int size, byte[] texels, FilterMode filter)
        {
            var texture = new Texture2D(size, size, TextureFormat.R8, false, true)
            {
                name = Path.GetFileNameWithoutExtension(path),
                wrapMode = TextureWrapMode.Repeat,
                filterMode = filter
            };
            texture.SetPixelData(texels, 0);
            texture.Apply(false);
            Save(path, texture);
        }

        // Overwrites in place so the asset keeps its GUID.
        static void Save(string path, Texture texture)
        {
            var existing = AssetDatabase.LoadAssetAtPath<Texture>(path);
            if (existing == null)
            {
                AssetDatabase.CreateAsset(texture, path);
                return;
            }
            EditorUtility.CopySerialized(texture, existing);
            EditorUtility.SetDirty(existing);
            Object.DestroyImmediate(texture);
        }
    }
}
