// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: validator, sample menu, demo scene, then the recording in Play mode.
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.Wind.EditorTools.WindDemoRun.Run
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Wind;
using Ages.Wind.Editor;
using Ages.Wind.Editor.Validation;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.Samples.Wind.EditorTools
{
    public static class WindDemoRun
    {
        const string Folder = "Assets/AgesSamples/Wind/Generated";

        public static void Run()
        {
            try
            {
                int failures = WindValidation.RunChecks();
                bool sample = EditorApplication.ExecuteMenuItem("Window/AGES/Wind/Create Sample Scene");
                int renderers = Object.FindObjectsByType<WindFoliageRenderer>().Length;
                sample &= renderers > 0 && File.Exists("Assets/AgesSamples/Wind/Wind.unity");
                Debug.Log($"{(sample ? "AGES-PASS" : "AGES-FAIL")} wind.sample {renderers} renderers");
                if (!sample) failures++;
                Build(failures);
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(1);
            }
        }

        static void Build(int failures)
        {
            Directory.CreateDirectory(Folder);
            AssetDatabase.Refresh();
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);

            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.transform.localScale = new Vector3(8, 1, 8);
            ground.GetComponent<Renderer>().sharedMaterial = Lit("Ground", new Color(0.13f, 0.11f, 0.06f));
            UnityEngine.Physics.SyncTransforms();

            var ecosystem = ScriptableObject.CreateInstance<FoliageEcosystem>();
            ecosystem.types = new[]
            {
                Plant("Grass", Clump("GrassMesh", 9, 0.65f, 0.024f), new Color(0.07f, 0.17f, 0.03f), new Color(0.45f, 0.68f, 0.18f), 0.085f, 22f),
                Plant("Reeds", Clump("ReedMesh", 5, 1.35f, 0.014f), new Color(0.2f, 0.17f, 0.05f), new Color(0.95f, 0.72f, 0.28f), 0.3f, 5f),
            };
            ecosystem.types[1].overlapPriority = 1f;
            AssetDatabase.CreateAsset(ecosystem, $"{Folder}/Meadow.asset");

            var patch = new GameObject("Meadow", typeof(FoliagePatch)).GetComponent<FoliagePatch>();
            patch.ecosystem = ecosystem;
            patch.tileSize = 12;
            patch.tiles = new Vector2Int(2, 2);
            patch.rayHeight = 20;
            patch.transform.position = new Vector3(0, 0, 2);
            int count = patch.Generate();
            for (int attempt = 0; attempt < 3 && (count < 11000 || count > 24000); attempt++)
            {
                foreach (var type in ecosystem.types) type.seedDensity *= count < 11000 ? 1.5f : 0.75f;
                count = patch.Generate();
            }
            Debug.Log($"{(count > 0 ? "AGES-PASS" : "AGES-FAIL")} wind.demo.foliage {count} plants");

            var demo = new GameObject("Demo").AddComponent<WindDemo>();
            demo.failures = failures + (count > 0 ? 0 : 1);
            demo.world = new GameObject("Wind World").AddComponent<WindWorld>();

            demo.force = new GameObject("Blast").AddComponent<WindForce>();
            demo.force.eventOnly = true;
            demo.force.radius = 7f;
            demo.force.eventType = WindForce.EventType.Pulse;
            demo.force.eventPressure = 700f;
            demo.force.attack = 0.08f;
            demo.force.hold = 0.45f;
            demo.force.decay = 0.7f;

            var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            ball.name = "Ball";
            Object.DestroyImmediate(ball.GetComponent<Collider>());
            ball.transform.localScale = Vector3.one * 1.5f;
            ball.GetComponent<Renderer>().sharedMaterial = Lit("Ball", new Color(0.75f, 0.12f, 0.08f));
            var capsule = ball.AddComponent<WindCapsule>();
            capsule.radius = 1.15f;
            capsule.height = 2.3f;
            capsule.strength = 3000f;
            demo.ball = ball.transform;

            var flash = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            flash.name = "Blast flash";
            Object.DestroyImmediate(flash.GetComponent<Collider>());
            flash.transform.localScale = Vector3.one * 0.7f;
            var glow = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            glow.SetColor("_BaseColor", new Color(1f, 0.75f, 0.2f));
            AssetDatabase.CreateAsset(glow, $"{Folder}/Flash.mat");
            flash.GetComponent<Renderer>().sharedMaterial = glow;
            flash.SetActive(false);
            demo.flash = flash.transform;

            var light = Object.FindAnyObjectByType<Light>();
            light.transform.rotation = Quaternion.Euler(38, -35, 0);
            light.shadows = LightShadows.Soft;
            light.intensity = 1.6f;

            var camera = Camera.main;
            camera.transform.SetPositionAndRotation(new Vector3(0, 9.5f, -11.5f), Quaternion.Euler(37, 0, 0));
            camera.fieldOfView = 46;
            camera.GetUniversalAdditionalCameraData().antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            camera.GetUniversalAdditionalCameraData().antialiasingQuality = AntialiasingQuality.High;

            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, $"{Folder}/WindDemo.unity");
        }

        static Material Lit(string name, Color colour)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            material.SetColor("_BaseColor", colour);
            material.SetFloat("_Smoothness", 0.15f);
            AssetDatabase.CreateAsset(material, $"{Folder}/{name}.mat");
            return material;
        }

        static FoliageType Plant(string name, Mesh mesh, Color root, Color tip, float radius, float density)
        {
            var texture = new Texture2D(4, 64, TextureFormat.RGBA32, false) { wrapMode = TextureWrapMode.Clamp };
            for (int y = 0; y < 64; y++)
                for (int x = 0; x < 4; x++) texture.SetPixel(x, y, Color.Lerp(root, tip, y / 63f));
            texture.Apply();
            AssetDatabase.CreateAsset(texture, $"{Folder}/{name}Gradient.asset");
            var material = new Material(Shader.Find("AGES/Wind/Foliage Lit")) { enableInstancing = true };
            material.SetTexture("_BaseMap", texture);
            material.SetColor("_BaseColor", Color.white);
            AssetDatabase.CreateAsset(material, $"{Folder}/{name}.mat");

            var species = ScriptableObject.CreateInstance<WindSpecies>();
            species.grassMesh = mesh;
            species.maxActiveTracks = (int)AgesWindH.AGES_WIND_MAX_TRACKS_PER_SPECIES;
            AssetDatabase.CreateAsset(species, $"{Folder}/{name}Species.asset");
            if (!WindSpeciesCooker.Cook(species)) throw new InvalidOperationException($"cook failed: {species.cookStatus}");

            return new FoliageType
            {
                species = species,
                material = material,
                collisionRadius = radius,
                shadeRadius = radius,
                averageSpreadDistance = radius * 2f,
                spreadVariance = radius,
                seedDensity = density,
                scaleMin = 0.75f,
                scaleMax = 1.25f,
            };
        }

        // Bent blades with normals tipped towards the sky, so the meadow takes the light evenly.
        static Mesh Clump(string name, int blades, float length, float halfWidth)
        {
            const int rings = 7;
            var vertices = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            for (int b = 0; b < blades; b++)
            {
                float angle = b * 2.39996f;
                var outward = new Vector3(Mathf.Cos(angle), 0, Mathf.Sin(angle));
                var side = new Vector3(-outward.z, 0, outward.x);
                float height = length * (0.65f + 0.35f * ((b * 3) % blades) / blades);
                for (int i = 0; i < rings; i++)
                {
                    float t = i / (rings - 1f);
                    var centre = outward * (0.02f + 0.04f * b / blades + 0.16f * t * t) + Vector3.up * (height * t);
                    float half = halfWidth * (1f - 0.85f * t);
                    var normal = (Vector3.up + outward * 0.6f).normalized;
                    vertices.Add(centre - side * half);
                    vertices.Add(centre + side * half);
                    normals.Add(normal);
                    normals.Add(normal);
                    uvs.Add(new Vector2(0, t));
                    uvs.Add(new Vector2(1, t));
                    if (i == 0) continue;
                    int v = vertices.Count - 4;
                    triangles.AddRange(new[] { v, v + 2, v + 1, v + 1, v + 2, v + 3 });
                }
            }
            var mesh = new Mesh { name = name };
            mesh.SetVertices(vertices);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateBounds();
            AssetDatabase.CreateAsset(mesh, $"{Folder}/{name}.asset");
            return mesh;
        }
    }
}
