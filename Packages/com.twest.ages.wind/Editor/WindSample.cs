// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Wind.Editor
{
    /// <summary>
    /// Builds a sample from generated content only: a grass clump, its species and
    /// ecosystem, and a scene with a ground, the wind and a force to fire.
    /// </summary>
    internal static class WindSample
    {
        const string Folder = "Assets/AgesSamples/Wind";

        [MenuItem("Window/AGES/Wind/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            Directory.CreateDirectory(Folder);
            AssetDatabase.Refresh();

            var shader = Shader.Find("AGES/Wind/Foliage Lit");
            if (!shader)
            {
                Debug.LogError("[ages:wind] sample: the foliage shader is missing.");
                return;
            }
            // Before the assets: opening a scene unloads assets nothing in it uses yet.
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            var mesh = Clump();
            AssetDatabase.CreateAsset(mesh, $"{Folder}/GrassClump.asset");
            var material = new Material(shader) { enableInstancing = true };
            AssetDatabase.CreateAsset(material, $"{Folder}/Grass.mat");
            var species = ScriptableObject.CreateInstance<WindSpecies>();
            species.grassMesh = mesh;
            AssetDatabase.CreateAsset(species, $"{Folder}/GrassSpecies.asset");
            if (!WindSpeciesCooker.Cook(species)) return;
            var ecosystem = ScriptableObject.CreateInstance<FoliageEcosystem>();
            var type = ecosystem.types[0];
            type.species = species;
            type.material = material;
            type.collisionRadius = type.shadeRadius = 0.25f;
            type.averageSpreadDistance = 0.2f;
            type.spreadVariance = 0.4f;
            type.seedDensity = 3f;
            type.scaleMin = 0.7f;
            type.scaleMax = 1.4f;
            AssetDatabase.CreateAsset(ecosystem, $"{Folder}/Meadow.asset");

            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.name = "Ground";
            ground.transform.localScale = new Vector3(3, 1, 3);
            Physics.SyncTransforms();

            new GameObject("Wind World", typeof(WindWorld)).transform.rotation = Quaternion.Euler(0, 30, 0);
            var source = new GameObject("Wind Source", typeof(WindSource));
            source.transform.position = new Vector3(5, 1, 5);
            var force = new GameObject("Wind Force (select and Fire)", typeof(WindForce)).GetComponent<WindForce>();
            force.transform.position = new Vector3(0, 0.5f, 0);
            force.eventOnly = true;
            var patch = new GameObject("Meadow", typeof(FoliagePatch)).GetComponent<FoliagePatch>();
            patch.ecosystem = ecosystem;
            patch.tileSize = 10;
            patch.tiles = new Vector2Int(2, 2);
            patch.rayHeight = 20;
            if (patch.Generate() <= 0) Debug.LogError("[ages:wind] sample: no plants were placed.");

            var camera = Camera.main;
            if (camera)
            {
                camera.transform.position = new Vector3(0, 4, -12);
                camera.transform.rotation = Quaternion.Euler(18, 0, 0);
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, $"{Folder}/Wind.unity");
        }

        // Seven bent blades, one metre tall at most.
        static Mesh Clump()
        {
            const int blades = 7, rings = 6;
            var vertices = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            for (int b = 0; b < blades; b++)
            {
                float angle = b * 2.39996f;
                var outward = new Vector3(Mathf.Cos(angle), 0, Mathf.Sin(angle));
                var side = new Vector3(-outward.z, 0, outward.x);
                float height = 0.6f + 0.4f * ((b * 3) % blades) / blades;
                for (int i = 0; i < rings; i++)
                {
                    float t = i / (rings - 1f);
                    var centre = outward * (0.03f + 0.15f * t * t) + Vector3.up * (height * t);
                    float half = 0.015f * (1f - 0.8f * t);
                    vertices.Add(centre - side * half);
                    vertices.Add(centre + side * half);
                    uvs.Add(new Vector2(0, t));
                    uvs.Add(new Vector2(1, t));
                    if (i == 0) continue;
                    int v = vertices.Count - 4;
                    triangles.AddRange(new[] { v, v + 2, v + 1, v + 1, v + 2, v + 3 });
                }
            }
            var mesh = new Mesh { name = "GrassClump" };
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }
    }
}
