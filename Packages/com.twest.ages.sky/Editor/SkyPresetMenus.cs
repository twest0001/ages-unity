// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;

namespace Ages.Sky.Editor
{
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>
    /// Ready-made skies and fog, one click each (GameObject > AGES > Sky): the sky with its
    /// sun, atmosphere, fog and clouds is created if the scene has none, then set to the look.
    /// One Undo step; everything stays editable on the components.
    /// </summary>
    public static class SkyPresetMenus
    {
        public const string Package = "com.twest.ages.sky";

        [MenuItem("GameObject/AGES/Sky/Clear Day", false, 40)]
        [AgesPreset(Package, "Sky", "Clear Day", Order = 0, Description = "High sun, a deep blue sky and a few small clouds.")]
        public static void ClearDay() => Look("Clear Day", SkyPresetKind.EarthClear, 52f, 150f, 0.22f, 0f, 1f, (a, f, c) => { });

        [MenuItem("GameObject/AGES/Sky/Sunset", false, 41)]
        [AgesPreset(Package, "Sky", "Sunset", Order = 1, Description = "The sun on the horizon, a hazy warm sky and broken clouds.")]
        public static void Sunset() => Look("Sunset", SkyPresetKind.EarthHazy, 3.5f, 255f, 0.45f, 0.4f, 1f, (a, f, c) => { });

        [MenuItem("GameObject/AGES/Sky/Overcast", false, 42)]
        [AgesPreset(Package, "Sky", "Overcast", Order = 2, Description = "A gray, even sky under thick cloud, with soft light.")]
        public static void Overcast() => Look("Overcast", SkyPresetKind.EarthHazy, 38f, 120f, 0.95f, 0.5f, 0.35f, (a, f, c) =>
        {
            c.model.densityPerM *= 1.6f;
            f.densityPerM *= 1.3f;
        });

        [MenuItem("GameObject/AGES/Sky/Night", false, 43)]
        [AgesPreset(Package, "Sky", "Night", Order = 3, Description = "The sun well below the horizon: a dark blue sky, exposure raised to match.")]
        public static void Night() => Look("Night", SkyPresetKind.EarthClear, -28f, 150f, 0.12f, 4f, 1f, (a, f, c) => { });

        [MenuItem("GameObject/AGES/Sky/Morning Mist", false, 50)]
        [AgesPreset(Package, "Sky", "Morning Mist", Order = 0, Description = "A low sun and thin volumetric mist near the ground.")]
        public static void MorningMist() => Look("Morning Mist", SkyPresetKind.FoggyValley, 9f, 110f, 0.3f, 0.2f, 1f, (a, f, c) =>
        {
            f.densityPerM *= 0.5f;
            f.volumetricDistanceM = 400f;
        });

        [MenuItem("GameObject/AGES/Sky/Dense Fog", false, 51)]
        [AgesPreset(Package, "Sky", "Dense Fog", Order = 1, Description = "Thick fog that hides the distance, under a dim sun.")]
        public static void DenseFog() => Look("Dense Fog", SkyPresetKind.FoggyValley, 25f, 120f, 0.8f, 0.6f, 0.3f, (a, f, c) =>
        {
            f.densityPerM *= 1.2f; // 0.012 per metre: thick, yet a courtyard stays readable
            f.heightFalloffPerM *= 0.4f;
            f.volumetricExtinctionScale = 2.5f;
        });

        [MenuItem("GameObject/AGES/Sky/Fog Bank", false, 52)]
        [AgesPreset(Package, "Sky", "Fog Bank", Order = 2, Description = "A local fog volume you can move and scale; the sky stays as it is.")]
        public static void FogBank()
        {
            var go = new GameObject("Fog Bank");
            var view = SceneView.lastActiveSceneView;
            go.transform.position = view != null ? view.pivot : Vector3.zero;
            go.transform.localScale = new Vector3(3f, 0.6f, 3f);
            Undo.RegisterCreatedObjectUndo(go, "Add Fog Bank");
            var fog = Undo.AddComponent<AgesLocalFogVolume>(go);
            fog.EnsureDefaults();
            fog.settings.radialDensity *= 3f;
            fog.settings.albedo = new Color(0.86f, 0.9f, 0.95f);
            fog.MarkInitialised();
            Selection.activeGameObject = go;
        }

        /// <summary>Creates the sky if needed, then sets the sun, the three blocks and the exposure.</summary>
        static void Look(string name, SkyPresetKind basis, float sunElevation, float sunAzimuth, float cloudCoverage,
                         float exposureCompensation, float sunStrength, Action<SkyAtmosphereSettings, SkyHeightFogSettings, SkyCloudSettings> tweak)
        {
            SkySetup.CreateDefaultSky();
            var env = AgesSkyEnvironment.Active;
            if (env == null) throw new InvalidOperationException("The sky could not be created.");
            var atmosphere = UnityEngine.Object.FindFirstObjectByType<AgesSkyAtmosphere>();
            var fog = UnityEngine.Object.FindFirstObjectByType<AgesHeightFog>();
            var clouds = UnityEngine.Object.FindFirstObjectByType<AgesVolumetricClouds>();
            if (clouds == null) clouds = Undo.AddComponent<AgesVolumetricClouds>(env.gameObject);
            var sun = UnityEngine.Object.FindObjectsByType<AgesSkyLight>(FindObjectsSortMode.None).FirstOrDefault(l => l.index == 0);

            var preset = ScriptableObject.CreateInstance<AgesSkyPreset>();
            try
            {
                preset.basedOn = basis;
                if (!preset.FillFromBuiltIn()) throw new InvalidOperationException("The sky library is not loaded, so the look could not be set.");
                preset.clouds.model.coverage = cloudCoverage;
                tweak(preset.atmosphere, preset.fog, preset.clouds);
                preset.MarkFilled();
                Undo.RecordObject(atmosphere, "Add " + name);
                Undo.RecordObject(fog, "Add " + name);
                Undo.RecordObject(clouds, "Add " + name);
                preset.ApplyTo(atmosphere, fog, clouds);
            }
            finally { UnityEngine.Object.DestroyImmediate(preset); }

            Undo.RecordObject(env, "Add " + name);
            env.exposureCompensation = exposureCompensation;
            if (sun != null)
            {
                Undo.RecordObject(sun.transform, "Add " + name);
                sun.transform.rotation = Quaternion.Euler(sunElevation, sunAzimuth, 0f);
                Undo.RecordObject(sun, "Add " + name);
                sun.EnsureDefaults();
                sun.settings.illuminanceLux *= sunStrength;
                sun.MarkInitialised();
            }
            EditorUtility.SetDirty(env);
            Selection.activeObject = env.gameObject;
        }
    }
}
