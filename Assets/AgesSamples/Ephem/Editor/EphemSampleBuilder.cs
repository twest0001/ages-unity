// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.Ephem;
using Ages.Sky.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;
using SkyLight = Ages.Sky.Components.AgesSkyLight;

namespace AgesEphemSample
{
    /// <summary>
    /// Builds the day cycle sample: the AGES sky demo scene with the ephemeris
    /// driving its sun and a moon.
    /// -executeMethod AgesEphemSample.EphemSampleBuilder.Build
    /// </summary>
    public static class EphemSampleBuilder
    {
        const string Folder = "Assets/AgesSamples/Ephem";

        [MenuItem("Tools/AGES/Ephem/Build Sample Scene")]
        public static void Build()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var ground = Material("EphemSampleGround", new Color(0.22f, 0.2f, 0.17f));
            var box = Material("EphemSampleBox", new Color(0.75f, 0.74f, 0.72f));
            var demo = SkyDemoScene.Build(ground, box);
            demo.camera.tag = "MainCamera";
            demo.AddClouds();
            var cameraData = demo.camera.GetUniversalAdditionalCameraData();
            cameraData.renderPostProcessing = true;
            cameraData.antialiasing = AntialiasingMode.TemporalAntiAliasing;

            string profilePath = Folder + "/EphemSampleDay.asset";
            var profile = AssetDatabase.LoadAssetAtPath<AgesDayProfile>(profilePath);
            if (profile == null)
            {
                profile = ScriptableObject.CreateInstance<AgesDayProfile>();
                profile.latitudeDeg = 45;
                profile.realSecondsPerDay = 240;
                profile.startHour = 6;
                AssetDatabase.CreateAsset(profile, profilePath);
            }

            var moonObject = new GameObject("Moon");
            moonObject.transform.SetParent(demo.root.transform, false);
            var moon = moonObject.AddComponent<Light>();
            moon.type = LightType.Directional;
            var moonSky = moonObject.AddComponent<SkyLight>();
            moonSky.index = 1;

            var cycle = new GameObject("Day Cycle");
            cycle.transform.SetParent(demo.root.transform, false);
            // Components that subscribe to the world are added while it is inactive.
            cycle.SetActive(false);
            var world = cycle.AddComponent<AgesEphemWorld>();
            world.profile = profile;
            world.sunLight = demo.sun;
            world.moonLight = moon;
            world.driveSunIntensity = false; // the sky light sets it
            world.driveMoonIntensity = false;
            var bridge = cycle.AddComponent<EphemSkyBridge>();
            bridge.world = world;
            bridge.moonSkyLight = moonSky;
            cycle.AddComponent<EphemSampleControls>().world = world;
            cycle.SetActive(true);

            EditorSceneManager.SaveScene(demo.root.scene, Folder + "/EphemSample.unity");
            AssetDatabase.SaveAssets();
            Debug.Log("[ages:ephem] sample built");
        }

        static Material Material(string name, Color color)
        {
            Directory.CreateDirectory(Folder);
            string path = $"{Folder}/{name}.mat";
            var m = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (m != null) return m;
            m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            AssetDatabase.CreateAsset(m, path);
            m.SetColor("_BaseColor", color);
            EditorUtility.SetDirty(m);
            return m;
        }
    }
}
