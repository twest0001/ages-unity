// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.EditorKit;
using Ages.Sky;
using Ages.Sky.Components;
using Ages.Water;
using Ages.Wind;
using UnityEditor;
using UnityEngine;

namespace Ages.Storm.Editor
{
    /// <summary>Shared editor helpers: where the storm's files go and how a storm is added to a scene.</summary>
    public static class StormEditorKit
    {
        public const string Package = "com.twest.ages.storm";
        public const string System = "Storm Director";
        public const string Docs = "Packages/com.twest.ages.storm/Documentation~/index.md";

        public static StormDirector FindDirector() => StormDirector.Active != null ? StormDirector.Active : Object.FindAnyObjectByType<StormDirector>();

        /// <summary>Saves a new timeline of a storm type under Assets/AGES/Storm Director/.</summary>
        public static StormTimeline CreateTimelineAsset(StormType type)
        {
            var t = StormPresets.Create(type);
            string folder = AgesPaths.Shared(System);
            string path = AgesPaths.Create(t, folder, ObjectNames.NicifyVariableName(type.ToString()));
            return AssetDatabase.LoadAssetAtPath<StormTimeline>(path);
        }

        /// <summary>The rain material (URP unlit particles with a soft drop texture), saved once under the shared folder.</summary>
        public static Material EnsureDropMaterial()
        {
            string folder = AgesPaths.Ensure(AgesPaths.Shared(System));
            string matPath = folder + "/Storm Precipitation.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            if (mat != null) return mat;
            string texPath = folder + "/Storm Drop.png";
            if (!File.Exists(texPath))
            {
                const int n = 32;
                var t = new Texture2D(n, n, TextureFormat.RGBA32, false, false);
                var px = new Color32[n * n];
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++)
                    {
                        float dx = (x + 0.5f) / n * 2f - 1f, dy = (y + 0.5f) / n * 2f - 1f;
                        float a = Mathf.Clamp01(1f - (dx * dx + dy * dy));
                        px[y * n + x] = new Color32(255, 255, 255, (byte)(a * a * 255f));
                    }
                t.SetPixels32(px);
                File.WriteAllBytes(texPath, t.EncodeToPNG());
                Object.DestroyImmediate(t);
                AssetDatabase.ImportAsset(texPath);
                var imp = (TextureImporter)AssetImporter.GetAtPath(texPath);
                imp.alphaIsTransparency = true; imp.mipmapEnabled = false; imp.wrapMode = TextureWrapMode.Clamp;
                imp.SaveAndReimport();
            }
            var src = StormPrecipitationDriver.CreateMaterial();
            src.hideFlags = HideFlags.None;
            var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(texPath);
            if (src.HasProperty("_BaseMap")) src.SetTexture("_BaseMap", tex);
            if (src.HasProperty("_MainTex")) src.SetTexture("_MainTex", tex);
            AssetDatabase.CreateAsset(src, matPath);
            return AssetDatabase.LoadAssetAtPath<Material>(matPath);
        }

        /// <summary>Adds a driver to the director's object if there is none of that kind in the scene yet.</summary>
        public static T EnsureDriver<T>(StormDirector director) where T : StormDriver
        {
            var existing = Object.FindAnyObjectByType<T>();
            if (existing != null) return existing;
            var d = Undo.AddComponent<T>(director.gameObject);
            if (d is StormPrecipitationDriver p) p.material = EnsureDropMaterial();
            if (d is StormWaterDriver w) w.waterBodies = Object.FindObjectsByType<AgesWaterVolume>(FindObjectsSortMode.None);
            return d;
        }

        /// <summary>Adds the drivers whose target systems exist in the scene (rain and lightning always).</summary>
        public static void EnsureDrivers(StormDirector director)
        {
            if (SkyRegistry<AgesVolumetricClouds>.First != null || Object.FindAnyObjectByType<AgesVolumetricClouds>() != null) EnsureDriver<StormSkyDriver>(director);
            if (WindWorld.Main != null || Object.FindAnyObjectByType<WindWorld>() != null) EnsureDriver<StormWindDriver>(director);
            EnsureDriver<StormPrecipitationDriver>(director);
            EnsureDriver<StormLightningDriver>(director);
            if (Object.FindAnyObjectByType<AgesWaterVolume>() != null) EnsureDriver<StormWaterDriver>(director);
        }

        /// <summary>One Undo step: a storm director with a saved timeline of the type and the drivers that fit the scene.</summary>
        public static StormDirector AddStorm(StormType type)
        {
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Add " + ObjectNames.NicifyVariableName(type.ToString()));
            var d = FindDirector();
            if (d == null)
            {
                var go = new GameObject("Storm Director");
                Undo.RegisterCreatedObjectUndo(go, "Add Storm Director");
                d = Undo.AddComponent<StormDirector>(go);
            }
            Undo.RecordObject(d, "Add storm");
            d.timeline = CreateTimelineAsset(type);
            d.playOnStart = true;
            EnsureDrivers(d);
            Selection.activeGameObject = d.gameObject;
            Undo.CollapseUndoOperations(group);
            return d;
        }
    }
}
