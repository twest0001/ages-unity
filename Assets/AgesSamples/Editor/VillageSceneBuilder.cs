// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Samples;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.EditorTools
{
    /// <summary>Generates the village sample scene. Everything in it is procedural or built in.</summary>
    public static class VillageSceneBuilder
    {
        public const string Folder = "Assets/AgesSamples/Village";
        public const string ScenePath = Folder + "/Village.unity";

        static Material Material(string name, Color color)
        {
            string path = $"{Folder}/{name}.mat";
            var existing = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (existing != null) return existing;
            var shader = Shader.Find("Universal Render Pipeline/Lit");
            var m = new Material(shader) { enableInstancing = true };
            m.SetColor("_BaseColor", color);
            AssetDatabase.CreateAsset(m, path);
            return m;
        }

        static Mesh Primitive(PrimitiveType type)
        {
            var go = GameObject.CreatePrimitive(type);
            var mesh = go.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(go);
            return mesh;
        }

        [MenuItem("Tools/AGES/Samples/Create Village Scene")]
        public static void Create()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.transform.SetPositionAndRotation(new Vector3(0, 70, -75), Quaternion.Euler(45, 0, 0));
            camera.farClipPlane = 500;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(50, -30, 0);

            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.name = "Ground";
            Object.DestroyImmediate(ground.GetComponent<Collider>());
            ground.transform.localScale = new Vector3(13, 1, 13); // the village is 120 m across
            ground.GetComponent<MeshRenderer>().sharedMaterial = Material("Ground", new Color(0.25f, 0.42f, 0.22f));

            var demo = new GameObject("Village").AddComponent<VillageDemo>();
            demo.enabled = false; // add the component without building in Edit Mode
            demo.agentMesh = Primitive(PrimitiveType.Capsule);
            demo.benchMesh = Primitive(PrimitiveType.Cube);
            demo.agentMaterial = Material("Agent", new Color(0.95f, 0.75f, 0.2f));
            demo.benchMaterial = Material("Bench", new Color(0.45f, 0.28f, 0.15f));
            demo.enabled = true;

            EditorSceneManager.SaveScene(scene, ScenePath);
            AssetDatabase.SaveAssets();
            Debug.Log("[ages] wrote " + ScenePath);
        }
    }
}
