// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Geometry.Samples
{
    /// <summary>Generates the geometry demo scenes. Everything in them is made from primitives and noise.</summary>
    public static class GeometrySceneBuilder
    {
        public const string Folder = "Assets/AgesSamples/Geometry";
        public static readonly string[] Names = { "Slice", "Boolean", "Lod", "Voxel", "Uv" };

        public static string ScenePath(string name) => $"{Folder}/{name}Demo.unity";

        static Material Material(string name, string shaderName, Color color, float smoothness = 0.35f)
        {
            string path = $"{Folder}/Materials/{name}.mat";
            var existing = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (existing != null) return existing;
            if (!AssetDatabase.IsValidFolder(Folder + "/Materials")) AssetDatabase.CreateFolder(Folder, "Materials");
            var material = new Material(Shader.Find(shaderName));
            material.SetColor("_BaseColor", color);
            if (material.HasProperty("_Smoothness")) material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        static Material Lit(string name, Color color) => Material(name, "Universal Render Pipeline/Lit", color);
        static Material Unlit(string name, Color color) => Material(name, "Universal Render Pipeline/Unlit", color);

        [MenuItem("Tools/AGES/Samples/Create Geometry Scenes")]
        public static void CreateAll()
        {
            Create<SliceDemo>("Slice", new Vector3(0, 3.0f, -6.6f), new Vector3(0, 1.45f, 0), 40, demo =>
            {
                var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
                ground.name = "Ground";
                ground.transform.localScale = new Vector3(3, 1, 3);
                ground.GetComponent<MeshRenderer>().sharedMaterial = Lit("Ground", new Color(0.22f, 0.24f, 0.28f));
                demo.overlayMaterial = Unlit("Blade", new Color(0.55f, 0.92f, 1f));
            });
            Create<BooleanDemo>("Boolean", new Vector3(0, 1.4f, -6.7f), new Vector3(0, -0.15f, 0), 36);
            Create<LodDemo>("Lod", new Vector3(0, 1.8f, -12.3f), new Vector3(0, -0.05f, 0), 30);
            Create<VoxelDemo>("Voxel", new Vector3(0, 1.7f, -6.4f), new Vector3(0, -0.15f, 0), 36);
            Create<UvDemo>("Uv", new Vector3(0, 0.4f, -8f), new Vector3(0, -0.35f, 0), 36,
                           demo => demo.overlayMaterial = Unlit("UvLines", new Color(0.65f, 0.85f, 1f)));
            AssetDatabase.SaveAssets();
        }

        static void Create<T>(string name, Vector3 eye, Vector3 target, float fieldOfView, System.Action<T> setup = null)
            where T : GeometryDemo
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.transform.SetPositionAndRotation(eye, Quaternion.LookRotation(target - eye));
            camera.fieldOfView = fieldOfView;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.075f, 0.085f, 0.11f);
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            sun.intensity = 1.35f;
            sun.color = new Color(1f, 0.96f, 0.9f);
            sun.transform.rotation = Quaternion.Euler(48, -32, 0);

            var fill = new GameObject("Fill").AddComponent<Light>();
            fill.type = LightType.Directional;
            fill.intensity = 0.35f;
            fill.color = new Color(0.65f, 0.75f, 1f);
            fill.transform.rotation = Quaternion.Euler(15, 120, 0);

            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.30f, 0.33f, 0.40f);
            RenderSettings.skybox = null;

            var demo = new GameObject(name + " Demo").AddComponent<T>();
            demo.materials = new[]
            {
                Lit("Warm", new Color(0.85f, 0.62f, 0.38f)),
                Lit("Blue", new Color(0.38f, 0.60f, 0.88f)),
                Lit("Green", new Color(0.46f, 0.74f, 0.50f)),
            };
            demo.capMaterial = Lit("Cut", new Color(0.93f, 0.30f, 0.24f));
            demo.wireMaterial = Unlit("Wire", new Color(0.04f, 0.04f, 0.06f));
            setup?.Invoke(demo);

            EditorSceneManager.SaveScene(scene, ScenePath(name));
            Debug.Log("[ages] wrote " + ScenePath(name));
        }
    }
}
