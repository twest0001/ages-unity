// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using Ages.Sdf;
using Ages.Sdf.Rendering;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Samples.DistanceFields
{
    /// <summary>
    /// The batch acceptance run (bindings, validator, shader kernels, GPU field
    /// against CPU queries) and the approval video's frames:
    ///   -executeMethod Ages.Samples.DistanceFields.SdfDemo.Acceptance -videoDir &lt;dir&gt; -stillsDir &lt;dir&gt; (no -quit)
    /// </summary>
    public static unsafe class SdfDemo
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 33;
        const float FieldFrom = 12f, QueriesFrom = 22f;
        static readonly float[] Stills = { 2f, 8f, 15.5f, 19.5f, 25f, 30f };
        const string Temp = "Assets/_SdfDemoTemp";

        public static void Acceptance()
        {
            int failed = 0;
            try
            {
                string videoDir = Argument("-videoDir"), stillsDir = Argument("-stillsDir");
                ShaderUtil.allowAsyncCompilation = false;

                var layout = Ages.EditorTools.BindingLayoutCheck.Check();
                bool bound = layout.Problems.Count == 0 && layout.Structs > 0;
                failed += Report("sdf-bindings-layout", bound,
                    $"{layout.Headers} headers, {layout.Structs} structs, {layout.Fields} fields {string.Join(" / ", layout.Problems)}");
                failed += Ages.Sdf.Tests.Validate.RunChecks();
                failed += Kernels();
                failed += Render(videoDir, stillsDir);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                failed++;
            }
            Debug.Log($"AGES-INFO sdf acceptance done, {failed} failed");
            EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        static string Argument(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, name);
            if (at < 0) throw new ArgumentException(name + " <dir> is required");
            Directory.CreateDirectory(args[at + 1]);
            return args[at + 1];
        }

        static int Report(string name, bool ok, string detail)
        {
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} {name} | {detail}");
            return ok ? 0 : 1;
        }

        // GetComputeShaderMessages can return nothing for a broken kernel: compile each one and require bytecode.
        static int Kernels()
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            if (compile == null) return Report("sdf-kernels", false, "ShaderUtil.CompileComputeShaderVariant is gone");
            const string shaders = "Packages/com.twest.ages.sdf/Shaders/Unity/";
            var files = new[]
            {
                shaders + "AgesSdfUpload.compute", shaders + "AgesSdfGlobal.compute", shaders + "AgesSdfDebug.compute",
                "Packages/com.twest.ages.sdf/Tests/Editor/SdfShadowCompile.compute",
            };
            var names = new[]
            {
                new[] { "AgesSdfUploadBricks", "AgesSdfWriteIndirection", "AgesSdfWritePageTable" },
                new[] { "AgesSdfCompositePages", "AgesSdfCoarseFromPages", "AgesSdfCoarsePropagate" },
                new[] { "AgesSdfDebugGlobal" },
                new[] { "AgesSdfShadowCompile" },
            };
            int total = 0, good = 0;
            for (int f = 0; f < files.Length; ++f)
            {
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(files[f]);
                for (int k = 0; k < names[f].Length; ++k)
                {
                    ++total;
                    if (shader == null || !shader.HasKernel(names[f][k]))
                    {
                        Debug.Log($"AGES-FAIL sdf-kernel {names[f][k]} | missing from {files[f]}");
                        continue;
                    }
                    var info = (ShaderData.VariantCompileInfo)compile.Invoke(null, new object[]
                        { shader, shader.FindKernel(names[f][k]), new string[0], GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
                    bool ok = info.ShaderData != null && info.ShaderData.Length > 0;
                    foreach (var m in info.Messages)
                        Debug.Log($"AGES-INFO sdf-kernel {names[f][k]} {m.severity} {m.file}:{m.line} {m.message}");
                    if (ok) ++good;
                    else Debug.Log($"AGES-FAIL sdf-kernel {names[f][k]}");
                }
            }
            return Report("sdf-kernels", good == total, $"{good} of {total} compile for Vulkan");
        }

        // ---- scene ------------------------------------------------------------

        static readonly Dictionary<Mesh, SdfMeshAsset> s_Assets = new Dictionary<Mesh, SdfMeshAsset>();

        static Material Paint(Color colour, float smoothness = 0.35f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", colour);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static Material Flat(Color colour)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            m.SetColor("_BaseColor", colour);
            return m;
        }

        static GameObject Shape(string name, Mesh mesh, Material material, Vector3 at)
        {
            var go = new GameObject(name);
            go.transform.position = at;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        static GameObject Occluder(string name, Mesh mesh, Material material, Vector3 at, bool moves = false)
        {
            if (!s_Assets.TryGetValue(mesh, out var asset))
            {
                asset = ScriptableObject.CreateInstance<SdfMeshAsset>();
                asset.name = mesh.name;
                asset.SetBake(Ages.Sdf.Tests.Validate.Bake(mesh), default);
                s_Assets.Add(mesh, asset);
            }
            var go = Shape(name, mesh, material, at);
            var occluder = go.AddComponent<SdfOccluder>();
            occluder.isStatic = !moves;
            occluder.Asset = asset;
            return go;
        }

        static Mesh Primitive(PrimitiveType type, Vector3 size)
        {
            var go = GameObject.CreatePrimitive(type);
            var source = go.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(go);
            var mesh = new Mesh { name = type + " " + size };
            var v = source.vertices;
            for (int i = 0; i < v.Length; ++i) v[i] = Vector3.Scale(v[i], size);
            mesh.vertices = v;
            mesh.triangles = source.triangles;
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }

        // A tube around a closed curve.
        static Mesh Tube(string name, Func<float, Vector3> curve, float radius, int along, int around)
        {
            var vertices = new Vector3[along * around];
            var triangles = new int[along * around * 6];
            var side = Vector3.zero;
            for (int i = 0; i < along; ++i)
            {
                float t = i / (float)along;
                var p = curve(t);
                var forward = (curve(t + 0.001f) - p).normalized;
                var out_ = p.sqrMagnitude > 1e-6f ? p.normalized : Vector3.up;
                side = Vector3.Cross(forward, out_).normalized;
                var up = Vector3.Cross(side, forward);
                for (int j = 0; j < around; ++j)
                {
                    float a = j * Mathf.PI * 2f / around;
                    vertices[i * around + j] = p + (side * Mathf.Cos(a) + up * Mathf.Sin(a)) * radius;
                }
            }
            int n = 0;
            for (int i = 0; i < along; ++i)
                for (int j = 0; j < around; ++j)
                {
                    int a = i * around + j, b = i * around + (j + 1) % around;
                    int c = (i + 1) % along * around + j, d = (i + 1) % along * around + (j + 1) % around;
                    triangles[n++] = a; triangles[n++] = c; triangles[n++] = b;
                    triangles[n++] = b; triangles[n++] = c; triangles[n++] = d;
                }
            // Outward front faces: flip when the enclosed volume comes out negative.
            double volume = 0;
            for (int i = 0; i < triangles.Length; i += 3)
                volume += Vector3.Dot(vertices[triangles[i]], Vector3.Cross(vertices[triangles[i + 1]], vertices[triangles[i + 2]]));
            if (volume < 0) Array.Reverse(triangles);
            var mesh = new Mesh { name = name, vertices = vertices, triangles = triangles };
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }

        static Vector3 Circle(float t, float r) => new Vector3(Mathf.Cos(t * 2f * Mathf.PI) * r, 0, Mathf.Sin(t * 2f * Mathf.PI) * r);

        static Vector3 Knot(float t)
        {
            float a = t * 2f * Mathf.PI;
            float r = 0.75f + 0.32f * Mathf.Cos(3f * a);
            return new Vector3(r * Mathf.Cos(2f * a), 0.34f * Mathf.Sin(3f * a), r * Mathf.Sin(2f * a));
        }

        sealed class Scene_
        {
            public Camera camera;
            public SdfWorld world;
            public Transform knot, orbiter, ring, block, probe, emitter;
            public Material floor;
            public GameObject queries;
            public Transform shell, nearest;
            public LineRenderer toNearest;
            public readonly List<LineRenderer> rays = new List<LineRenderer>();
            public readonly List<Transform> hits = new List<Transform>();
        }

        const float SphereRadius = 0.7f;
        static readonly Vector3 SphereAt = new Vector3(2.6f, SphereRadius, 1.2f);
        static readonly Vector3 BoxAt = new Vector3(-3.1f, 0.5f, -0.6f);

        static Scene_ Build()
        {
            var s = new Scene_();
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects);
            var sun = Object.FindAnyObjectByType<Light>();
            sun.transform.rotation = Quaternion.Euler(48f, -32f, 0f);
            sun.shadows = LightShadows.Soft;
            sun.intensity = 1.25f;
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.28f, 0.31f, 0.38f);

            s.world = new GameObject("Distance Field World").AddComponent<SdfWorld>();

            s.floor = new Material(Shader.Find("AGES/Samples/Distance Field Floor"));
            Shape("Floor", Primitive(PrimitiveType.Cube, new Vector3(30f, 0.2f, 30f)), s.floor, new Vector3(0, -0.1f, 0));

            var stone = Paint(new Color(0.72f, 0.7f, 0.66f));
            var pillar = Primitive(PrimitiveType.Cylinder, new Vector3(0.55f, 1.1f, 0.55f));
            Occluder("Pillar L", pillar, stone, new Vector3(-2.4f, 1.1f, 2.4f));
            Occluder("Pillar R", pillar, stone, new Vector3(-0.4f, 1.1f, 2.4f));
            Occluder("Beam", Primitive(PrimitiveType.Cube, new Vector3(2.9f, 0.35f, 0.6f)), stone, new Vector3(-1.4f, 2.37f, 2.4f));
            Occluder("Sphere", Primitive(PrimitiveType.Sphere, Vector3.one * (2f * SphereRadius)), Paint(new Color(0.85f, 0.25f, 0.2f), 0.6f), SphereAt);
            Occluder("Box", Primitive(PrimitiveType.Cube, Vector3.one), Paint(new Color(0.25f, 0.6f, 0.35f)), BoxAt);
            Occluder("Box small", Primitive(PrimitiveType.Cube, Vector3.one * 0.55f), Paint(new Color(0.25f, 0.6f, 0.35f)),
                     BoxAt + new Vector3(0.05f, 0.775f, 0.05f)).transform.rotation = Quaternion.Euler(0, 30, 0);

            var gold = Paint(new Color(0.95f, 0.68f, 0.18f), 0.65f);
            s.knot = Occluder("Knot", Tube("Torus knot", Knot, 0.2f, 240, 20), gold, new Vector3(0.1f, 1.15f, 0f), true).transform;
            s.orbiter = Occluder("Orbiter", Primitive(PrimitiveType.Sphere, Vector3.one * 0.7f),
                                 Paint(new Color(0.2f, 0.45f, 0.95f), 0.6f), new Vector3(0, 0.4f, -2f), true).transform;
            s.ring = Occluder("Ring", Tube("Ring", t => Circle(t, 0.8f), 0.18f, 96, 20),
                              Paint(new Color(0.7f, 0.35f, 0.85f), 0.55f), new Vector3(3f, 1f, -1.3f), true).transform;
            s.block = Occluder("Capsule", Primitive(PrimitiveType.Capsule, new Vector3(0.6f, 0.6f, 0.6f)),
                               Paint(new Color(0.15f, 0.75f, 0.75f)), new Vector3(-2f, 0.6f, -2.2f), true).transform;

            s.camera = Camera.main;
            s.camera.transform.position = new Vector3(0.2f, 5.4f, -8.2f);
            s.camera.transform.LookAt(new Vector3(0f, 0.55f, 0.1f));
            s.camera.fieldOfView = 44f;
            s.camera.nearClipPlane = 0.1f;
            s.camera.farClipPlane = 80f;
            s.camera.clearFlags = CameraClearFlags.SolidColor;
            s.camera.backgroundColor = new Color(0.05f, 0.065f, 0.095f);
            var data = s.camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            BuildQueries(s);
            return s;
        }

        static void BuildQueries(Scene_ s)
        {
            // Drawn only: none of these is in the distance field.
            s.queries = new GameObject("Queries");
            var white = Flat(Color.white);
            var yellow = Flat(new Color(1f, 0.85f, 0.15f));
            var red = Flat(new Color(1f, 0.25f, 0.2f));
            var sphere = Primitive(PrimitiveType.Sphere, Vector3.one);
            Transform Dot(string name, Material m, float size)
            {
                var t = Shape(name, sphere, m, Vector3.zero).transform;
                t.localScale = Vector3.one * size;
                t.SetParent(s.queries.transform, true);
                t.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
                return t;
            }
            LineRenderer Line(string name, Material m, float width)
            {
                var line = new GameObject(name).AddComponent<LineRenderer>();
                line.transform.SetParent(s.queries.transform, true);
                line.sharedMaterial = m;
                line.widthMultiplier = width;
                line.shadowCastingMode = ShadowCastingMode.Off;
                return line;
            }
            s.probe = Dot("Probe", white, 0.16f);
            s.nearest = Dot("Nearest", yellow, 0.14f);
            s.emitter = Dot("Emitter", red, 0.2f);
            s.toNearest = Line("To nearest", yellow, 0.04f);
            // The sphere of the returned distance, drawn as three great circles.
            s.shell = new GameObject("Shell").transform;
            s.shell.SetParent(s.queries.transform, true);
            for (int axis = 0; axis < 3; ++axis)
            {
                var circle = Line("Shell circle", yellow, 0.015f);
                circle.useWorldSpace = false;
                circle.transform.SetParent(s.shell, false);
                circle.loop = true;
                circle.positionCount = 64;
                for (int i = 0; i < 64; ++i)
                {
                    var p = Circle(i / 64f, 1f);
                    circle.SetPosition(i, axis == 0 ? p : axis == 1 ? new Vector3(p.x, p.z, 0) : new Vector3(0, p.x, p.z));
                }
            }
            for (int i = 0; i < 48; ++i)
            {
                s.rays.Add(Line("Ray", red, 0.012f));
                s.hits.Add(Dot("Hit", white, 0.075f));
            }
            s.queries.SetActive(false);
        }

        static void Animate(Scene_ s, float t)
        {
            s.knot.rotation = Quaternion.Euler(18f * Mathf.Sin(t * 0.5f), t * 28f, 12f);
            s.knot.position = new Vector3(0.1f, 1.15f + 0.18f * Mathf.Sin(t * 0.9f), 0f);
            float a = t * 0.62f - 1.2f;
            s.orbiter.position = new Vector3(2.5f * Mathf.Cos(a), 0.45f + 0.35f * Mathf.Abs(Mathf.Sin(t * 2.1f)), 2.1f * Mathf.Sin(a));
            s.ring.position = new Vector3(2.9f + 0.7f * Mathf.Sin(t * 0.55f), 1f, -1.3f);
            s.ring.rotation = Quaternion.Euler(90f, t * 45f, 0f);
            s.block.position = new Vector3(-1.4f + 1.5f * Mathf.Sin(t * 0.47f), 0.6f, -2.2f);
        }

        // Returns the distance the probe got, or a negative number without one.
        static float Query(Scene_ s, float t, ref int hits, ref int cast)
        {
            float u = t - QueriesFrom;
            var probe = new Vector3(-3.4f + 0.62f * u, 1.25f + 0.55f * Mathf.Sin(u * 1.3f), -1.3f + 1.4f * Mathf.Sin(u * 0.65f));
            s.probe.position = probe;
            bool found = s.world.TryDistance(probe, 4f, out var r);
            s.nearest.gameObject.SetActive(found);
            s.shell.gameObject.SetActive(found);
            s.toNearest.enabled = found;
            if (found)
            {
                var g = new Vector3(r.gradient[0], r.gradient[1], r.gradient[2]).normalized;
                var near = probe - g * r.distance;
                s.nearest.position = near;
                s.shell.position = probe;
                s.shell.localScale = Vector3.one * Mathf.Abs(r.distance);
                s.toNearest.positionCount = 2;
                s.toNearest.SetPosition(0, probe);
                s.toNearest.SetPosition(1, near);
            }

            var origin = new Vector3(1.4f, 0.55f, -0.9f);
            s.emitter.position = origin;
            for (int i = 0; i < s.rays.Count; ++i)
            {
                float angle = (i / (float)s.rays.Count) * Mathf.PI * 2f + u * 0.12f;
                var direction = new Vector3(Mathf.Cos(angle), 0f, Mathf.Sin(angle));
                bool hit = s.world.Raycast(new Ray(origin, direction), 6f, out var h);
                var end = origin + direction * (hit ? h.t : 6f);
                s.rays[i].positionCount = 2;
                s.rays[i].SetPosition(0, origin);
                s.rays[i].SetPosition(1, end);
                s.hits[i].gameObject.SetActive(hit);
                s.hits[i].position = end;
                if (hit) hits++;
                cast++;
            }
            return found ? r.distance : -1f;
        }

        // ---- pipeline ---------------------------------------------------------

        static AgesSdfRendererFeature s_Feature;
        static RenderPipelineAsset s_Default, s_Quality;

        // A temporary copy of the project's pipeline with high shadow settings and the sdf feature.
        static void SetUpPipeline()
        {
            AssetDatabase.DeleteAsset(Temp);
            AssetDatabase.CreateFolder("Assets", Path.GetFileName(Temp));
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Temp + "/Renderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Temp + "/Pipeline.asset");
            var renderer = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Temp + "/Renderer.asset");
            var pipeline = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Temp + "/Pipeline.asset");

            renderer.rendererFeatures.Clear();
            renderer.postProcessData = AssetDatabase.LoadAssetAtPath<PostProcessData>(
                "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            s_Feature = ScriptableObject.CreateInstance<AgesSdfRendererFeature>();
            s_Feature.name = "AGES Distance Fields";
            // Camera-centred clipmaps of 2, 4, 8 and 16 m: the whole set stays within about 6 cm voxels.
            s_Feature.viewDistance = 16f;
            s_Feature.clipmapResolution = 252;
            AssetDatabase.AddObjectToAsset(s_Feature, renderer);
            renderer.rendererFeatures.Add(s_Feature);
            renderer.SetDirty();

            var so = new SerializedObject(pipeline);
            so.FindProperty("m_RendererDataList").arraySize = 1;
            so.FindProperty("m_RendererDataList").GetArrayElementAtIndex(0).objectReferenceValue = renderer;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_ShadowDistance").floatValue = 24f;
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();

            s_Default = GraphicsSettings.defaultRenderPipeline;
            s_Quality = QualitySettings.renderPipeline;
            GraphicsSettings.defaultRenderPipeline = pipeline;
            QualitySettings.renderPipeline = pipeline;
        }

        static void TearDownPipeline()
        {
            GraphicsSettings.defaultRenderPipeline = s_Default;
            QualitySettings.renderPipeline = s_Quality;
            AssetDatabase.DeleteAsset(Temp);
        }

        static void Capture(Camera camera, RenderTexture texture, Texture2D image)
        {
            var request = new RenderPipeline.StandardRequest { destination = texture };
            if (!RenderPipeline.SupportsRenderRequest(camera, request)) throw new InvalidOperationException("no render request");
            RenderPipeline.SubmitRenderRequest(camera, request);
            var active = RenderTexture.active;
            RenderTexture.active = texture;
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = active;
        }

        // ---- GPU field against CPU queries and analytic distances -------------

        static int CompareField(Scene_ s)
        {
            var points = new Vector4[64];
            var want = new float[64];
            var random = new System.Random(7);
            for (int i = 0; i < 64; ++i)
            {
                var d = new Vector3((float)random.NextDouble() - 0.5f, (float)random.NextDouble() * 0.5f,
                                    (float)random.NextDouble() - 0.5f).normalized;
                float off = 0.05f + 0.3f * (float)random.NextDouble();
                Vector3 p = i < 32 ? SphereAt + d * (SphereRadius + off)
                                   : BoxAt + new Vector3(-0.5f - off, (float)random.NextDouble() * 0.6f - 0.3f, (float)random.NextDouble() * 0.6f - 0.3f);
                points[i] = p;
                want[i] = off;
            }
            var material = new Material(Shader.Find("Hidden/AGES/Samples/Distance Field Probe"));
            material.SetVectorArray("_ProbePoints", points);
            var target = new RenderTexture(64, 1, 0, RenderTextureFormat.RFloat);
            var read = new Texture2D(64, 1, TextureFormat.RFloat, false, true);
            Graphics.Blit(Texture2D.blackTexture, target, material, 0);
            var active = RenderTexture.active;
            RenderTexture.active = target;
            read.ReadPixels(new Rect(0, 0, 64, 1), 0, 0);
            RenderTexture.active = active;
            var gpu = read.GetPixelData<float>(0);

            float gpuWorst = 0, cpuWorst = 0, gpuSum = 0;
            int missed = 0;
            for (int i = 0; i < 64; ++i)
            {
                float e = Mathf.Abs(gpu[i] - want[i]);
                gpuWorst = Mathf.Max(gpuWorst, e);
                gpuSum += e;
                if (!s.world.TryDistance(points[i], 4f, out var r)) missed++;
                else cpuWorst = Mathf.Max(cpuWorst, Mathf.Abs(r.distance - want[i]));
                if (e > 0.12f) Debug.Log($"AGES-INFO sdf-probe {i} at {(Vector3)points[i]} gpu {gpu[i]:0.000} want {want[i]:0.000}");
            }
            Object.DestroyImmediate(material);
            Object.DestroyImmediate(target);
            Object.DestroyImmediate(read);
            int failed = Report("sdf-gpu-field", gpuWorst < 0.12f, $"64 points beside a sphere and a box: worst {gpuWorst * 100:0.0} cm, mean {gpuSum / 64 * 100:0.0} cm off analytic");
            failed += Report("sdf-cpu-query", missed == 0 && cpuWorst < 0.06f, $"same points: worst {cpuWorst * 100:0.0} cm off analytic, {missed} without an answer");
            return failed;
        }

        // ---- run --------------------------------------------------------------

        static int Render(string dir, string stillsDir)
        {
            int failed = 0;
            SetUpPipeline();
            var texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var field = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            // Opening the demo scene unloads unreferenced objects.
            texture.hideFlags = image.hideFlags = field.hideFlags = HideFlags.HideAndDontSave;
            try
            {
                var s = Build();
                const float dt = 1f / Fps;

                void Frame(float t, ref int hits, ref int cast)
                {
                    Animate(s, t);
                    bool queries = t >= QueriesFrom;
                    s.queries.SetActive(queries);
                    s.floor.SetFloat("_Rings", queries ? 0.25f : 1f);
                    s.world.Sync();
                    if (queries) Query(s, t, ref hits, ref cast);

                    s_Feature.debugView = false;
                    Capture(s.camera, texture, image);

                    // The share of the screen, from the left, still showing the rendered scene.
                    float split = 1f;
                    if (t >= FieldFrom && t < QueriesFrom)
                    {
                        float u = t - FieldFrom;
                        split = u < 3f ? Mathf.SmoothStep(1f, 0.5f, u / 3f)
                              : u < 5f ? 0.5f
                              : u < 6.5f ? Mathf.SmoothStep(0.5f, 0f, (u - 5f) / 1.5f)
                              : u < 8.5f ? 0f
                              : Mathf.SmoothStep(0f, 1f, (u - 8.5f) / 1.5f);
                    }
                    if (split >= 1f) return;
                    s_Feature.debugView = true;
                    Capture(s.camera, texture, field);
                    int edge = Mathf.RoundToInt(split * Width);
                    var to = image.GetRawTextureData<byte>();
                    var from = field.GetRawTextureData<byte>();
                    for (int y = 0; y < Height; ++y)
                    {
                        int row = y * Width * 3;
                        for (int i = row + edge * 3; i < row + Width * 3; ++i) to[i] = from[i];
                        if (edge > 1 && edge < Width - 2)
                            for (int i = row + (edge - 2) * 3; i < row + (edge + 2) * 3; ++i) to[i] = 255;
                    }
                }

                int ignored = 0, ignoredToo = 0;
                // Warm up: streaming and the clipmaps fill over several frames.
                for (int i = 0; i < 40; i++) Frame(0f, ref ignored, ref ignoredToo);
                failed += CompareField(s);
                failed += Report("sdf-occluders", s.world.InstanceCount == 10, $"{s.world.InstanceCount} instances of {s.world.MeshCount} meshes");

                for (int i = 0; i < Stills.Length; ++i)
                {
                    for (int w = 24; w >= 0; --w) Frame(Stills[i] - w * dt, ref ignored, ref ignoredToo);
                    File.WriteAllBytes(Path.Combine(stillsDir, $"sdf-{i + 1}-{Stills[i]:00}s.png"), image.EncodeToPNG());
                }
                Debug.Log("AGES-INFO sdf stills written");

                int hits = 0, cast = 0;
                for (int i = 0; i < 20; i++) Frame(0f, ref ignored, ref ignoredToo);
                var clock = System.Diagnostics.Stopwatch.StartNew();
                for (int f = 0; f < Seconds * Fps; f++)
                {
                    Frame(f * dt, ref hits, ref cast);
                    File.WriteAllBytes(Path.Combine(dir, $"frame_{f:D5}.png"), image.EncodeToPNG());
                }
                failed += Report("sdf-demo", hits > cast / 10,
                    $"{Seconds * Fps} frames in {clock.Elapsed.TotalSeconds:0} s, {hits} of {cast} CPU rays hit");
            }
            finally
            {
                TearDownPipeline();
                foreach (var asset in s_Assets.Values) Object.DestroyImmediate(asset);
                s_Assets.Clear();
                AgesHost.DrainLog();
                Object.DestroyImmediate(texture);
                Object.DestroyImmediate(image);
                Object.DestroyImmediate(field);
            }
            return failed;
        }
    }
}
