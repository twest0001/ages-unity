// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using Ages.Terrain;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.Terrain
{
    /// <summary>
    /// Builds the sample scene: a small hilly terrain (126 m square, centred on the world origin) with grass,
    /// rock and dirt layers painted by slope, a camera that sees all of it and a sun. Brush it with the
    /// Terrain brush tool; everything is undoable.
    /// </summary>
    public static class TerrainSampleScene
    {
        const int Components = 2, Verts = 64;

        [MenuItem("Tools/AGES/Terrain/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            var asset = MakeAsset();
            float size = (asset.GridX - 1) * asset.spacing;

            var go = new GameObject("Terrain");
            go.transform.position = new Vector3(-size / 2f, 0f, -size / 2f);
            go.AddComponent<AgesTerrainComponent>().SetAsset(asset);
            go.AddComponent<AgesTerrainCollider>();

            var camera = Camera.main;
            if (camera != null)
                camera.transform.SetPositionAndRotation(new Vector3(0f, 38f, -88f), Quaternion.Euler(23f, 0f, 0f));
            var sun = Object.FindFirstObjectByType<Light>();
            if (sun != null) sun.transform.rotation = Quaternion.Euler(38f, -40f, 0f);

            string folder = AgesPaths.Ensure(AgesPaths.Shared("Terrain"));
            EditorSceneManager.SaveScene(scene, AgesPaths.Unique(folder, "TerrainSample", "unity"));
            Selection.activeGameObject = go;
            Debug.Log("[ages] Terrain sample scene created. Press Play, or choose the Terrain brush tool and paint it.");
        }

        static float Height(float x, float z)
        {
            float broad = Mathf.PerlinNoise(x * 0.018f + 5f, z * 0.018f + 9f) - 0.5f;
            float fine = Mathf.PerlinNoise(x * 0.09f, z * 0.09f) - 0.5f;
            return broad * 26f + fine * 2.2f;
        }

        static AgesTerrainAsset MakeAsset()
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            asset.name = "TerrainSample";
            asset.componentsX = asset.componentsY = Components;
            asset.subsectionVerts = Verts;
            var grass = Layer("Grass", new Color(0.2f, 0.33f, 0.08f), new Color(0.36f, 0.5f, 0.14f));
            var rock = Layer("Rock", new Color(0.27f, 0.26f, 0.25f), new Color(0.55f, 0.52f, 0.48f));
            var dirt = Layer("Dirt", new Color(0.3f, 0.2f, 0.11f), new Color(0.5f, 0.37f, 0.21f));
            asset.layers = new[] { grass, rock, dirt };

            int nx = asset.GridX, ny = asset.GridY, n = nx * ny;
            float half = (nx - 1) * asset.spacing / 2f;
            var heights = new ushort[n];
            var weights = new byte[n * 3];
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                {
                    float wx = x * asset.spacing - half, wz = y * asset.spacing - half;
                    float h = Height(wx, wz);
                    int i = y * nx + x;
                    heights[i] = (ushort)Mathf.Clamp(AgesTerrainH.AGES_TERRAIN_HEIGHT_MID + h / asset.heightStep, 0f, 65535f);
                    float slope = new Vector2(Height(wx + 1f, wz) - h, Height(wx, wz + 1f) - h).magnitude;
                    float rockWeight = Mathf.SmoothStep(0f, 1f, (slope - 0.35f) / 0.25f);
                    float dirtWeight = (1f - rockWeight) * (1f - Mathf.SmoothStep(0f, 1f, (Mathf.Abs(wx - 10f * Mathf.Sin(wz * 0.05f)) - 3f) / 3f));
                    int r = Mathf.RoundToInt(rockWeight * 255f), d = Mathf.RoundToInt(dirtWeight * 255f);
                    weights[i] = (byte)Mathf.Max(0, 255 - r - d);
                    weights[n + i] = (byte)r;
                    weights[2 * n + i] = (byte)d;
                }
            asset.SetData(heights, weights);

            // The asset is saved first, then its layers and textures are stored inside it.
            string folder = AgesPaths.Ensure(AgesPaths.Shared("Terrain"));
            _ = asset.Id;
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath(folder + "/TerrainSample.asset"));
            foreach (var layer in asset.layers)
            {
                AssetDatabase.AddObjectToAsset(layer.albedo, asset);
                AssetDatabase.AddObjectToAsset(layer, asset);
            }
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssets();
            return asset;
        }

        static AgesTerrainLayer Layer(string name, Color dark, Color light)
        {
            const int size = 128;
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, true) { name = name + " Albedo", wrapMode = TextureWrapMode.Repeat };
            var pixels = new Color[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                {
                    // Sampled on a torus so the texture repeats without a seam.
                    float a = x / (float)size * Mathf.PI * 2f, b = y / (float)size * Mathf.PI * 2f;
                    float n = Mathf.PerlinNoise(Mathf.Cos(a) * 2f + 10f, Mathf.Sin(a) * 2f + Mathf.Cos(b) * 2f + 10f) * 0.6f
                              + Mathf.PerlinNoise(Mathf.Cos(a) * 6f + 30f, Mathf.Sin(b) * 6f + Mathf.Sin(a) * 6f + 30f) * 0.4f;
                    pixels[y * size + x] = Color.Lerp(dark, light, (n - 0.5f) * 2.2f + 0.5f);
                }
            texture.SetPixels(pixels);
            texture.Apply(true);
            var layer = ScriptableObject.CreateInstance<AgesTerrainLayer>();
            layer.name = name;
            layer.albedo = texture;
            layer.tiling = 8f;
            layer.smoothness = 0.05f;
            return layer;
        }
    }
}
