// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Terrain.Editor
{
    static class TerrainMenus
    {
        [MenuItem("GameObject/AGES/Terrain/Terrain", false, 10)]
        static void CreateTerrain(MenuCommand command)
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            asset.SetData(Flat(asset));
            Save(asset, Ages.EditorKit.AgesPaths.Shared("Terrain") + "/AgesTerrain.asset");
            var go = Place(asset, command.context as GameObject);
            // Centred on its parent (or the world origin), so the default scene camera sees it, not just a corner.
            go.transform.localPosition = new Vector3(-(asset.GridX - 1) * asset.spacing / 2f, 0f, -(asset.GridY - 1) * asset.spacing / 2f);
        }

        [MenuItem("Tools/AGES/Terrain/Import Unity Terrain", false, 20)]
        static void Import()
        {
            var source = Selection.activeGameObject != null ? Selection.activeGameObject.GetComponent<UnityEngine.Terrain>() : null;
            if (source == null) return;
            var asset = Convert(source.terrainData);
            Save(asset, $"{Ages.EditorKit.AgesPaths.Shared("Terrain")}/{source.terrainData.name} (AGES).asset");
            Place(asset, null).transform.position = source.transform.position;
        }

        [MenuItem("Tools/AGES/Terrain/Import Unity Terrain", true)]
        static bool CanImport() =>
            Selection.activeGameObject != null && Selection.activeGameObject.GetComponent<UnityEngine.Terrain>() != null;

        static void Save(AgesTerrainAsset asset, string path)
        {
            _ = asset.Id; // assigned before the first save
            Ages.EditorKit.AgesPaths.Ensure(System.IO.Path.GetDirectoryName(path).Replace('\\', '/'));
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath(path));
            AssetDatabase.SaveAssets();
        }

        /// <summary>A flat terrain asset saved in the shared Terrain folder.</summary>
        internal static AgesTerrainAsset CreateFlatAsset()
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            asset.SetData(Flat(asset));
            Save(asset, Ages.EditorKit.AgesPaths.Shared("Terrain") + "/AgesTerrain.asset");
            return asset;
        }

        static GameObject Place(AgesTerrainAsset asset, GameObject parent)
        {
            var go = new GameObject("Terrain");
            GameObjectUtility.SetParentAndAlign(go, parent);
            go.AddComponent<AgesTerrainComponent>().SetAsset(asset);
            go.AddComponent<AgesTerrainCollider>();
            Undo.RegisterCreatedObjectUndo(go, "Create terrain");
            Selection.activeGameObject = go;
            return go;
        }

        internal static ushort[] Flat(AgesTerrainAsset asset)
        {
            var heights = new ushort[asset.GridX * asset.GridY];
            Array.Fill(heights, (ushort)AgesTerrainH.AGES_TERRAIN_HEIGHT_MID);
            return heights;
        }

        // Resamples a Unity TerrainData into components of 63 quads. Layer textures
        // become layer assets stored inside the new asset when it is saved.
        static AgesTerrainAsset Convert(TerrainData data)
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            var size = data.size;
            int quads = asset.QuadsPerComponent;
            asset.componentsX = Mathf.Clamp(Mathf.RoundToInt((data.heightmapResolution - 1) / (float)quads), 1, 64);
            asset.spacing = size.x / (asset.componentsX * quads);
            asset.componentsY = Mathf.Clamp(Mathf.RoundToInt(size.z / (asset.spacing * quads)), 1, 64);
            asset.heightStep = Mathf.Max(1f / 128f, size.y / 32000f);

            int count = Mathf.Min(data.alphamapLayers, (int)AgesTerrainH.AGES_TERRAIN_MAX_LAYERS);
            asset.layers = new AgesTerrainLayer[count];
            for (int i = 0; i < count; i++)
            {
                var source = data.terrainLayers[i];
                var layer = ScriptableObject.CreateInstance<AgesTerrainLayer>();
                if (source != null)
                {
                    layer.name = source.name;
                    layer.albedo = source.diffuseTexture;
                    layer.normal = source.normalMapTexture;
                    layer.tiling = source.tileSize.x;
                }
                asset.layers[i] = layer;
            }

            int gx = asset.GridX, gy = asset.GridY;
            var heights = new ushort[gx * gy];
            var weights = count > 0 ? new byte[gx * gy * count] : null;
            var visibility = new byte[gx * gy];
            var maps = count > 0 ? data.GetAlphamaps(0, 0, data.alphamapWidth, data.alphamapHeight) : null;
            var holes = data.GetHoles(0, 0, data.holesResolution, data.holesResolution); // true = solid
            for (int y = 0; y < gy; y++)
                for (int x = 0; x < gx; x++)
                {
                    float u = Mathf.Min(1f, x * asset.spacing / size.x), v = Mathf.Min(1f, y * asset.spacing / size.z);
                    int s = y * gx + x;
                    float value = data.GetInterpolatedHeight(u, v) / asset.heightStep + AgesTerrainH.AGES_TERRAIN_HEIGHT_MID;
                    heights[s] = (ushort)Mathf.Clamp(Mathf.RoundToInt(value), 0, 65535);
                    int hx = Mathf.Min(data.holesResolution - 1, (int)(u * data.holesResolution));
                    int hy = Mathf.Min(data.holesResolution - 1, (int)(v * data.holesResolution));
                    visibility[s] = holes[hy, hx] ? (byte)0 : (byte)255;
                    if (count == 0) continue;
                    int ax = Mathf.RoundToInt(u * (data.alphamapWidth - 1)), ay = Mathf.RoundToInt(v * (data.alphamapHeight - 1));
                    for (int l = 0; l < count; l++)
                        weights[l * gx * gy + s] = (byte)Mathf.RoundToInt(Mathf.Clamp01(maps[ay, ax, l]) * 255f);
                }
            asset.SetData(heights, weights, visibility);
            EditorApplication.delayCall += () => StoreLayers(asset);
            return asset;
        }

        static void StoreLayers(AgesTerrainAsset asset)
        {
            if (asset == null || !AssetDatabase.Contains(asset)) return;
            foreach (var layer in asset.layers)
                if (layer != null && !AssetDatabase.Contains(layer)) AssetDatabase.AddObjectToAsset(layer, asset);
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssets();
        }
    }
}
