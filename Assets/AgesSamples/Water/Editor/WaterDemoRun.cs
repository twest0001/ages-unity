// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The one batch run: bindings check, edit-mode tests, build the demo scene,
// scene validation, record in Play mode, then window screenshots. Run without -quit:
//   AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.Water.EditorTools.WaterDemoRun.Run
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.EditorTools;
using Ages.Water;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Samples.Water.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class WaterDemoRun
    {
        const string Folder = "Assets/AgesSamples/Water";
        static AgesWaterWavesAsset s_Waves;

        sealed class Results : ICallbacks
        {
            public void RunStarted(ITestAdaptor tests) { }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor r)
            {
                if (!r.Test.IsSuite) Debug.Log($"AGES-{(r.TestStatus == TestStatus.Passed ? "PASS" : "FAIL")} water.test | {r.Test.Name} {r.Message}");
            }
            public void RunFinished(ITestResultAdaptor r) =>
                Debug.Log($"AGES-{(r.FailCount == 0 && r.PassCount > 0 ? "PASS" : "FAIL")} water.tests | {r.PassCount} passed, {r.FailCount} failed");
        }

        public static void Run()
        {
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                var layout = BindingLayoutCheck.Check();
                Debug.Log($"AGES-{(layout.Problems.Count == 0 ? "PASS" : "FAIL")} water.bindings | {layout.Structs} structs, " +
                          $"{layout.Fields} fields match gcc {string.Join("; ", layout.Problems)}");

                var tests = ScriptableObject.CreateInstance<TestRunnerApi>();
                tests.RegisterCallbacks(new Results());
                tests.Execute(new ExecutionSettings(new Filter { testMode = TestMode.EditMode, assemblyNames = new[] { "Ages.Water.Tests" } })
                    { runSynchronously = true });

                Pipeline();
                Build();

                EditorSettings.enterPlayModeOptionsEnabled = true;
                EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload | EnterPlayModeOptions.DisableSceneReload;
                WaterDemo.RecordFolder = Environment.GetEnvironmentVariable("AGES_RECORD");
                EditorApplication.update += Watch;
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(2);
            }
        }

        static bool s_Leaving;
        static double s_Deadline;

        static void Watch()
        {
            if (s_Deadline == 0) s_Deadline = EditorApplication.timeSinceStartup + 420;
            if (!s_Leaving && (WaterDemo.Finished || EditorApplication.timeSinceStartup > s_Deadline))
            {
                if (!WaterDemo.Finished) Debug.Log("AGES-FAIL water.demo | timed out");
                s_Leaving = true;
                WaterDemo.RecordFolder = null;
                EditorApplication.ExitPlaymode();
            }
            else if (s_Leaving && !EditorApplication.isPlayingOrWillChangePlaymode)
            {
                EditorApplication.update -= Watch;
                Selection.activeObject = s_Waves;
                if (Environment.GetEnvironmentVariable("AGES_SKIP_CAPTURE") == "1") EditorApplication.Exit(WaterDemo.Passed ? 0 : 1);
                else AgesWindowCapture.CaptureDocs(); // exits the editor
            }
        }

        static void Pipeline()
        {
            var renderer = ScriptableObject.CreateInstance<UniversalRendererData>();
            renderer.postProcessData = AssetDatabase.LoadAssetAtPath<PostProcessData>(
                "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            AssetDatabase.CreateAsset(renderer, Folder + "/WaterDemoRenderer.asset");
            var feature = ScriptableObject.CreateInstance<AgesWaterRendererFeature>();
            feature.name = "AGES Water";
            AssetDatabase.AddObjectToAsset(feature, renderer);
            var rendererObject = new SerializedObject(renderer);
            rendererObject.FindProperty("m_RendererFeatures").arraySize++;
            rendererObject.FindProperty("m_RendererFeatures").GetArrayElementAtIndex(0).objectReferenceValue = feature;
            rendererObject.FindProperty("m_RendererFeatureMap").arraySize++;
            if (AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long featureId))
                rendererObject.FindProperty("m_RendererFeatureMap").GetArrayElementAtIndex(0).longValue = featureId;
            rendererObject.ApplyModifiedPropertiesWithoutUndo();
            ResourceReloader.ReloadAllNullIn(renderer, UniversalRenderPipelineAsset.packagePath);
            var urp = UniversalRenderPipelineAsset.Create(renderer);
            AssetDatabase.CreateAsset(urp, Folder + "/WaterDemoURP.asset");
            var so = new SerializedObject(urp);
            void Set(string name, int value)
            {
                var p = so.FindProperty(name);
                if (p == null) { Debug.LogWarning("no URP property " + name); return; }
                if (p.propertyType == SerializedPropertyType.Boolean) p.boolValue = value != 0;
                else if (p.propertyType == SerializedPropertyType.Float) p.floatValue = value;
                else p.intValue = value;
            }
            Set("m_MainLightShadowmapResolution", 4096);
            Set("m_ShadowCascadeCount", 4);
            Set("m_ShadowDistance", 90);
            Set("m_SoftShadowsSupported", 1);
            Set("m_SoftShadowQuality", 3);
            Set("m_MSAA", 4);
            Set("m_RequireDepthTexture", 1);
            Set("m_RequireOpaqueTexture", 1);
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            GraphicsSettings.defaultRenderPipeline = urp;
            QualitySettings.renderPipeline = urp;
        }

        // ---- scene ------------------------------------------------------------

        static readonly Vector3[] RiverPath = { new Vector3(25f, 0f, 38f), new Vector3(18f, 0f, 26f), new Vector3(10f, 0f, 13f) };
        static readonly Vector3 Island = new Vector3(-11f, 0f, 8f);

        static float Ground(float x, float z)
        {
            float r = Mathf.Sqrt(x * x / 400f + (z - 2f) * (z - 2f) / 196f);
            float h = Mathf.Lerp(-3.8f, 0.8f, Mathf.SmoothStep(0f, 1f, Mathf.InverseLerp(0.55f, 1.05f, r)));
            float d = 1e9f;
            var p = new Vector2(x, z);
            for (int i = 0; i + 1 < RiverPath.Length; ++i)
            {
                var a = new Vector2(RiverPath[i].x, RiverPath[i].z);
                var ab = new Vector2(RiverPath[i + 1].x, RiverPath[i + 1].z) - a;
                d = Mathf.Min(d, Vector2.Distance(p, a + ab * Mathf.Clamp01(Vector2.Dot(p - a, ab) / ab.sqrMagnitude)));
            }
            h = Mathf.Min(h, Mathf.Lerp(-2.5f, 0.8f, Mathf.SmoothStep(0f, 1f, Mathf.InverseLerp(2f, 4.6f, d))));
            float island = Vector2.Distance(p, new Vector2(Island.x, Island.z));
            h = Mathf.Max(h, 1.4f - island * 0.4f);
            return h + (h > 0.5f ? Mathf.PerlinNoise(x * 0.17f, z * 0.17f) * 0.7f - 0.2f : Mathf.PerlinNoise(x * 0.6f, z * 0.6f) * 0.12f);
        }

        static Material Lit(string name, Color color, float smoothness = 0.2f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static GameObject Shape(PrimitiveType type, string name, Vector3 position, Vector3 scale, Material material, Transform parent = null)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.localPosition = position;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        static TextMesh Text(string text, float size)
        {
            var go = new GameObject("Label " + text);
            var mesh = go.AddComponent<TextMesh>();
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            mesh.font = font;
            go.GetComponent<MeshRenderer>().sharedMaterial = new Material(font.material) { renderQueue = 3100 }; // over the water
            mesh.text = text;
            mesh.fontSize = 72;
            mesh.characterSize = size;
            mesh.anchor = TextAnchor.MiddleCenter;
            mesh.color = Color.white;
            return mesh;
        }

        static AgesBuoyancy Floating(GameObject go, float mass, BuoyancyMode mode)
        {
            var body = go.GetComponent<Rigidbody>();
            if (body == null) body = go.AddComponent<Rigidbody>();
            body.mass = mass;
            var b = go.GetComponent<AgesBuoyancy>();
            if (b == null) b = go.AddComponent<AgesBuoyancy>();
            b.mode = mode;
            return b;
        }

        static void Build()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.55f, 0.65f, 0.8f);
            RenderSettings.ambientEquatorColor = new Color(0.45f, 0.47f, 0.5f);
            RenderSettings.ambientGroundColor = new Color(0.25f, 0.22f, 0.18f);

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.5f;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42f, -35f, 0f);

            var camera = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.transform.position = new Vector3(2f, 15f, -25f);
            camera.transform.LookAt(new Vector3(2f, -1.5f, 4f));
            camera.fieldOfView = 46f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.55f, 0.68f, 0.84f);
            var data = camera.gameObject.AddComponent<UniversalAdditionalCameraData>();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var title = Text("AGES water: Gerstner waves, shore damping, box and pontoon buoyancy, river current", 0.0145f);
            title.transform.SetParent(camera.transform, false);
            title.transform.localScale = Vector3.one * 0.55f;
            title.transform.localPosition = new Vector3(0f, 0.78f, 2f);

            BuildGround();
            BuildBodies(out var waves);
            new GameObject("Water Surface").AddComponent<AgesWaterSurface>();

            var demo = new GameObject("Water Demo").AddComponent<WaterDemo>();
            demo.view = camera;
            demo.openWater = new Vector3(0f, 0f, 4f);
            demo.nearShore = new Vector3(0f, 0f, -10.2f);
            demo.floaters = BuildFloaters();

            EditorApplication.ExecuteMenuItem("Tools/AGES/Water/Validate All");
            EditorSceneManager.SaveScene(EditorSceneManager.GetActiveScene(), Folder + "/WaterDemo.unity");
        }

        static void BuildGround()
        {
            const float Spacing = 0.5f;
            const int Columns = 201, Rows = 181;
            var origin = new Vector3(-48f, 0f, -26f);
            var heights = new float[Columns * Rows];
            var vertices = new Vector3[heights.Length];
            var colors = new List<Vector2>();
            for (int r = 0; r < Rows; ++r)
                for (int c = 0; c < Columns; ++c)
                {
                    float x = origin.x + c * Spacing, z = origin.z + r * Spacing;
                    heights[r * Columns + c] = Ground(x, z);
                    vertices[r * Columns + c] = new Vector3(x, heights[r * Columns + c], z);
                    colors.Add(new Vector2(0.5f, Mathf.InverseLerp(-1f, 1.2f, heights[r * Columns + c])));
                }
            var triangles = new List<int>();
            for (int r = 0; r < Rows - 1; ++r)
                for (int c = 0; c < Columns - 1; ++c)
                {
                    int a = r * Columns + c, b = a + Columns;
                    triangles.AddRange(new[] { a, b, a + 1, a + 1, b, b + 1 });
                }
            var mesh = new Mesh { name = "Lake bed", indexFormat = IndexFormat.UInt32 };
            mesh.vertices = vertices;
            mesh.triangles = triangles.ToArray();
            mesh.SetUVs(0, colors);
            mesh.RecalculateNormals();

            // Colour by height: dark silt, sand, grass.
            var ramp = new Texture2D(4, 64, TextureFormat.RGBA32, false) { wrapMode = TextureWrapMode.Clamp };
            for (int y = 0; y < 64; ++y)
            {
                float h = Mathf.Lerp(-1f, 1.2f, y / 63f);
                var color = h < 0.25f ? Color.Lerp(new Color(0.35f, 0.31f, 0.22f), new Color(0.72f, 0.63f, 0.43f), Mathf.InverseLerp(-1f, 0.1f, h))
                                      : Color.Lerp(new Color(0.72f, 0.63f, 0.43f), new Color(0.23f, 0.36f, 0.12f), Mathf.InverseLerp(0.25f, 0.55f, h));
                for (int x = 0; x < 4; ++x) ramp.SetPixel(x, y, color);
            }
            ramp.Apply();
            var material = Lit("Bed", Color.white, 0.05f);
            material.SetTexture("_BaseMap", ramp);

            var go = new GameObject("Lake Bed");
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = material;
            go.AddComponent<MeshCollider>().sharedMesh = mesh;

            var map = ScriptableObject.CreateInstance<AgesWaterHeightmap>();
            map.origin = origin;
            map.spacing = Spacing;
            map.columns = Columns;
            map.rows = Rows;
            map.heights = heights;
            AssetDatabase.CreateAsset(map, Folder + "/WaterDemoHeights.asset");

            var rock = Lit("Rock", new Color(0.33f, 0.32f, 0.3f));
            var random = new System.Random(7);
            float Next(float a, float b) => a + (float)random.NextDouble() * (b - a);
            for (int i = 0; i < 70; ++i)
            {
                float x = Next(-34f, 38f), z = Next(-12f, 44f), h = Ground(x, z);
                if (h < 0.5f) continue;
                var s = Shape(PrimitiveType.Sphere, "Rock", new Vector3(x, h, z), new Vector3(Next(0.5f, 2f), Next(0.4f, 1.2f), Next(0.5f, 2f)), rock);
                s.transform.rotation = Quaternion.Euler(Next(-15f, 15f), Next(0f, 360f), Next(-15f, 15f));
            }
            var trunk = Lit("Trunk", new Color(0.25f, 0.16f, 0.08f));
            var leaves = Lit("Leaves", new Color(0.12f, 0.3f, 0.12f));
            for (int i = 0; i < 4; ++i)
            {
                float x = Island.x + Next(-1.4f, 1.4f), z = Island.z + Next(-1.4f, 1.4f), h = Ground(x, z);
                Shape(PrimitiveType.Cylinder, "Trunk", new Vector3(x, h + 0.7f, z), new Vector3(0.25f, 0.8f, 0.25f), trunk);
                Shape(PrimitiveType.Sphere, "Crown", new Vector3(x, h + 2f, z), new Vector3(1.3f, 1.8f, 1.3f), leaves);
            }
        }

        static void BuildBodies(out AgesWaterWavesAsset waves)
        {
            new GameObject("Water Manager").AddComponent<AgesWaterManager>();
            waves = ScriptableObject.CreateInstance<AgesWaterWavesAsset>();
            waves.count = 18;
            waves.seed = 5;
            waves.minWavelength = 3f;
            waves.maxWavelength = 14f;
            waves.minAmplitude = 0.015f;
            waves.maxAmplitude = 0.2f;
            waves.windDegrees = 150f;
            waves.smallSteepness = 0.07f;
            waves.largeSteepness = 0.04f;
            waves.directionSpreadDegrees = 70f;
            AssetDatabase.CreateAsset(waves, Folder + "/WaterDemoWaves.asset");
            s_Waves = waves;
            var map = AssetDatabase.LoadAssetAtPath<AgesWaterHeightmap>(Folder + "/WaterDemoHeights.asset");

            var lake = new GameObject("Lake").AddComponent<AgesLake>();
            // Where the ground is above the water, the query takes the depth from the spline;
            // near zero there keeps full waves off the beach.
            lake.points.Clear();
            for (int i = 0; i < 12; ++i)
            {
                float a = -i * Mathf.PI * 2f / 12f;
                lake.points.Add(new WaterPoint { position = new Vector3(Mathf.Cos(a) * 20.9f, 0f, 2f + Mathf.Sin(a) * 14.8f), depth = 0.05f });
            }
            var ring = Enumerable.Range(0, 12).Select(i => Island + new Vector3(Mathf.Cos(-i * Mathf.PI / 6f), 0f, Mathf.Sin(-i * Mathf.PI / 6f)) * 3.2f);
            lake.islands.Add(new WaterIsland { points = ring.ToArray() });
            lake.priority = 1;
            lake.heightmap = map;
            lake.waveFadeDepth = 3f;
            lake.waves = waves;

            var river = new GameObject("River").AddComponent<AgesRiver>();
            river.points.Clear();
            foreach (var p in RiverPath) river.points.Add(new WaterPoint { position = p, width = 9f, depth = 2.5f, velocity = 3f });
            river.heightmap = map;
            // The river has its own look: greener and murkier than the lake, with streaming ripples.
            var riverLook = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            riverLook.scattering = new Color(0.03f, 0.075f, 0.04f);
            riverLook.absorption = new Color(0.3f, 0.12f, 0.2f);
            riverLook.rippleStrength = 0.12f;
            riverLook.flowStretch = 3f;
            AssetDatabase.CreateAsset(riverLook, Folder + "/WaterDemoRiverLook.asset");
            river.materialProfile = riverLook;
        }

        static void Light(AgesBuoyancy b, float damping, float damping2)
        {
            b.settings.damping = damping;
            b.settings.damping2 = damping2;
            b.settings.drag = true; // linear and angular water drag, off by default
        }

        static WaterDemo.Floater[] BuildFloaters()
        {
            var list = new List<WaterDemo.Floater>();
            void Add(GameObject go, float at, float expected, string label)
            {
                var f = new WaterDemo.Floater { go = go, enterAt = at, expectedSubmerged = expected };
                if (label != null) f.label = Text(label, 0.085f);
                list.Add(f);
            }

            // Boxes of rising density: each should sit that deep; the last one sinks.
            var densities = new[] { 250f, 550f, 850f, 1600f };
            var colors = new[] { new Color(0.86f, 0.66f, 0.35f), new Color(0.65f, 0.38f, 0.16f), new Color(0.55f, 0.1f, 0.08f), new Color(0.25f, 0.27f, 0.3f) };
            for (int i = 0; i < densities.Length; ++i)
            {
                const float Side = 1.5f;
                var box = Shape(PrimitiveType.Cube, "Box " + densities[i], new Vector3(-8f + i * 4.3f, 3.5f, -3f), Vector3.one * Side,
                                Lit("Box" + i, colors[i], 0.25f));
                box.transform.rotation = Quaternion.Euler(8f, 20f * i, 6f);
                Floating(box, densities[i] * Side * Side * Side, BuoyancyMode.BoxColliders);
                Add(box, 1f + i * 1.8f, Mathf.Min(densities[i] / 1000f, 1f), densities[i] + " kg/m³");
            }

            var wood = Lit("Raft", new Color(0.5f, 0.33f, 0.18f));
            var raft = new GameObject("Raft");
            raft.transform.position = new Vector3(9f, 1f, 3f);
            for (int i = 0; i < 6; ++i)
                Shape(PrimitiveType.Cube, "Plank", new Vector3(0f, 0.2f, -1.25f + i * 0.5f), new Vector3(4.2f, 0.3f, 0.45f), wood, raft.transform);
            Shape(PrimitiveType.Cylinder, "Mast", new Vector3(0f, 1.4f, 0f), new Vector3(0.14f, 1.1f, 0.14f), wood, raft.transform);
            Shape(PrimitiveType.Cube, "Flag", new Vector3(0.45f, 2.2f, 0f), new Vector3(0.85f, 0.55f, 0.04f), Lit("Flag", new Color(0.9f, 0.75f, 0.1f)), raft.transform);
            var deck = Floating(raft, 160f, BuoyancyMode.Pontoons);
            raft.GetComponent<Rigidbody>().automaticCenterOfMass = false;
            raft.GetComponent<Rigidbody>().centerOfMass = Vector3.zero;
            // The default damping suits heavy vehicles: it resists rising only, so a light float would be left low.
            Light(deck, 200f, 20f);
            deck.pontoons = AgesBuoyancy.FourPontoons(new Vector3(1.8f, 0f, 1.2f), 0.9f);
            Add(raft, 0.2f, -1f, "raft, 4 pontoons");

            var red = Lit("Buoy", new Color(0.85f, 0.12f, 0.06f), 0.6f);
            var spots = new[] { new Vector3(-3f, 0.5f, 7f), new Vector3(4f, 0.5f, 10f), new Vector3(-13f, 0.5f, -1f) };
            for (int i = 0; i < spots.Length; ++i)
            {
                var buoy = Shape(PrimitiveType.Sphere, "Buoy " + i, spots[i], Vector3.one * 1.1f, red);
                var b = Floating(buoy, 45f, BuoyancyMode.Pontoons);
                b.pontoons = new[] { new Pontoon { position = Vector3.zero, radius = 0.55f } };
                Light(b, 50f, 5f);
                Add(buoy, 0f, -1f, null);
            }

            var crate = Lit("Crate", new Color(0.95f, 0.5f, 0.05f));
            for (int i = 0; i < 4; ++i)
            {
                var box = Shape(PrimitiveType.Cube, "River crate " + i, new Vector3(22.5f, 0.8f, 34f), Vector3.one * 1.2f, crate);
                Floating(box, 400f * 1.728f, BuoyancyMode.BoxColliders);
                Add(box, 0.5f + i * 5f, -1f, null);
            }
            return list.ToArray();
        }
    }
}
