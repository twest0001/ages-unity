// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Water.Editor
{
    /// <summary>
    /// Ready-made water bodies, one click each (GameObject > AGES > Water): the water manager and
    /// surface are added if the scene has none, then a lake, ocean or river with its own waves and
    /// material profile assets (under the AGES generated-files folder). All of it stays editable.
    /// </summary>
    public static class WaterPresetMenus
    {
        public const string Package = "com.twest.ages.water";

        [MenuItem("GameObject/AGES/Water/Calm Lake", false, 40)]
        [AgesPreset(Package, "Water", "Calm Lake", Order = 0, Description = "A 60 m lake with small ripples, clear blue-green water and a gentle shore.")]
        public static void CalmLake() => Body<AgesLake>("Calm Lake",
            Waves("Calm Lake", count: 6, minAmplitude: 0.02f, maxAmplitude: 0.09f, minWavelength: 2.5f, maxWavelength: 14f, randomness: 0.015f),
            Profile("Calm Lake", new Color(0.005f, 0.04f, 0.05f), new Color(0.55f, 0.09f, 0.05f), 0.4f),
            body =>
            {
                body.points.Clear();
                const int count = 12;
                for (int i = 0; i < count; i++)
                {
                    float a = i / (float)count * Mathf.PI * 2f;
                    float r = 30f * (1f + 0.12f * Mathf.Sin(a * 3f + 1f));
                    body.points.Add(new WaterPoint { position = new Vector3(Mathf.Cos(a) * r, 0f, Mathf.Sin(a) * r), depth = 4f });
                }
            },
            (body, waves) => body.waves = waves);

        [MenuItem("GameObject/AGES/Water/Open Ocean", false, 41)]
        [AgesPreset(Package, "Water", "Open Ocean", Order = 1, Description = "A large ocean with long rolling swells, foam on the crests and deep blue color.")]
        public static void OpenOcean() => Body<AgesOcean>("Open Ocean",
            Waves("Open Ocean", count: 32, minAmplitude: 0.1f, maxAmplitude: 1.1f, minWavelength: 6f, maxWavelength: 140f, randomness: 0.1f),
            Profile("Open Ocean", new Color(0.008f, 0.04f, 0.085f), new Color(0.45f, 0.06f, 0.03f), 0.9f),
            body =>
            {
                const float half = 400f;
                body.points.Clear();
                foreach (var p in new[] { new Vector3(-half, 0, -half), new Vector3(-half, 0, half), new Vector3(half, 0, half), new Vector3(half, 0, -half) })
                    body.points.Add(new WaterPoint { position = p, depth = 0f });
            },
            (body, waves) => body.waves = waves);

        [MenuItem("GameObject/AGES/Water/Winding River", false, 42)]
        [AgesPreset(Package, "Water", "Winding River", Order = 2, Description = "A 120 m river that bends across the scene, flowing at 2 m/s over a shallow bed.")]
        public static void WindingRiver() => Body<AgesRiver>("Winding River", null,
            Profile("Winding River", new Color(0.02f, 0.06f, 0.05f), new Color(0.38f, 0.1f, 0.07f), 0.5f),
            body =>
            {
                body.points.Clear();
                for (int i = 0; i < 8; i++)
                    body.points.Add(new WaterPoint
                    {
                        position = new Vector3(Mathf.Sin(i * 0.9f) * 14f, 0f, (i - 3.5f) * 16f),
                        width = 9f + 3f * Mathf.Sin(i * 1.7f),
                        depth = 1.6f,
                        velocity = 2f,
                    });
            },
            null);

        static AgesWaterWavesAsset Waves(string name, int count, float minAmplitude, float maxAmplitude, float minWavelength, float maxWavelength, float randomness)
        {
            var waves = ScriptableObject.CreateInstance<AgesWaterWavesAsset>();
            waves.count = count;
            waves.minAmplitude = minAmplitude;
            waves.maxAmplitude = maxAmplitude;
            waves.minWavelength = minWavelength;
            waves.maxWavelength = maxWavelength;
            waves.randomness = randomness;
            waves.windDegrees = 35f;
            AgesPaths.Create(waves, AgesPaths.Shared("Water"), "Waves " + name);
            return waves;
        }

        static AgesWaterMaterialProfile Profile(string name, Color scattering, Color absorption, float foamHeight)
        {
            var profile = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            profile.scattering = scattering;
            profile.absorption = absorption;
            profile.foamWaveHeight = foamHeight;
            AgesPaths.Create(profile, AgesPaths.Shared("Water"), "Look " + name);
            return profile;
        }

        static void Body<T>(string name, AgesWaterWavesAsset waves, AgesWaterMaterialProfile profile, Action<T> shape,
                            Action<T, AgesWaterWavesAsset> assignWaves) where T : AgesWaterVolume
        {
            WaterMenus.EnsureSurface();
            var go = new GameObject(name);
            var view = SceneView.lastActiveSceneView;
            if (view != null) go.transform.position = new Vector3(view.pivot.x, 0f, view.pivot.z);
            AgesUndo.Created(go, "Add " + name);
            var body = Undo.AddComponent<T>(go);
            shape(body);
            body.materialProfile = profile;
            assignWaves?.Invoke(body, waves);
            body.MarkDirty();
            Selection.activeGameObject = go;
        }
    }
}
