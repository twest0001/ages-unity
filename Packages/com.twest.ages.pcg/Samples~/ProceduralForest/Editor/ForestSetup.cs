// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using Unity.Mathematics;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Splines;

namespace Ages.Pcg.Samples
{
    /// <summary>
    /// Builds the Procedural Forest sample next to this script: terrain, river,
    /// clearing, meshes, materials, prefabs, the code-built graph and the scene.
    /// </summary>
    public static class ForestSetup
    {
        public const ulong TreeId = 1, RockId = 2, BushId = 3, LampId = 10, LogId = 11;

        public static string Folder => FolderOf();

        public static string ScenePath => Folder + "/Forest.unity";

        static string FolderOf([CallerFilePath] string script = "")
        {
            string full = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(script), "..")).Replace('\\', '/');
            string project = Path.GetFullPath(Path.Combine(Application.dataPath, "..")).Replace('\\', '/') + "/";
            return full.StartsWith(project) ? full.Substring(project.Length) : "Assets/AgesPcgSample";
        }

        [MenuItem("Tools/AGES/Procedural Graph/Set Up Forest Sample")]
        public static void SetUp()
        {
            string folder = Folder + "/Generated";
            Directory.CreateDirectory(folder);
            AssetDatabase.Refresh();

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            // ---- materials and meshes ----
            var bark = MakeMaterial(folder, "Bark", new Color(0.33f, 0.22f, 0.13f));
            var leaves = MakeMaterial(folder, "Leaves", new Color(0.16f, 0.36f, 0.14f));
            var stone = MakeMaterial(folder, "Stone", new Color(0.45f, 0.44f, 0.42f));
            var bush = MakeMaterial(folder, "Bush", new Color(0.27f, 0.45f, 0.18f));
            var water = MakeMaterial(folder, "Water", new Color(0.12f, 0.3f, 0.42f), 0.9f);
            var glow = MakeMaterial(folder, "Lamp", new Color(1f, 0.85f, 0.55f));

            var treeMesh = Save(folder + "/Tree.asset", ForestMeshes.Tree());
            var rockMesh = Save(folder + "/Rock.asset", ForestMeshes.Rock(7));
            var bushMesh = Save(folder + "/Bush.asset", ForestMeshes.Bush(11));

            var lamp = Prefab(folder + "/LampPost.prefab", () =>
            {
                var root = new GameObject("Lamp Post");
                Part(root, PrimitiveType.Cylinder, bark, new Vector3(0, 1.5f, 0), new Vector3(0.18f, 1.5f, 0.18f), false);
                Part(root, PrimitiveType.Sphere, glow, new Vector3(0, 3.15f, 0), Vector3.one * 0.45f, false);
                var light = new GameObject("Light").AddComponent<Light>();
                light.transform.SetParent(root.transform, false);
                light.transform.localPosition = new Vector3(0, 3.15f, 0);
                light.type = LightType.Point;
                light.color = new Color(1f, 0.8f, 0.5f);
                light.range = 12;
                light.intensity = 8;
                return root;
            });
            var log = Prefab(folder + "/FallenLog.prefab", () =>
            {
                var root = new GameObject("Fallen Log");
                var body = Part(root, PrimitiveType.Cylinder, bark, new Vector3(0, 0.35f, 0), new Vector3(0.6f, 2f, 0.6f), true);
                body.transform.localRotation = Quaternion.Euler(0, 0, 90);
                return root;
            });

            // ---- terrain, river, clearing ----
            var terrain = MakeTerrain(folder);
            terrain.gameObject.AddComponent<TerrainSource>().tags = new[] { ForestGraph.GroundTag };

            var river = new GameObject("River");
            var container = river.AddComponent<SplineContainer>();
            container.Spline = RiverBanks(terrain);
            river.AddComponent<SplineSource>().tags = new[] { ForestGraph.RiverTag };
            var surface = new GameObject("Water", typeof(MeshFilter), typeof(MeshRenderer));
            surface.transform.SetParent(river.transform, false);
            surface.GetComponent<MeshFilter>().sharedMesh = Save(folder + "/Water.asset", ForestMeshes.Water(60, 940, 15.5f, 7.4f));
            surface.GetComponent<MeshRenderer>().sharedMaterial = water;
            surface.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;

            var clearing = new GameObject("Clearing");
            clearing.transform.position = new Vector3(420, 30, 350);
            var volume = clearing.AddComponent<VolumeSource>();
            volume.size = new Vector3(60, 100, 60);
            volume.tags = new[] { ForestGraph.ExcludeTag };

            // ---- graph and world ----
            var meshes = new[]
            {
                Entry(TreeId, treeMesh, bark, leaves),
                Entry(RockId, rockMesh, stone),
                Entry(BushId, bushMesh, bush),
            };
            var prefabs = new[]
            {
                new ProceduralGraphAsset.PrefabEntry { assetId = LampId, prefab = lamp },
                new ProceduralGraphAsset.PrefabEntry { assetId = LogId, prefab = log },
            };
            byte[] blob = ForestGraph.Build(
                new[]
                {
                    new SpawnEntry(TreeId, 6, treeMesh.bounds),
                    new SpawnEntry(RockId, 2, rockMesh.bounds),
                    new SpawnEntry(BushId, 3, bushMesh.bounds),
                },
                new[] { new SpawnEntry(LampId) },
                new[] { new SpawnEntry(LogId) });
            var graph = ProceduralGraphAsset.Create("Forest", blob, meshes, prefabs, 0xA6E5F07E5701UL);
            graph.parameters = new[]
            {
                new ProceduralGraphAsset.ParameterInfo
                {
                    name = ForestGraph.DensityParameter, type = AgesPcgH.AGES_PCG_ATTR_F32, number = new Vector4(0.1f, 0),
                },
            };
            graph = Save(Folder + "/Generated/Forest.asset", graph);

            new GameObject("Procedural World").AddComponent<ProceduralWorld>();

            var go = new GameObject("Forest Generator");
            go.transform.position = new Vector3(500, 40, 500);
            var generator = go.AddComponent<ProceduralGenerator>();
            _ = generator.Id;
            generator.graph = graph;
            generator.size = new Vector3(999, 200, 999);
            generator.partitioned = true;
            generator.gridSize = (int)ForestGraph.CellMetres;
            generator.runtimeGeneration = true;

            // ---- camera and light ----
            var camera = new GameObject("Main Camera") { tag = "MainCamera" };
            var cam = camera.AddComponent<Camera>();
            cam.farClipPlane = 1500;
            camera.transform.position = new Vector3(470, 70, 300);
            camera.transform.LookAt(new Vector3(540, 10, 400));
            camera.AddComponent<GenerationSource>();
            camera.AddComponent<ForestFlight>();

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.95f, 0.85f);
            sun.intensity = 1.4f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(45, -35, 0);
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.55f, 0.65f, 0.8f);
            RenderSettings.ambientEquatorColor = new Color(0.45f, 0.45f, 0.4f);
            RenderSettings.ambientGroundColor = new Color(0.2f, 0.18f, 0.15f);

            EditorSceneManager.SaveScene(scene, ScenePath);
            AssetDatabase.SaveAssets();
            Debug.Log($"[ages] forest sample written to {ScenePath}");
        }

        static ProceduralGraphAsset.MeshEntry Entry(ulong id, Mesh mesh, params Material[] materials) =>
            new ProceduralGraphAsset.MeshEntry { assetId = id, mesh = mesh, materials = materials, localBounds = mesh.bounds };

        static T Save<T>(string path, T asset) where T : Object
        {
            var existing = AssetDatabase.LoadAssetAtPath<T>(path);
            if (existing == null)
            {
                AssetDatabase.CreateAsset(asset, path);
                return asset;
            }
            // Keep the GUID so scenes and prefabs stay connected.
            asset.name = existing.name;
            EditorUtility.CopySerialized(asset, existing);
            EditorUtility.SetDirty(existing);
            return existing;
        }

        static Material MakeMaterial(string folder, string name, Color color, float smoothness = 0.15f)
        {
            var shader = GraphicsSettings.currentRenderPipeline != null
                ? GraphicsSettings.currentRenderPipeline.defaultShader
                : Shader.Find("Standard");
            var material = new Material(shader) { name = name, color = color, enableInstancing = true };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            return Save($"{folder}/{name}.mat", material);
        }

        static GameObject Prefab(string path, System.Func<GameObject> build)
        {
            var root = build();
            var prefab = PrefabUtility.SaveAsPrefabAsset(root, path);
            Object.DestroyImmediate(root);
            return prefab;
        }

        static GameObject Part(GameObject parent, PrimitiveType type, Material material, Vector3 position, Vector3 scale, bool collider)
        {
            var part = GameObject.CreatePrimitive(type);
            part.transform.SetParent(parent.transform, false);
            part.transform.localPosition = position;
            part.transform.localScale = scale;
            part.GetComponent<MeshRenderer>().sharedMaterial = material;
            if (!collider) Object.DestroyImmediate(part.GetComponent<Collider>());
            return part;
        }

        const int Resolution = 513;
        const float Width = 1000, Height = 80;

        /// <summary>Terrain height in metres: fBm hills with a river valley.</summary>
        static float Ground(float x, float z)
        {
            float h = 0, amplitude = 1, frequency = 1 / 260f, total = 0;
            for (int o = 0; o < 4; o++)
            {
                h += amplitude * Mathf.PerlinNoise(13.7f + x * frequency, 41.3f + z * frequency);
                total += amplitude;
                amplitude *= 0.45f;
                frequency *= 2.1f;
            }
            h = 10 + 38 * h / total;
            float distance = Mathf.Abs(x - ForestFlight.River(z));
            return Mathf.Lerp(6, h, Mathf.SmoothStep(0, 1, (distance - 11) / 45f));
        }

        static Terrain MakeTerrain(string folder)
        {
            var data = new TerrainData { heightmapResolution = Resolution, alphamapResolution = 256, baseMapResolution = 256 };
            data.size = new Vector3(Width, Height, Width);
            var heights = new float[Resolution, Resolution];
            for (int z = 0; z < Resolution; z++)
                for (int x = 0; x < Resolution; x++)
                    heights[z, x] = Ground(x * Width / (Resolution - 1), z * Width / (Resolution - 1)) / Height;
            data.SetHeights(0, 0, heights);
            // Save the asset before layers and alpha maps are assigned: only a TerrainData that is already an asset keeps its alpha map textures.
            data = Save(folder + "/ForestTerrain.asset", data);

            data.terrainLayers = new[]
            {
                Layer(folder, "Grass", new Color(0.30f, 0.42f, 0.17f)),
                Layer(folder, "Rock", new Color(0.42f, 0.38f, 0.33f)),
            };
            int a = data.alphamapResolution;
            var maps = new float[a, a, 2];
            for (int z = 0; z < a; z++)
                for (int x = 0; x < a; x++)
                {
                    float steep = data.GetSteepness((x + 0.5f) / a, (z + 0.5f) / a);
                    float rock = Mathf.Clamp01((steep - 14) / 14);
                    maps[z, x, 0] = 1 - rock;
                    maps[z, x, 1] = rock;
                }
            data.SetAlphamaps(0, 0, maps);
            EditorUtility.SetDirty(data);
            var terrain = Terrain.CreateTerrainGameObject(data).GetComponent<Terrain>();
            terrain.name = "Terrain";
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (pipeline != null) terrain.materialTemplate = pipeline.defaultTerrainMaterial;
            return terrain;
        }

        static TerrainLayer Layer(string folder, string name, Color color)
        {
            var texture = new Texture2D(32, 32, TextureFormat.RGB24, true) { name = name + " Colour", wrapMode = TextureWrapMode.Repeat };
            var pixels = new Color[32 * 32];
            var random = new Unity.Mathematics.Random((uint)name.GetHashCode() | 1u);
            for (int i = 0; i < pixels.Length; i++) pixels[i] = color * (0.9f + 0.2f * random.NextFloat());
            texture.SetPixels(pixels);
            texture.Apply();
            texture = Save($"{folder}/{name}Colour.asset", texture);
            var layer = new TerrainLayer { name = name, diffuseTexture = texture, tileSize = new Vector2(8, 8) };
            return Save($"{folder}/{name}.terrainlayer", layer);
        }

        /// <summary>A closed loop along both banks, so its interior is the river.</summary>
        static Spline RiverBanks(Terrain terrain)
        {
            var spline = new Spline();
            var knots = new List<Vector3>();
            for (int z = 60; z <= 940; z += 80) knots.Add(new Vector3(ForestFlight.River(z) - 17, 0, z));
            for (int z = 940; z >= 60; z -= 80) knots.Add(new Vector3(ForestFlight.River(z) + 17, 0, z));
            foreach (var p in knots)
                spline.Add(new BezierKnot((float3)new Vector3(p.x, terrain.SampleHeight(p), p.z)), TangentMode.AutoSmooth);
            spline.Closed = true;
            return spline;
        }
    }
}
