// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Volumetrics.Editor
{
    /// <summary>
    /// Ready-made volumetric media, one click each (GameObject > AGES > Volumetrics): a sparse volume
    /// whose density is cooked here from noise, saved as an asset under the AGES generated-files folder.
    /// </summary>
    public static class VolumePresetMenus
    {
        public const string Package = "com.twest.ages.volume";

        [MenuItem("GameObject/AGES/Volumetrics/Smoke Puff", false, 40)]
        [AgesPreset(Package, "Volumetrics", "Smoke Puff", Order = 0, Description = "A 3 m ball of gray smoke, still.")]
        public static void SmokePuff() => Add("Smoke Puff", 64, 0.05f, 4f, new Color(0.62f, 0.62f, 0.64f), 0.25f, (x, y, z) => Ball(x, y, z, 0.8f, 0.25f, 3f, 0f));

        [MenuItem("GameObject/AGES/Volumetrics/Smoke Column", false, 41)]
        [AgesPreset(Package, "Volumetrics", "Smoke Column", Order = 1, Description = "A tall, narrow column of dark smoke that widens as it rises.")]
        public static void SmokeColumn() => Add("Smoke Column", 80, 0.08f, 3f, new Color(0.35f, 0.34f, 0.34f), 0.3f, Column);

        [MenuItem("GameObject/AGES/Volumetrics/Haze Bank", false, 42)]
        [AgesPreset(Package, "Volumetrics", "Haze Bank", Order = 2, Description = "A wide, thin bank of pale haze about 20 m across.")]
        public static void HazeBank() => Add("Haze Bank", 64, 0.32f, 0.6f, new Color(0.88f, 0.9f, 0.94f), 0.35f, (x, y, z) => Ball(x, y * 1.8f, z, 0.95f, 0.35f, 2f, 0.5f));

        /// <summary>A noisy ball, -1 to 1 on each axis.</summary>
        static float Ball(float x, float y, float z, float radius, float noiseWeight, float noiseScale, float seed)
        {
            float n = Mathf.PerlinNoise(x * noiseScale + 7f + seed, y * noiseScale - 3f) * Mathf.PerlinNoise(z * noiseScale + 3f, y * noiseScale + 11f + seed);
            float d = new Vector3(x, y, z).magnitude;
            return Mathf.Clamp01((radius - d + (n - 0.25f) * noiseWeight * 2f) * 3f);
        }

        static float Column(float x, float y, float z)
        {
            float t = (y + 1f) * 0.5f;                 // 0 at the bottom, 1 at the top
            float radius = Mathf.Lerp(0.16f, 0.55f, t);
            float n = Mathf.PerlinNoise(x * 2.4f + 5f, y * 2f + 1f) * Mathf.PerlinNoise(z * 2.4f + 9f, y * 2f - 4f);
            float d = new Vector2(x, z).magnitude;
            return Mathf.Clamp01((radius - d + (n - 0.25f) * 0.5f) * 3.5f) * Mathf.Clamp01((1.05f - t) * 5f);
        }

        static void Add(string name, int n, float voxelSize, float density, Color albedo, float phase, Func<float, float, float, float> field)
        {
            var data = new float[n * n * n];
            for (int z = 0, i = 0; z < n; z++)
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++, i++)
                        data[i] = field((x + 0.5f) / n * 2f - 1f, (y + 0.5f) / n * 2f - 1f, (z + 0.5f) / n * 2f - 1f);
            var cooked = VolumeSystem.CookDensity(new Vector3Int(n, n, n), voxelSize, new[] { data });

            var asset = ScriptableObject.CreateInstance<AgesSparseVolumeAsset>();
            asset.SetCooked(cooked);
            AgesPaths.Create(asset, AgesPaths.Shared("Volumetrics"), name);

            var go = new GameObject(name);
            var view = SceneView.lastActiveSceneView;
            go.transform.position = (view != null ? view.pivot : Vector3.zero) + Vector3.up * n * voxelSize * 0.5f;
            Undo.RegisterCreatedObjectUndo(go, "Add " + name);
            var volume = Undo.AddComponent<AgesSparseVolume>(go);
            volume.asset = asset;
            volume.densityScale = density;
            volume.albedo = albedo;
            volume.phaseG = phase;
            Selection.activeGameObject = go;
        }
    }
}
