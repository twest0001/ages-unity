// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): kernel gate, validator, graph diagnostics, image checks, stills and video frames
// under Library/TexgraphDemo/.   -executeMethod Ages.Texgraph.Demo.TexgraphDemoRun.Run
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Texgraph.Editor;
using Ages.Texgraph.Tests;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Texgraph.Demo
{
    public static class TexgraphDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const string Folder = "Assets/AgesTexgraphDemo/";
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else { _failures++; Debug.LogError($"AGES-FAIL {name} | {detail}"); }
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Kernels();
                Check("texgraph.validator", TextureGraphValidation.RunChecks() == 0, "kernels, invert, grayscale, checker, blend modes, time slicing");
                Record();
            }
            catch (Exception e) { Check("texgraph.demo", false, e.ToString()); }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE texgraph | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static bool Compiles(ComputeShader shader, int kernel)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                new object[] { shader, kernel, new string[0], GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
            foreach (var message in info.Messages ?? new ShaderMessage[0])
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    Debug.LogError($"{shader.name}: {message.message} {message.file}:{message.line}");
            return info.ShaderData != null && info.ShaderData.Length > 0;
        }

        static void Kernels()
        {
            // The gate must be able to fail.
            const string broken = Folder + "BrokenGate.compute";
            File.WriteAllText(broken, "#pragma kernel K\n[numthreads(1,1,1)] void K() { undefined_thing = 1; }\n");
            AssetDatabase.ImportAsset(broken, ImportAssetOptions.ForceSynchronousImport);
            Check("texgraph.kernel_gate_can_fail", !Compiles(AssetDatabase.LoadAssetAtPath<ComputeShader>(broken), 0), "broken kernel rejected");
            AssetDatabase.DeleteAsset(broken);

            int compiled = 0, bad = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:ComputeShader", new[] { "Packages/com.twest.ages.texgraph/Shaders" }))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                int count = File.ReadAllLines(path).Count(l => l.StartsWith("#pragma kernel "));
                for (int k = 0; k < count; k++)
                {
                    compiled++;
                    if (Compiles(shader, k)) continue;
                    bad++;
                    Debug.LogError($"kernel failed: {path} #{k}");
                }
            }
            Check("texgraph.kernels", bad == 0 && compiled >= 32, $"{compiled} kernels compiled for Vulkan, {bad} failed");
        }

        // ---- graphs ----------------------------------------------------------------------------------------------

        static TextureGraphNode Node(TextureGraphAsset a, int id, string op, params TextureGraphPinSetting[] pins)
        {
            var n = new TextureGraphNode { id = id, op = op };
            n.pins.AddRange(pins);
            a.nodes.Add(n);
            return n;
        }

        static TextureGraphPinSetting Value(string key, float x, float y = 0, float z = 0, float w = 0) =>
            new TextureGraphPinSetting { key = key, value = new Vector4(x, y, z, w) };

        static TextureGraphPinSetting Link(string key, int source) =>
            new TextureGraphPinSetting { key = key, bind = TextureGraphBind.Node, source = source };

        static TextureGraphPinSetting Param(string key, string parameter) =>
            new TextureGraphPinSetting { key = key, bind = TextureGraphBind.Parameter, parameter = parameter };

        static TextureGraphPinSetting Ramp(params (float t, Color c)[] keys)
        {
            var g = new Gradient();
            g.SetKeys(keys.Select(k => new GradientColorKey(k.c, k.t)).ToArray(),
                      new[] { new GradientAlphaKey(1, 0), new GradientAlphaKey(1, 1) });
            return new TextureGraphPinSetting { key = "ramp", gradient = g };
        }

        static void AddParam(TextureGraphAsset a, string name, int type, Vector4 value, float min, float max) =>
            a.parameters.Add(new TextureGraphParameter { name = name, type = type, value = value, min = min, max = max });

        static TextureGraphAsset Save(TextureGraphAsset a, string name)
        {
            AssetDatabase.CreateAsset(a, Folder + name + ".asset");
            return a;
        }

        static TextureGraphAsset BrickWall()
        {
            var a = ScriptableObject.CreateInstance<TextureGraphAsset>();
            AddParam(a, "Mortar", AgesTexgraphH.AGES_TG_TYPE_FLOAT, new Vector4(0.06f, 0, 0, 0), 0.01f, 0.2f);
            AddParam(a, "Relief", AgesTexgraphH.AGES_TG_TYPE_FLOAT, new Vector4(6f, 0, 0, 0), 0f, 20f);
            Node(a, 1, "ages.tg.bricks", Value("tiles", 14, 24), Param("gap", "Mortar"), Value("bevel", 0.18f));
            Node(a, 2, "ages.tg.noise", Value("noise", 1), Value("scale", 30, 18), Value("octaves", 5));
            Node(a, 3, "ages.tg.blend", Link("background", 1), Link("foreground", 2), Value("mode", 3), Value("opacity", 0.4f));
            Node(a, 4, "ages.tg.gradient_map", Link("x", 3), Ramp((0f, new Color(0.30f, 0.29f, 0.27f)), (0.25f, new Color(0.40f, 0.12f, 0.07f)),
                                                                  (0.7f, new Color(0.66f, 0.30f, 0.17f)), (1f, new Color(0.78f, 0.42f, 0.26f))));
            Node(a, 5, "ages.tg.normal_from_height", Link("height", 3), Param("strength", "Relief"));
            a.outputs.Add(new TextureGraphOutput { name = "BaseColor", node = 4 });
            a.outputs.Add(new TextureGraphOutput { name = "Normal", node = 5, sRGB = false, normalMap = true });
            a.outputs.Add(new TextureGraphOutput { name = "Height", node = 3, sRGB = false });
            return Save(a, "BrickWall");
        }

        static TextureGraphAsset Marble()
        {
            var a = ScriptableObject.CreateInstance<TextureGraphAsset>();
            AddParam(a, "Drift", AgesTexgraphH.AGES_TG_TYPE_FLOAT2, Vector4.zero, 0, 0);
            AddParam(a, "Swirl", AgesTexgraphH.AGES_TG_TYPE_FLOAT, new Vector4(3f, 0, 0, 0), 0f, 20f);
            Node(a, 1, "ages.tg.noise", Value("noise", 1), Value("scale", 4, 4), Value("octaves", 6), Param("offset", "Drift"));
            Node(a, 2, "ages.tg.noise", Value("noise", 1), Value("scale", 9, 9), Value("octaves", 3), Value("seed", 7));
            Node(a, 3, "ages.tg.warp", Link("x", 1), Link("mask", 2), Param("intensity", "Swirl"));
            Node(a, 4, "ages.tg.gradient_map", Link("x", 3), Ramp((0f, new Color(0.04f, 0.07f, 0.16f)), (0.45f, new Color(0.10f, 0.22f, 0.45f)),
                                                                  (0.6f, new Color(0.85f, 0.88f, 0.92f)), (1f, new Color(0.97f, 0.97f, 0.98f))));
            Node(a, 5, "ages.tg.normal_from_height", Link("height", 3), Value("strength", 3));
            a.outputs.Add(new TextureGraphOutput { name = "BaseColor", node = 4 });
            a.outputs.Add(new TextureGraphOutput { name = "Normal", node = 5, sRGB = false, normalMap = true });
            a.outputs.Add(new TextureGraphOutput { name = "Height", node = 3, sRGB = false });
            return Save(a, "Marble");
        }

        static TextureGraphAsset Floor()
        {
            var a = ScriptableObject.CreateInstance<TextureGraphAsset>();
            Node(a, 1, "ages.tg.checker", Value("tiles", 10, 10), Value("color_a", 0.16f, 0.17f, 0.2f, 1), Value("color_b", 0.34f, 0.35f, 0.38f, 1));
            Node(a, 2, "ages.tg.noise", Value("noise", 1), Value("scale", 64, 64), Value("octaves", 3));
            Node(a, 3, "ages.tg.blend", Link("background", 1), Link("foreground", 2), Value("mode", 3), Value("opacity", 0.45f));
            a.outputs.Add(new TextureGraphOutput { name = "BaseColor", node = 3 });
            return Save(a, "Floor");
        }

        // ---- scene -----------------------------------------------------------------------------------------------

        static Material Lit(string name, Color color, float smoothness, bool normal)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            if (normal) { m.EnableKeyword("_NORMALMAP"); m.SetFloat("_BumpScale", 1f); }
            AssetDatabase.CreateAsset(m, Folder + name + ".mat");
            return m;
        }

        static Material Unlit(string name)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Unlit")) { name = name };
            AssetDatabase.CreateAsset(m, Folder + name + ".mat");
            return m;
        }

        static GameObject Solid(PrimitiveType type, string name, Vector3 position, Vector3 scale, Quaternion rotation, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetPositionAndRotation(position, rotation);
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        static AgesTextureGraph Bind(GameObject go, TextureGraphAsset graph, bool normal)
        {
            TextureGraphEditorKernels.Collect(graph);
            var c = go.AddComponent<AgesTextureGraph>();
            c.graph = graph;
            c.targetRenderer = go.GetComponent<Renderer>();
            c.targets = new List<AgesTextureGraph.Target> { new AgesTextureGraph.Target { output = "BaseColor", property = "_BaseMap" } };
            if (normal) c.targets.Add(new AgesTextureGraph.Target { output = "Normal", property = "_BumpMap" });
            c.Rebuild();
            return c;
        }

        static void Pump(AgesTextureGraph c) => typeof(AgesTextureGraph).GetMethod("Update", BindingFlags.Instance | BindingFlags.NonPublic).Invoke(c, null);

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.ForwardPlus;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var s = new SerializedObject(asset);
            var list = s.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            s.FindProperty("m_DefaultRendererIndex").intValue = 0;
            s.FindProperty("m_MainLightShadowsSupported").boolValue = true;
            s.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            s.FindProperty("m_ShadowCascadeCount").intValue = 4;
            s.FindProperty("m_ShadowDistance").floatValue = 22f;
            s.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.1f, 0.25f, 0.5f);
            s.FindProperty("m_SoftShadowsSupported").boolValue = true;
            s.FindProperty("m_SoftShadowQuality").intValue = 3;
            s.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            return asset;
        }

        static RenderTexture _target;
        static Texture2D _pixels;

        static void Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = _target };
            RenderPipeline.SubmitRenderRequest(camera, request);
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        static Color[] Read(RenderTexture rt)
        {
            var read = new Texture2D(rt.width, rt.height, TextureFormat.RGBAFloat, false, true);
            RenderTexture.active = rt;
            read.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            RenderTexture.active = null;
            var pixels = read.GetPixels();
            Object.DestroyImmediate(read);
            return pixels;
        }

        static double Hash(Color[] p)
        {
            double h = 0;
            for (int i = 0; i < p.Length; i += 13) h = (h * 31 + p[i].r * 255 + p[i].g * 7) % 1000003.0;
            return h;
        }

        static float StdDev(Color[] p)
        {
            double sum = 0, sq = 0;
            for (int i = 0; i < p.Length; i += 11) { float v = p[i].r; sum += v; sq += v * v; }
            int n = (p.Length + 10) / 11;
            return (float)Math.Sqrt(Math.Max(0, sq / n - (sum / n) * (sum / n)));
        }

        static void Record()
        {
            var asset = Pipeline();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

            var wall = BrickWall();
            var marble = Marble();
            var floor = Floor();
            foreach (var g in new[] { wall, marble, floor })
            {
                var problems = TextureGraphValidateAll.Diagnose(g);
                Check("texgraph.diagnose." + g.name, problems.Count == 0, problems.Count == 0 ? "no diagnostics" : string.Join("; ", problems));
            }

            AssetDatabase.SaveAssets();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            wall = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(Folder + "BrickWall.asset");
            marble = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(Folder + "Marble.asset");
            floor = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(Folder + "Floor.asset");
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.36f, 0.42f, 0.52f);
            RenderSettings.ambientEquatorColor = new Color(0.24f, 0.24f, 0.26f);
            RenderSettings.ambientGroundColor = new Color(0.10f, 0.10f, 0.11f);
            RenderSettings.skybox = null;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(38f, 28f, 0f);
            sun.intensity = 2.4f;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;
            sun.shadowBias = 0.02f; sun.shadowNormalBias = 0.4f;

            var floorGo = Solid(PrimitiveType.Plane, "Floor", Vector3.zero, new Vector3(1.4f, 1f, 1f), Quaternion.identity, Lit("Floor", Color.white, 0.35f, false));
            var wallGo = Solid(PrimitiveType.Quad, "Wall", new Vector3(0f, 2.6f, 3.2f), new Vector3(10f, 5.2f, 1f), Quaternion.identity, Lit("Wall", Color.white, 0.12f, true));
            var sphereGo = Solid(PrimitiveType.Sphere, "Marble", new Vector3(-1.3f, 1.1f, 0.4f), Vector3.one * 2.2f, Quaternion.Euler(0, 40, 0), Lit("Marble", Color.white, 0.75f, true));
            Solid(PrimitiveType.Cube, "Plinth", new Vector3(2.4f, 0.5f, 0.6f), new Vector3(1.6f, 1f, 1.6f), Quaternion.Euler(0, 20, 0), Lit("Plinth", new Color(0.7f, 0.7f, 0.72f), 0.3f, false));
            // A brick-faced block on the plinth: the same graph output on a second surface.
            var block = Solid(PrimitiveType.Cube, "BrickBlock", new Vector3(2.4f, 1.7f, 0.6f), new Vector3(1.3f, 1.4f, 1.3f), Quaternion.Euler(0, 20, 0), Lit("Block", Color.white, 0.12f, true));

            var wallC = Bind(wallGo, wall, true);
            var marbleC = Bind(sphereGo, marble, true);
            var floorC = Bind(floorGo, floor, false);
            var blockC = Bind(block, wall, true);

            var panels = new List<(Material m, AgesTextureGraph c, string output)>();
            string[] outputs = { "Height", "Normal", "Height" };
            AgesTextureGraph[] sources = { wallC, wallC, marbleC };
            for (int i = 0; i < 3; i++)
            {
                var m = Unlit("Panel" + i);
                Solid(PrimitiveType.Quad, "Panel" + i, new Vector3(-1.9f + i * 1.45f, 0.62f, -2.6f), new Vector3(1.25f, 1.25f, 1f), Quaternion.Euler(22f, 0, 0), m);
                panels.Add((m, sources[i], outputs[i]));
            }

            var camObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = camObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0f, 2.5f, -8.2f);
            camera.transform.LookAt(new Vector3(0f, 1.6f, 1f));
            camera.fieldOfView = 44f;
            camera.nearClipPlane = 0.1f; camera.farClipPlane = 60f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.05f, 0.06f, 0.08f);
            var extra = camera.GetUniversalAdditionalCameraData();
            extra.renderPostProcessing = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/TexgraphDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);

            void Step(float t)
            {
                wallC.SetParameter("Mortar", new Vector4(0.065f + 0.05f * Mathf.Sin(t * 0.55f), 0, 0, 0));
                blockC.SetParameter("Mortar", new Vector4(0.065f + 0.05f * Mathf.Sin(t * 0.55f), 0, 0, 0));
                wallC.SetParameter("Relief", new Vector4(7f + 5f * Mathf.Sin(t * 0.8f), 0, 0, 0));
                blockC.SetParameter("Relief", new Vector4(7f + 5f * Mathf.Sin(t * 0.8f), 0, 0, 0));
                marbleC.SetParameter("Drift", new Vector4(t * 0.06f, t * 0.035f, 0, 0));
                marbleC.SetParameter("Swirl", new Vector4(3.5f + 3f * Mathf.Sin(t * 0.5f), 0, 0, 0));
                foreach (var c in new[] { floorC, wallC, blockC, marbleC }) Pump(c);
                foreach (var p in panels) p.m.SetTexture("_BaseMap", p.c.Output(p.output));
            }

            // Image checks: the graphs produce real, parameter-dependent pixels.
            Step(0f);
            var h0 = Read(wallC.Output("Height"));
            var n0 = Read(wallC.Output("Normal"));
            var m0 = Read(marbleC.Output("BaseColor"));
            var f0 = Read(floorC.Output("BaseColor"));
            Check("texgraph.wall_height_has_structure", StdDev(h0) > 0.08f, $"stddev {StdDev(h0):0.000}");
            Check("texgraph.wall_normal_is_a_normal_map", n0[n0.Length / 2].b > 0.5f && StdDev(n0) > 0.003f, $"centre {n0[n0.Length / 2]}, stddev {StdDev(n0):0.000}");
            Check("texgraph.marble_has_veins", StdDev(m0) > 0.06f, $"stddev {StdDev(m0):0.000}");
            Check("texgraph.floor_checker", StdDev(f0) > 0.04f, $"stddev {StdDev(f0):0.000}");
            Step(4f);
            var h1 = Read(wallC.Output("Height"));
            var m1 = Read(marbleC.Output("BaseColor"));
            Check("texgraph.parameter_changes_pixels", Hash(h0) != Hash(h1) && Hash(m0) != Hash(m1), $"wall {Hash(h0):0.0} -> {Hash(h1):0.0}, marble {Hash(m0):0.0} -> {Hash(m1):0.0}");
            Step(0f);
            Check("texgraph.same_parameters_same_pixels", Hash(Read(wallC.Output("Height"))) == Hash(h0), "t=0 reproduces");

            for (int f = 0; f < 6; f++) { Step(0f); Render(camera); }
            double sum = 0;
            var raw = _pixels.GetRawTextureData<byte>();
            for (int i = 0; i < raw.Length; i += 7) sum += raw[i];
            Check("texgraph.frame_is_lit", sum / (raw.Length / 7) > 25, $"mean {sum / (raw.Length / 7):0.0}");

            float[] stillTimes = { 0f, 6f, 12f, 18f, 23.5f };
            for (int i = 0; i < stillTimes.Length; i++)
            {
                Step(stillTimes[i]); Render(camera); Step(stillTimes[i]); Render(camera);
                File.WriteAllBytes($"{output}/stills/still_{i}.png", _pixels.EncodeToPNG());
            }
            for (int f = 0; f < Fps * Seconds; f++)
            {
                Step(f / (float)Fps);
                Render(camera);
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
            }
            Check("texgraph.video_frames", Directory.GetFiles(output + "/video").Length == Fps * Seconds, $"{Fps * Seconds} frames");
        }
    }
}
