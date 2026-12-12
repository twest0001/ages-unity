// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Stream;
using Ages.Stream.Editor.Validation;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Random = System.Random;

namespace Ages.Samples.WorldStreaming
{
    /// <summary>
    /// The streaming demo, seed 1234: 4 km x 4 km of 64 m ground tiles, 20 000 props,
    /// 300 buildings (some linked in pairs), 50 objects each in the Event and Night
    /// layers, one proxy layer, a flythrough camera and a static second source.
    /// Everything it writes is under Generated/, which is not committed.
    /// </summary>
    public sealed class DemoWorldGenerator : IStreamingDemo
    {
        // New scenes unload assets that only locals refer to; the demo's assets must
        // stay loaded for the caller, and the unload pass sees statics.
        static StreamingDemo s_Demo;

        public const string Folder = "Assets/AgesSamples/WorldStreaming/Generated";
        public const string SourcePath = Folder + "/StreamingDemo_Source.unity";
        const int Seed = 1234, Props = 20000, Buildings = 300, Layered = 50, Tiles = 64;
        const float Tile = 64f, Half = Tiles * Tile * 0.5f;
        const float LayerTime = 20f;

        [MenuItem("Tools/AGES/World Streaming/Generate Demo World")]
        static void Menu() => new DemoWorldGenerator().Generate();

        public void Move(Scene persistent, float time)
        {
            foreach (var root in persistent.GetRootGameObjects())
                if (root.TryGetComponent<FlythroughPath>(out var path)) path.Apply(time);
        }

        public StreamingDemo Generate()
        {
            Ensure("Assets/AgesSamples/WorldStreaming", "Generated");
            var random = new Random(Seed);
            float Range(float min, float max) => min + (float)random.NextDouble() * (max - min);

            var demo = new StreamingDemo { folder = Folder + "/Split", layerTime = LayerTime };
            s_Demo = demo;
            demo.eventLayer = Layer("Event", StreamLayerState.Unloaded, null);
            demo.nightLayer = Layer("Night", StreamLayerState.Activated, demo.eventLayer);
            demo.settings = Settings(demo.folder);

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var materials = Materials();
            var cube = Primitive(PrimitiveType.Cube);
            var meshes = new[] { cube, Primitive(PrimitiveType.Sphere), Primitive(PrimitiveType.Cylinder) };

            GameObject Shape(string name, Mesh mesh, Material material, Vector3 position, Vector3 scale, Transform parent = null)
            {
                var go = new GameObject(name, typeof(MeshFilter), typeof(MeshRenderer));
                go.GetComponent<MeshFilter>().sharedMesh = mesh;
                go.GetComponent<MeshRenderer>().sharedMaterial = material;
                if (parent != null) go.transform.SetParent(parent, false);
                go.transform.localPosition = position;
                go.transform.localScale = scale;
                return go;
            }

            for (int x = 0; x < Tiles; x++)
                for (int z = 0; z < Tiles; z++)
                    Shape($"Ground_{x:00}_{z:00}", cube, materials[(x + z) % 2],
                          new Vector3(-Half + (x + 0.5f) * Tile, -0.5f, -Half + (z + 0.5f) * Tile), new Vector3(Tile, 1f, Tile));

            for (int i = 0; i < Props; i++)
            {
                float size = Range(0.5f, 2.5f);
                Shape($"Prop_{i:00000}", meshes[random.Next(meshes.Length)], materials[2 + random.Next(4)],
                      new Vector3(Range(-Half + 3, Half - 3), size * 0.5f, Range(-Half + 3, Half - 3)), Vector3.one * size);
            }

            var buildings = new List<GameObject>();
            for (int i = 0; i < Buildings; i++)
            {
                var root = new GameObject($"Building_{i:000}");
                root.transform.position = new Vector3(Range(-Half + 40, Half - 40), 0, Range(-Half + 40, Half - 40));
                float width = Range(10, 22), height = Range(8, 30);
                Shape($"Building_{i:000}_Body", cube, materials[6], new Vector3(0, height * 0.5f, 0), new Vector3(width, height, width), root.transform);
                Shape($"Building_{i:000}_Roof", cube, materials[7], new Vector3(0, height + 1, 0), new Vector3(width * 0.7f, 2, width * 0.7f), root.transform);
                Shape($"Building_{i:000}_Door", cube, materials[7], new Vector3(width * 0.5f, 1.5f, 0), new Vector3(0.5f, 3, 2), root.transform);
                var box = root.AddComponent<BoxCollider>();
                box.center = new Vector3(0, height * 0.5f, 0);
                box.size = new Vector3(width, height, width);
                buildings.Add(root);
            }
            // Each third building references its nearest neighbour, if one is close.
            for (int i = 0; i < Buildings; i += 3)
            {
                var from = buildings[i];
                var near = buildings.Where(b => b != from)
                    .OrderBy(b => (b.transform.position - from.transform.position).sqrMagnitude).First();
                if ((near.transform.position - from.transform.position).magnitude < 200f)
                    from.AddComponent<NeighbourLink>().neighbour = near;
            }

            var path = new GameObject("Flythrough Camera", typeof(Camera), typeof(StreamingSource), typeof(FlythroughPath));
            var flythrough = path.GetComponent<FlythroughPath>();
            flythrough.Apply(0);

            // The layered objects stand where the camera is 20 s in.
            var spot = flythrough.PositionAt(LayerTime);
            for (int i = 0; i < Layered * 2; i++)
            {
                bool night = i >= Layered;
                var layer = night ? demo.nightLayer : demo.eventLayer;
                var go = Shape($"{layer.layerName}_{i % Layered:00}", meshes[night ? 1 : 2], materials[night ? 5 : 4],
                               new Vector3(spot.x + Range(-150, 150), 2, spot.z + Range(-150, 150)), Vector3.one * 3);
                go.AddComponent<StreamLayerMember>().layers.Add(layer);
            }

            var second = new GameObject("Static Source", typeof(StreamingSource));
            second.transform.position = new Vector3(-1200, 2, -1200);
            second.GetComponent<StreamingSource>().targetState = StreamTargetState.Loaded;

            var world = new GameObject("Streaming World").AddComponent<StreamingWorld>();
            world.config.unloadRangeScale = 1.1f;
            world.executionBudgetMs = 2f;
            world.cameraFallback = false;
            var switcher = world.gameObject.AddComponent<LayerSwitcher>();
            switcher.world = world;
            switcher.layer = demo.eventLayer;

            var sun = new GameObject("Sun", typeof(Light));
            sun.GetComponent<Light>().type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(50, -30, 0);

            EditorSceneManager.SaveScene(scene, SourcePath);
            demo.source = AssetDatabase.LoadAssetAtPath<SceneAsset>(SourcePath);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            return demo;
        }

        static void Ensure(string parent, string name)
        {
            if (!AssetDatabase.IsValidFolder(parent + "/" + name)) AssetDatabase.CreateFolder(parent, name);
        }

        static T Asset<T>(string path) where T : ScriptableObject
        {
            var asset = AssetDatabase.LoadAssetAtPath<T>(path);
            if (asset != null) return asset;
            asset = ScriptableObject.CreateInstance<T>();
            AssetDatabase.CreateAsset(asset, path);
            return asset;
        }

        static StreamLayer Layer(string name, StreamLayerState initial, StreamLayer parent)
        {
            var layer = Asset<StreamLayer>($"{Folder}/{name}.asset");
            layer.layerName = name;
            layer.initialState = initial;
            layer.parent = parent;
            EditorUtility.SetDirty(layer);
            AssetDatabase.SaveAssetIfDirty(layer);
            return layer;
        }

        static StreamingSettings Settings(string output)
        {
            var s = Asset<StreamingSettings>(Folder + "/StreamingDemo_Settings.asset");
            s.grids = new List<GridSettings>
            {
                new GridSettings { name = "Main", kind = GridKind.Loose, cellSize = 128, loadingRange = 384 },
                new GridSettings { name = "Far", kind = GridKind.Loose, cellSize = 512, loadingRange = 2000, isProxyGrid = true, proxySourceGrid = 0 },
            };
            s.proxyLayers = new List<ProxyLayerSettings> { new ProxyLayerSettings { name = "Proxy", grid = 1 } };
            s.defaultGrid = 0;
            s.outputFolder = output;
            EditorUtility.SetDirty(s);
            AssetDatabase.SaveAssetIfDirty(s);
            return s;
        }

        static Material[] Materials()
        {
            var colours = new[]
            {
                new Color(0.32f, 0.45f, 0.24f), new Color(0.36f, 0.50f, 0.27f), new Color(0.55f, 0.50f, 0.42f),
                new Color(0.45f, 0.45f, 0.48f), new Color(0.80f, 0.45f, 0.15f), new Color(0.25f, 0.35f, 0.85f),
                new Color(0.75f, 0.72f, 0.66f), new Color(0.60f, 0.22f, 0.18f),
            };
            var shader = Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard");
            var result = new Material[colours.Length];
            for (int i = 0; i < colours.Length; i++)
            {
                string path = $"{Folder}/Demo_{i}.mat";
                var material = AssetDatabase.LoadAssetAtPath<Material>(path);
                if (material == null)
                {
                    material = new Material(shader) { color = colours[i] };
                    AssetDatabase.CreateAsset(material, path);
                }
                result[i] = material;
            }
            return result;
        }

        static Mesh Primitive(PrimitiveType type)
        {
            var go = GameObject.CreatePrimitive(type);
            var mesh = go.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(go);
            return mesh;
        }
    }
}
