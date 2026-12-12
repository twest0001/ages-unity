// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Regenerates the repository's copy of the sample (scene and materials) under
    /// Assets/AgesSamples/Sky and mirrors it into the package's Samples~ folder.
    /// -executeMethod Ages.Sky.Editor.SkySampleBuilder.Build
    /// </summary>
    public static class SkySampleBuilder
    {
        const string Folder = "Assets/AgesSamples/Sky";

        public static void Build()
        {
            var controls = TypeCache.GetTypesDerivedFrom<MonoBehaviour>().FirstOrDefault(t => t.FullName == "AgesSkySample.SkySampleControls");
            if (controls == null) throw new InvalidOperationException(Folder + "/SkySampleControls.cs is not compiled");

            Directory.CreateDirectory(Folder);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var ground = SaveMaterial("SkySampleGround", new Color(0.22f, 0.2f, 0.17f), 0.05f);
            var box = SaveMaterial("SkySampleBox", new Color(0.75f, 0.74f, 0.72f), 0.2f);
            var demo = SkyDemoScene.Build(ground, box);
            demo.camera.tag = "MainCamera";
            demo.AddClouds();
            // The cloud ray march is jittered per frame; TAA (part of post-processing) averages it.
            var cameraData = demo.camera.GetUniversalAdditionalCameraData();
            cameraData.renderPostProcessing = true;
            cameraData.antialiasing = AntialiasingMode.TemporalAntiAliasing;

            var ui = demo.root.AddComponent(controls);
            var serialized = new SerializedObject(ui);
            serialized.FindProperty("sun").objectReferenceValue = demo.sun;
            serialized.FindProperty("fogVolume").objectReferenceValue = demo.fogVolume;
            serialized.ApplyModifiedPropertiesWithoutUndo();

            EditorSceneManager.SaveScene(demo.root.scene, Folder + "/SkySample.unity");
            AssetDatabase.SaveAssets();

            const string mirror = "Packages/com.twest.ages.sky/Samples~/SkySample";
            foreach (var file in Directory.GetFiles(Folder))
                File.Copy(file, Path.Combine(mirror, Path.GetFileName(file)), true);
            Debug.Log("[ages:sky] sample rebuilt");
        }

        static Material SaveMaterial(string name, Color color, float smoothness)
        {
            string path = $"{Folder}/{name}.mat";
            var m = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (m == null)
            {
                m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
                AssetDatabase.CreateAsset(m, path);
            }
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            EditorUtility.SetDirty(m);
            return m;
        }
    }
}
