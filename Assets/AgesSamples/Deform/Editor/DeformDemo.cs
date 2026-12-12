// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run: the edit-mode validator, then Play mode with four deformers,
// GPU readback checks, a native hot swap and the frames of the approval video.
//   AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.Deform.DeformDemo.Run
// Encode the frames with ffmpeg.
using System;
using System.IO;
using Ages.Deform;
using Ages.Deform.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Samples.Deform
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class DeformDemo
    {
        const string PendingKey = "Ages.Deform.Demo", Folder = "Assets/AgesDeformDemoTemp";
        const int Fps = 30, Width = 1920, Height = 1080, Frames = 24 * Fps, SwapAt = 14 * Fps, Bones = 12;

        static int s_Frame = -1, s_LastPlayerFrame = -1;
        static bool s_Failed;
        static string s_Out;
        static Camera s_Camera;
        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static RenderPipelineAsset s_OldPipeline;

        static MeshDeformer s_Wave;
        static SkinnedMeshRenderer s_Morph;
        static Transform[] s_Bones;
        static Mesh s_TubeMesh, s_MorphMesh, s_FlagMesh, s_LoopMesh;
        static Transform s_TubeRoot, s_Jelly, s_Plate, s_Flag, s_Loop;
        static TextMesh s_Banner;

        static int s_BadNormals;
        static float s_SkinError, s_NormalError, s_MorphError, s_WaveError, s_Lag, s_MaxStep, s_SwapStep;
        static Vector3[] s_LastJelly;

        public static void Run()
        {
            s_Failed = !Ages.Deform.Tests.DeformValidator.RunItems();
            if (s_Failed)
            {
                Exit(1);
                return;
            }
            AssetDatabase.CreateFolder("Assets", "AgesDeformDemoTemp");
            foreach (var (name, graph) in new[]
            {
                ("skin", DeformTemplates.LinearBlendSkin()), ("morph", DeformGraphs.Morph()),
                ("wave", DeformGraphs.Wave()), ("jiggle", DeformGraphs.Jiggle()), ("loop", DeformGraphs.Loop()),
            })
            {
                AssetDatabase.CreateFolder(Folder, name);
                AssetDatabase.CreateAsset(graph, $"{Folder}/{name}/{name}Graph.asset");
                var program = DeformCooker.Cook(graph);
                bool ok = program != null;
                if (ok)
                    foreach (var shader in program.kernels)
                        ok &= Ages.Deform.Tests.DeformValidator.Compiles(shader);
                Check($"demo.cook.{name}", ok);
            }
            if (s_Failed)
            {
                Exit(1);
                return;
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            try { Step(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Failed = true;
                Finish();
            }
        }

        static void Check(string name, bool ok, string detail = "")
        {
            s_Failed |= !ok;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {name} {detail}");
        }

        // ---- scene ----------------------------------------------------------

        static Material Lit(Color color, float smoothness = 0.35f, bool twoSided = false)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            if (twoSided) material.SetFloat("_Cull", 0f);
            return material;
        }

        static GameObject Primitive(PrimitiveType type, Vector3 at, Vector3 scale, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.position = at;
            go.transform.localScale = scale;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        static TextMesh Label(string text, Vector3 at, float size, Color color)
        {
            var go = new GameObject("label");
            go.transform.position = at;
            var mesh = go.AddComponent<TextMesh>();
            mesh.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            go.GetComponent<MeshRenderer>().sharedMaterial = mesh.font.material;
            mesh.text = text;
            mesh.fontSize = 80;
            mesh.characterSize = size;
            mesh.anchor = TextAnchor.MiddleCenter;
            mesh.alignment = TextAlignment.Center;
            mesh.color = color;
            return mesh;
        }

        static MeshDeformer Deformer(GameObject go, string program)
        {
            go.SetActive(false);
            var deformer = go.AddComponent<MeshDeformer>();
            var asset = AssetDatabase.LoadAssetAtPath<DeformerProgramAsset>(
                $"{Folder}/{program}/Generated/{program}Graph.asset");
            if (asset == null) throw new InvalidOperationException($"no cooked program {program}");
            var serialized = new SerializedObject(deformer);
            serialized.FindProperty("deformer").objectReferenceValue = asset;
            serialized.FindProperty("boundsPadding").floatValue = 2f;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            go.SetActive(true);
            if (!deformer.enabled) throw new InvalidOperationException($"{program}: the deformer disabled itself");
            return deformer;
        }

        static GameObject Static(string name, Mesh mesh, Material material, Vector3 at)
        {
            var go = new GameObject(name);
            go.transform.position = at;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        static Vector3 Spikes(Vector3 d)
        {
            float s = Mathf.Abs(Mathf.Sin(d.x * 7f) * Mathf.Sin(d.y * 7f) * Mathf.Sin(d.z * 7f));
            return d * (0.72f + 0.55f * s * s);
        }

        static Vector3 Box(Vector3 d)
        {
            const float p = 8f;
            float n = Mathf.Pow(Mathf.Pow(Mathf.Abs(d.x), p) + Mathf.Pow(Mathf.Abs(d.y), p) +
                                Mathf.Pow(Mathf.Abs(d.z), p), 1f / p);
            return d / n * 0.68f;
        }

        static Vector3 Drop(Vector3 d)
        {
            float top = Mathf.Max(0f, d.y);
            float squeeze = 1f - 0.45f * top * top;
            return new Vector3(d.x * 0.75f * squeeze, d.y * 0.8f + 0.7f * top * top * top * top, d.z * 0.75f * squeeze);
        }

        static void Build()
        {
            Quality();
            Primitive(PrimitiveType.Plane, Vector3.zero, new Vector3(4, 1, 3), Lit(new Color(0.32f, 0.34f, 0.37f), 0.15f));
            Primitive(PrimitiveType.Cube, new Vector3(0, 3, 4), new Vector3(30, 8, 0.2f), Lit(new Color(0.16f, 0.19f, 0.25f), 0.05f));

            var sun = new GameObject("sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.4f;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42f, 32f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.35f, 0.4f, 0.5f);

            s_Camera = new GameObject("camera").AddComponent<Camera>();
            s_Camera.transform.SetPositionAndRotation(new Vector3(0, 2.85f, -10f), Quaternion.Euler(5f, 0, 0));
            s_Camera.fieldOfView = 34f;
            s_Camera.clearFlags = CameraClearFlags.SolidColor;
            s_Camera.backgroundColor = new Color(0.1f, 0.12f, 0.16f);
            var data = s_Camera.gameObject.AddComponent<UniversalAdditionalCameraData>();
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderPostProcessing = true;
            s_Camera.enabled = false; // only the render requests below draw it

            // 1: skinning
            s_TubeMesh = DeformMeshes.Tube(2.8f, 0.34f, 32, 144, Bones);
            var tube = new GameObject("tentacle");
            tube.transform.position = new Vector3(-3.95f, 0f, 0f);
            s_TubeRoot = tube.transform;
            s_Bones = new Transform[Bones];
            for (int b = 0; b < Bones; b++)
            {
                s_Bones[b] = new GameObject($"bone{b}").transform;
                s_Bones[b].SetParent(b == 0 ? tube.transform : s_Bones[b - 1], false);
                s_Bones[b].localPosition = new Vector3(0, b == 0 ? 0f : 2.8f / Bones, 0);
            }
            var skin = tube.AddComponent<SkinnedMeshRenderer>();
            skin.sharedMesh = s_TubeMesh;
            skin.bones = s_Bones;
            skin.sharedMaterial = Lit(new Color(0.86f, 0.33f, 0.42f), 0.55f);
            Deformer(tube, "skin");

            // 2: morph targets
            s_MorphMesh = DeformMeshes.Surface(160, 120, d => d * 0.72f);
            DeformMeshes.AddShape(s_MorphMesh, "spikes", 160, 120, Spikes);
            DeformMeshes.AddShape(s_MorphMesh, "box", 160, 120, Box);
            DeformMeshes.AddShape(s_MorphMesh, "drop", 160, 120, Drop);
            var blob = new GameObject("morph");
            blob.transform.SetPositionAndRotation(new Vector3(-1.55f, 1.35f, 0f), Quaternion.Euler(0, 30, 0));
            s_Morph = blob.AddComponent<SkinnedMeshRenderer>();
            s_Morph.sharedMesh = s_MorphMesh;
            s_Morph.sharedMaterial = Lit(new Color(0.95f, 0.66f, 0.2f), 0.5f);
            Deformer(blob, "morph");
            Primitive(PrimitiveType.Cylinder, new Vector3(-1.55f, 0.15f, 0), new Vector3(1f, 0.15f, 1f),
                Lit(new Color(0.22f, 0.24f, 0.28f)));

            // 3: custom kernel
            s_FlagMesh = DeformMeshes.Grid(90, 60, (u, v) => new Vector3(u * 1.9f, (v - 0.5f) * 1.25f, 0),
                (u, v) => Vector3.back);
            var flag = Static("flag", s_FlagMesh, Lit(new Color(0.18f, 0.62f, 0.85f), 0.25f, true),
                new Vector3(0.45f, 2.05f, 0f));
            s_Flag = flag.transform;
            s_Wave = Deformer(flag, "wave");
            Primitive(PrimitiveType.Cylinder, new Vector3(0.41f, 1.4f, 0), new Vector3(0.09f, 1.4f, 0.09f),
                Lit(new Color(0.75f, 0.77f, 0.8f), 0.7f));

            // 4: persistent buffers
            var jellyMesh = DeformMeshes.Surface(64, 64, d =>
                new Vector3(d.x * (0.42f - 0.12f * d.y), 0.9f + d.y * 0.9f, d.z * (0.42f - 0.12f * d.y)));
            var jelly = Static("jelly", jellyMesh, Lit(new Color(0.36f, 0.8f, 0.4f), 0.75f), new Vector3(4.3f, 0.12f, 0f));
            s_Jelly = jelly.transform;
            s_Plate = Primitive(PrimitiveType.Cube, new Vector3(4.3f, 0.06f, 0), new Vector3(1.1f, 0.12f, 1.1f),
                Lit(new Color(0.22f, 0.24f, 0.28f))).transform;
            Deformer(jelly, "jiggle");

            // The loop check, behind the camera.
            s_LoopMesh = DeformMeshes.Grid(4, 4, (u, v) => new Vector3(u, 0, v), (u, v) => Vector3.up);
            var loop = Static("loop", s_LoopMesh, Lit(Color.white), new Vector3(0, 0, -30f));
            s_Loop = loop.transform;
            Deformer(loop, "loop");

            Label("AGES Mesh Deformer: compute kernels write the vertex buffers on the GPU",
                new Vector3(0, 4.3f, 0), 0.036f, Color.white);
            var grey = new Color(0.85f, 0.88f, 0.95f);
            Label("GPU skinning\n12 bones", new Vector3(-4.3f, 3.35f, 0), 0.028f, grey);
            Label("Morph targets\n3 blend shapes", new Vector3(-1.55f, 3.35f, 0), 0.028f, grey);
            Label("Custom HLSL kernel\nvariable: Amplitude", new Vector3(1.45f, 3.35f, 0), 0.028f, grey);
            Label("Jiggle\npersistent GPU buffers", new Vector3(4.12f, 3.35f, 0), 0.028f, grey);
            s_Banner = Label("", new Vector3(0, 3.85f, 0), 0.032f, new Color(0.5f, 1f, 0.55f));
        }

        // 4096 shadow map, 4 cascades over the visible depth, soft shadows high.
        static void Quality()
        {
            s_OldPipeline = QualitySettings.renderPipeline;
            var pipeline = Object.Instantiate((UniversalRenderPipelineAsset)GraphicsSettings.currentRenderPipeline);
            var serialized = new SerializedObject(pipeline);
            void Set(string name, int value)
            {
                var property = serialized.FindProperty(name);
                if (property == null) Debug.LogWarning($"[ages] no URP setting {name}");
                else property.intValue = value;
            }
            Set("m_MainLightShadowmapResolution", 4096);
            Set("m_ShadowCascadeCount", 4);
            Set("m_SoftShadowsSupported", 1);
            Set("m_SoftShadowQuality", 3);
            Set("m_MainLightShadowsSupported", 1);
            serialized.ApplyModifiedPropertiesWithoutUndo();
            pipeline.shadowDistance = 22f;
            QualitySettings.renderPipeline = pipeline;
        }

        // ---- animation ------------------------------------------------------

        static void Animate(float t)
        {
            for (int b = 0; b < Bones; b++)
                s_Bones[b].localRotation = Quaternion.Euler(5f * Mathf.Sin(t * 1.3f - b * 0.45f), 0,
                    10f * Mathf.Sin(t * 2.1f - b * 0.55f));
            float phase = t / 2f;
            for (int s = 0; s < 3; s++)
            {
                float x = Mathf.Repeat(phase - s, 3f);
                float w = x < 1f ? Mathf.SmoothStep(0, 1, x * 1.6f) : x < 2f ? Mathf.SmoothStep(1, 0, (x - 1f) * 1.6f) : 0f;
                s_Morph.SetBlendShapeWeight(s, w * 100f);
            }
            // Calm, then wind.
            float amplitude = 0.02f + 0.28f * Mathf.SmoothStep(0, 1, Mathf.PingPong(t / 5f, 1f));
            if (!s_Wave.SetVariable("Amplitude", amplitude)) throw new InvalidOperationException("SetVariable failed");
            // Quick moves with stops between them, so the wobble shows.
            float beat = t / 2.4f;
            int step = (int)beat;
            float move = Mathf.SmoothStep(0, 1, (beat - step) * 3.5f);
            float from = step % 2 == 0 ? -0.55f : 0.55f;
            float x4 = 4.3f + (step == 0 ? 0f : Mathf.Lerp(from, -from, move));
            if (step == 0) x4 = Mathf.Lerp(4.3f, 3.75f, Mathf.SmoothStep(0, 1, (beat - 0.7f) * 3.5f));
            s_Jelly.position = new Vector3(x4, 0.12f, 0);
            s_Plate.position = new Vector3(x4, 0.06f, 0);
        }

        // ---- checks ---------------------------------------------------------

        // Positions and normals of the deformed mesh a renderer draws.
        static (Vector3[] positions, Vector3[] normals) Read(Transform t)
        {
            var filter = t.childCount > 0 && t.GetComponent<SkinnedMeshRenderer>() != null
                ? t.Find("AGES Deformed").GetComponent<MeshFilter>() : t.GetComponent<MeshFilter>();
            var mesh = filter.sharedMesh;
            using var buffer = mesh.GetVertexBuffer(0);
            var data = new float[buffer.count * buffer.stride / 4];
            buffer.GetData(data);
            var positions = new Vector3[mesh.vertexCount];
            var normals = new Vector3[mesh.vertexCount];
            for (int v = 0; v < positions.Length; v++)
            {
                positions[v] = new Vector3(data[v * 12], data[v * 12 + 1], data[v * 12 + 2]);
                normals[v] = new Vector3(data[v * 12 + 3], data[v * 12 + 4], data[v * 12 + 5]);
            }
            return (positions, normals);
        }

        // NaN in every position, so a dispatch that silently did nothing fails.
        static void Poison(Transform t)
        {
            var filter = t.GetComponent<SkinnedMeshRenderer>() != null
                ? t.Find("AGES Deformed").GetComponent<MeshFilter>() : t.GetComponent<MeshFilter>();
            using var buffer = filter.sharedMesh.GetVertexBuffer(0);
            var data = new float[buffer.count * buffer.stride / 4];
            buffer.GetData(data);
            for (int at = 0; at < data.Length; at += 12) data[at] = data[at + 1] = data[at + 2] = float.NaN;
            buffer.SetData(data);
        }

        static float Error(Vector3 a, Vector3 b)
        {
            float e = (a - b).magnitude;
            return float.IsNaN(e) ? float.PositiveInfinity : e;
        }

        static void CheckSkin()
        {
            var (positions, normals) = Read(s_TubeRoot);
            var rest = s_TubeMesh.vertices;
            var restNormals = s_TubeMesh.normals;
            var weights = s_TubeMesh.boneWeights;
            var bind = s_TubeMesh.bindposes;
            var matrices = new Matrix4x4[Bones];
            for (int b = 0; b < Bones; b++)
                matrices[b] = s_TubeRoot.worldToLocalMatrix * s_Bones[b].localToWorldMatrix * bind[b];
            for (int v = 0; v < rest.Length; v++)
            {
                var w = weights[v];
                float sum = w.weight0 + w.weight1;
                var p = (matrices[w.boneIndex0].MultiplyPoint3x4(rest[v]) * w.weight0 +
                         matrices[w.boneIndex1].MultiplyPoint3x4(rest[v]) * w.weight1) / sum;
                var n = (matrices[w.boneIndex0].MultiplyVector(restNormals[v]) * w.weight0 +
                         matrices[w.boneIndex1].MultiplyVector(restNormals[v]) * w.weight1).normalized;
                s_SkinError = Mathf.Max(s_SkinError, Error(positions[v], p));
                s_NormalError = Mathf.Max(s_NormalError, Error(normals[v], n));
            }
        }

        static void CheckMorph()
        {
            var (positions, _) = Read(s_Morph.transform);
            var expected = s_MorphMesh.vertices;
            var delta = new Vector3[expected.Length];
            for (int s = 0; s < 3; s++)
            {
                float w = s_Morph.GetBlendShapeWeight(s) * 0.01f;
                s_MorphMesh.GetBlendShapeFrameVertices(s, 0, delta, null, null);
                for (int v = 0; v < expected.Length; v++) expected[v] += delta[v] * w;
            }
            var (_, normals) = Read(s_Morph.transform);
            var (_, jellyNormals) = Read(s_Jelly);
            foreach (var set in new[] { normals, jellyNormals })
                foreach (var n in set)
                    s_BadNormals += Mathf.Abs(n.magnitude - 1f) < 0.05f ? 0 : 1;
            for (int v = 0; v < expected.Length; v++)
                s_MorphError = Mathf.Max(s_MorphError, Error(positions[v], expected[v]));
        }

        static void CheckWave(float amplitude)
        {
            var (positions, _) = Read(s_Flag);
            var rest = s_FlagMesh.vertices;
            for (int v = 0; v < rest.Length; v++)
            {
                var p = rest[v];
                float phase = p.x * 4.5f - Time.time * 7f + p.y * 2f;
                p.z += amplitude * Mathf.Clamp01(p.x * 1.5f) * Mathf.Sin(phase);
                s_WaveError = Mathf.Max(s_WaveError, Error(positions[v], p));
            }
        }

        static void CheckJiggle(int shot)
        {
            var (positions, _) = Read(s_Jelly);
            var mesh = s_Jelly.GetComponent<MeshFilter>().sharedMesh;
            float lag = 0f, moved = 0f;
            var rest = s_JellyRest ??= mesh.vertices;
            for (int v = 0; v < positions.Length; v++)
            {
                lag = Mathf.Max(lag, Error(positions[v], rest[v]));
                if (s_LastJelly != null)
                    moved = Mathf.Max(moved, Error(positions[v] + s_Jelly.position, s_LastJelly[v]));
                positions[v] += s_Jelly.position;
            }
            s_LastJelly = positions;
            s_Lag = Mathf.Max(s_Lag, lag);
            if (shot == SwapAt) s_SwapStep = moved;
            else s_MaxStep = Mathf.Max(s_MaxStep, moved);
        }

        static Vector3[] s_JellyRest;

        // ---- run ------------------------------------------------------------

        static void Step()
        {
            if (s_Frame < 0)
            {
                s_Out = Environment.GetEnvironmentVariable("AGES_RECORD") ?? "Temp/deform-frames";
                Directory.CreateDirectory(s_Out);
                Time.captureFramerate = Fps;
                Build();
                s_Frame = 0;
                return;
            }
            const int warmUp = 5;
            int shot = s_Frame++ - warmUp;
            Animate(Mathf.Max(0, shot) / (float)Fps);
            if (shot < 0) return;

            if (shot == SwapAt)
            {
                var record = HotSwap.Swap("deform");
                bool ok = record != null && record.Succeeded;
                Check("hotswap", ok, ok ? $"({record.Milliseconds:F1} ms)" : "");
                s_Banner.text = ok ? $"native library hot swapped ({record.Milliseconds:F1} ms)" : "hot swap failed";
            }
            if (shot == SwapAt + 4 * Fps) s_Banner.text = "";

            bool check = shot % 45 == 20 || shot == SwapAt + 1;
            if (check)
                foreach (var t in new[] { s_TubeRoot, s_Morph.transform, s_Flag, s_Loop })
                    Poison(t);
            DeformerSystem.Flush();
            if (check)
            {
                CheckSkin();
                CheckMorph();
                CheckWave(0.02f + 0.28f * Mathf.SmoothStep(0, 1, Mathf.PingPong(shot / (float)Fps / 5f, 1f)));
                var (loop, _) = Read(s_Loop);
                var rest = s_LoopMesh.vertices;
                float error = 0f;
                for (int v = 0; v < rest.Length; v++) error = Mathf.Max(error, Error(loop[v], rest[v] + Vector3.up * 3f));
                if (shot < 45 || error > 1e-4f) Check("gpu.loop", error <= 1e-4f, $"max error {error:E2}");
            }
            CheckJiggle(shot);
            Capture(Path.Combine(s_Out, $"frame_{shot:00000}.png"));
            if (shot + 1 < Frames) return;

            Check("gpu.skin_matches_reference", s_SkinError <= 1e-4f, $"max error {s_SkinError:E2} m");
            Check("gpu.normals_match_reference", s_NormalError <= 1e-3f, $"max error {s_NormalError:E2}");
            Check("gpu.morph", s_MorphError <= 1e-4f, $"max error {s_MorphError:E2} m");
            Check("demo.unit_normals", s_BadNormals == 0, $"{s_BadNormals} bad");
            Check("gpu.custom_kernel_variable", s_WaveError <= 1e-3f, $"max error {s_WaveError:E2} m");
            Check("gpu.persistent", s_Lag > 0.05f && s_Lag < 1.5f, $"largest lag {s_Lag:F3} m");
            Check("gpu.persistent_survives_swap", s_SwapStep <= s_MaxStep,
                $"largest step at the swap {s_SwapStep:F3} m, elsewhere {s_MaxStep:F3} m");
            Finish();
        }

        static void Capture(string path)
        {
            if (s_Target == null)
            {
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(s_Camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
            File.WriteAllBytes(path, s_Pixels.EncodeToPNG());
        }

        static void Finish()
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            if (s_OldPipeline != null || QualitySettings.renderPipeline != null)
                QualitySettings.renderPipeline = s_OldPipeline;
            Exit(s_Failed ? 1 : 0);
        }

        static void Exit(int code)
        {
            AssetDatabase.DeleteAsset(Folder);
            Debug.Log($"AGES-DEFORM-DEMO done, exit {code}");
            EditorApplication.Exit(code);
        }
    }
}
