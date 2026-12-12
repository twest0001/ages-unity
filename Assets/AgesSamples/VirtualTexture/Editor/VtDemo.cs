// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The virtual-texturing approval demo, in batch Play mode: validators, a GPU content
// check, stills, then a video piped straight into ffmpeg.
// AGES_VT_OUT=<dir> -batchmode -force-vulkan -executeMethod Ages.Samples.VirtualTexture.VtDemo.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using Ages.EditorKit;
using Ages.Vt;
using Ages.Vt.Rendering;
using Ages.Vt.Tests;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;
using Random = System.Random;

namespace Ages.Samples.VirtualTexture
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class VtDemo
    {
        const string PendingKey = "Ages.Vt.Demo";
        const int Fps = 30, Width = 1920, Height = 1080;
        const int WarmUp = 90, CheckFrames = 120, Frames = 35 * Fps;
        const float Half = 64f;

        static readonly (int frame, string name)[] s_Stills =
        {
            (2 * Fps, "1-overview"), (13 * Fps, "2-road-close"), (20 * Fps, "3-mip-levels"),
            (26 * Fps, "4-moving-writer"), (29 * Fps + 4, "5-just-flushed"), (34 * Fps, "6-streamed-back"),
        };

        static int s_Frame, s_LastPlayerFrame = -1;
        static RenderTexture s_Target;
        static Texture2D s_Pixels, s_Empty;
        static Camera s_Camera;
        static Light s_Sun;
        static AgesVirtualTextureVolume s_Volume;
        static AgesVirtualTextureQuality s_Quality;
        static Transform s_Marker;
        static Process s_Ffmpeg;
        static string s_Out;
        static readonly List<GameObject> s_CheckMarkers = new List<GameObject>();
        static RenderPipelineAsset s_OldDefault, s_OldQuality;
        static bool s_PipelineSet;

        public static void Run()
        {
            AgesVtValidators.RunAll();   // exits non-zero by itself on failure
            if (!AgesEditorAudit.Print("com.twest.ages.vt")) Debug.Log("AGES-NOTE editor audit reported errors");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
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
                Finish(1);
            }
        }

        static void Step()
        {
            if (s_Camera == null) Begin();
            int f = s_Frame++;
            if (f < CheckFrames)
            {
                // Straight down over the calibration squares, evenly lit.
                s_Camera.transform.SetPositionAndRotation(new Vector3(-30, 40, 30), Quaternion.Euler(90, 0, 0));
                s_Camera.fieldOfView = 22f;
                Render();
                if (f == CheckFrames - 1) CheckContent();
                return;
            }
            if (f < CheckFrames + WarmUp)
            {
                Animate(0);
                Render();
                return;
            }
            int shot = f - CheckFrames - WarmUp;
            if (shot == 0) StartFfmpeg();
            Animate(shot);
            Render();
            DrawInset();
            Read();
            var raw = s_Pixels.GetRawTextureData();
            s_Ffmpeg.StandardInput.BaseStream.Write(raw, 0, raw.Length);
            foreach (var (frame, name) in s_Stills)
                if (frame == shot) SavePng(Path.Combine(s_Out, "stills", name + ".png"));
            if (shot % 150 == 0)
            {
                var s = AgesVtWorld.Statistics;
                Debug.Log($"AGES-STAT frame {shot}: requested {s.requested_pages} resident {s.resident_pages} produced {s.produced_pages} throttled {s.throttled_pages} failed {s.failed_pages} invalid {s.invalid_words}");
            }
            if (s_Frame >= CheckFrames + WarmUp + Frames) Finish(0);
        }

        // ---- the scene -----------------------------------------------------------

        static void Begin()
        {
            s_Out = Environment.GetEnvironmentVariable("AGES_VT_OUT") ?? "Temp/vt-demo";
            Directory.CreateDirectory(Path.Combine(s_Out, "stills"));
            Time.captureFramerate = Fps;
            SetUpPipeline();

            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.30f, 0.34f, 0.40f);
            s_Sun = new GameObject("Sun").AddComponent<Light>();
            s_Sun.type = LightType.Directional;
            s_Sun.intensity = 1.7f;
            s_Sun.color = new Color(1f, 0.95f, 0.86f);
            s_Sun.shadows = LightShadows.Soft;
            s_Sun.transform.rotation = Quaternion.Euler(38, -35, 0);
            RenderSettings.sun = s_Sun;

            s_Camera = new GameObject("Camera").AddComponent<Camera>();
            s_Camera.enabled = false;   // rendered on request only
            s_Camera.clearFlags = CameraClearFlags.SolidColor;
            s_Camera.backgroundColor = new Color(0.45f, 0.58f, 0.74f).linear;
            s_Camera.nearClipPlane = 0.1f;
            s_Camera.farClipPlane = 400f;
            s_Camera.aspect = Width / (float)Height;
            var data = s_Camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var asset = ScriptableObject.CreateInstance<AgesVirtualTexture>();
            asset.name = "DemoVirtualTexture";
            asset.sizeInPages = 256;
            asset.tileSize = 256;
            asset.poolWidthInPages = 24;
            var volume = new GameObject("Virtual Texture Volume");
            volume.transform.position = new Vector3(0, 0, 0);
            volume.transform.localScale = new Vector3(2 * Half, 20, 2 * Half);
            volume.SetActive(false);
            s_Volume = volume.AddComponent<AgesVirtualTextureVolume>();
            s_Volume.virtualTexture = asset;
            volume.SetActive(true);

            foreach (var name in new[] { "AGES/Virtual Texture/Lit", "AGES/Virtual Texture/Mesh Writer", "Hidden/AGES/Virtual Texture/Page Table" })
            {
                var shader = Shader.Find(name);
                bool ok = shader != null && !ShaderUtil.ShaderHasError(shader);
                Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} vt.shader {name}");
                if (!ok) throw new InvalidOperationException("shader " + name);
            }
            BuildGround();
            BuildCalibration();
        }

        static void SetUpPipeline()
        {
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("the project has no URP asset");
            s_OldDefault = GraphicsSettings.defaultRenderPipeline;
            s_OldQuality = QualitySettings.renderPipeline;
            var list = new SerializedObject(current).FindProperty("m_RendererDataList");
            var renderer = Object.Instantiate((UniversalRendererData)list.GetArrayElementAtIndex(0).objectReferenceValue);
            renderer.rendererFeatures.Clear();
            if (renderer.postProcessData == null)
                renderer.postProcessData = AssetDatabase.LoadAssetAtPath<PostProcessData>("Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            s_Quality = ScriptableObject.CreateInstance<AgesVirtualTextureQuality>();
            s_Quality.maxUploadsPerFrame = 24;
            s_Quality.maxPagesPerFrame = 64;
            var feature = ScriptableObject.CreateInstance<AgesVtRendererFeature>();
            feature.name = "AGES Virtual Texturing";
            feature.quality = s_Quality;
            feature.Create();
            renderer.rendererFeatures.Add(feature);
            renderer.SetDirty();

            var pipeline = Object.Instantiate(current);
            var so = new SerializedObject(pipeline);
            var renderers = so.FindProperty("m_RendererDataList");
            renderers.arraySize = 1;
            renderers.GetArrayElementAtIndex(0).objectReferenceValue = renderer;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowDistance").floatValue = 90f;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.08f, 0.2f, 0.45f);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3;
            so.FindProperty("m_MSAA").intValue = 1;
            so.ApplyModifiedPropertiesWithoutUndo();
            pipeline.hideFlags = renderer.hideFlags = feature.hideFlags = HideFlags.DontSave;
            GraphicsSettings.defaultRenderPipeline = pipeline;
            QualitySettings.renderPipeline = pipeline;
            s_PipelineSet = true;
        }

        static float HeightAt(float x, float z) =>
            1.3f * Mathf.Sin(x * 0.07f) * Mathf.Cos(z * 0.055f) + 2.2f * (Mathf.PerlinNoise(x * 0.025f + 7f, z * 0.025f + 3f) - 0.5f);

        static float RoadX(float z) => 9f * Mathf.Sin(z * 0.055f);

        static void BuildGround()
        {
            const int n = 257;
            var ground = Grid("Ground", n, n, (i, j) =>
            {
                float x = -Half + 2 * Half * i / (n - 1), z = -Half + 2 * Half * j / (n - 1);
                return (new Vector3(x, HeightAt(x, z), z), new Vector2(x, z) / (2 * Half));
            });
            // What the camera sees: one sample of the virtual texture.
            var lit = new Material(Shader.Find("AGES/Virtual Texture/Lit"));
            lit.SetColor("_BaseColor", new Color(0.55f, 0.1f, 0.5f));
            Show("Ground", ground, lit);

            // What goes into the pages.
            Writer("Grass", ground, Paint(GrassTexture(), 40f, 0.92f), 0);

            // Large-scale variation over the repeating grass.
            Writer("Macro", ground, Paint(MacroTexture(), 1f, 0.92f), 1);
            // The ground's uv runs over -0.5..0.5; shift it onto the whole map.
            var macro = GameObject.Find("Macro").GetComponent<Renderer>().sharedMaterial;
            macro.SetTextureOffset("_BaseMap", new Vector2(0.5f, 0.5f));

            var rng = new Random(7);
            var dirt = Paint(DirtTexture(), 1f, 0.95f);
            for (int i = 0; i < 70; i++)
                Writer("Dirt", Patch(Range(rng, -58, 58), Range(rng, -58, 58), Range(rng, 2f, 7f), Range(rng, 0, 360), 0.01f, 24), dirt, 2);

            var road = Paint(RoadTexture(), 1f, 0.7f);
            Writer("Road", Grid("Road", 9, 513, (i, j) =>
            {
                float z = -Half + 2 * Half * j / 512f, across = i / 8f;
                float x = RoadX(z) + (across - 0.5f) * 7f;
                return (new Vector3(x, HeightAt(x, z) + 0.02f, z), new Vector2(across, z / 7f));
            }), road, 3);

            var decals = new[]
            {
                Paint(Splat(new Color(0.62f, 0.34f, 0.08f), 3, 5), 1f, 0.7f), Paint(Splat(new Color(0.55f, 0.55f, 0.52f), 5, 9), 1f, 0.5f),
                Paint(Splat(new Color(0.75f, 0.68f, 0.12f), 7, 6), 1f, 0.8f), Paint(Splat(new Color(0.10f, 0.09f, 0.08f), 11, 13), 1f, 0.35f),
            };
            for (int i = 0; i < 1500; i++)
            {
                // Two thirds near the road, where the camera goes.
                float z = Range(rng, -60, 60);
                float x = i % 3 != 0 ? RoadX(z) + Range(rng, -9, 9) : Range(rng, -60, 60);
                Writer("Decal", Patch(x, z, Range(rng, 0.08f, 0.35f), Range(rng, 0, 360), 0.03f, 2), decals[rng.Next(decals.Length)], 4);
            }

            // The moving writer: a painted target.
            var marker = Patch(0, 0, 3.5f, 0, 0.0f, 16, true);
            s_Marker = Writer("Marker", marker, Paint(TargetTexture(), 1f, 0.4f), 6).transform;
            s_Marker.position = MarkerPosition(0);

            // Posts and boulders: scale, and soft shadows on the virtual-textured ground.
            var post = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            post.SetColor("_BaseColor", new Color(0.72f, 0.69f, 0.62f));
            post.SetFloat("_Smoothness", 0.15f);
            for (int i = 0; i < 22; i++)
            {
                float z = -55f + i * 5.2f, x = RoadX(z) + (i % 2 == 0 ? 4.4f : -4.4f);
                var go = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                go.transform.position = new Vector3(x, HeightAt(x, z) + 0.6f, z);
                go.transform.localScale = new Vector3(0.22f, 0.6f, 0.22f);
                go.GetComponent<Renderer>().sharedMaterial = post;
            }
            var rock = new Material(post);
            rock.SetColor("_BaseColor", new Color(0.36f, 0.34f, 0.31f));
            for (int i = 0; i < 60; i++)
            {
                float z = Range(rng, -58, 58), x = RoadX(z) + (rng.Next(2) == 0 ? -1 : 1) * Range(rng, 7f, 30f);
                var go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
                float size = Range(rng, 0.4f, 1.8f);
                go.transform.SetPositionAndRotation(new Vector3(x, HeightAt(x, z) + size * 0.15f, z), Quaternion.Euler(0, Range(rng, 0, 360), 12));
                go.transform.localScale = new Vector3(size, size * 0.6f, size * 0.8f);
                go.GetComponent<Renderer>().sharedMaterial = rock;
            }
        }

        // ---- content check ---------------------------------------------------------

        // Small squares of known colour at positions with no symmetry within or between
        // pages: a flipped page, page table or atlas slot moves them.
        static readonly (Vector2 at, Color colour)[] s_Squares =
        {
            (new Vector2(-36.3f, 35.1f), Color.red), (new Vector2(-24.7f, 34.2f), Color.green),
            (new Vector2(-33.9f, 24.6f), Color.blue), (new Vector2(-26.2f, 27.8f), Color.red),
            (new Vector2(-30.8f, 30.4f), Color.blue), (new Vector2(-28.1f, 36.7f), Color.green),
        };

        static void BuildCalibration()
        {
            foreach (var (at, colour) in s_Squares)
            {
                var white = new Texture2D(1, 1);
                white.SetPixel(0, 0, Color.white);
                white.Apply();
                var m = Paint(white, 1f, 0.9f);
                m.SetColor("_BaseColor", colour);
                s_CheckMarkers.Add(Writer("Calibration", Patch(at.x, at.y, 0.6f, 0, 0.05f, 2, false, true), m, 9));
            }
        }

        static void CheckContent()
        {
            Read();
            SavePng(Path.Combine(s_Out, "check-top-down.png"));
            int good = 0;
            var report = "";
            foreach (var (at, colour) in s_Squares)
            {
                var p = s_Camera.WorldToViewportPoint(new Vector3(at.x, HeightAt(at.x, at.y), at.y));
                var seen = s_Pixels.GetPixel((int)(p.x * Width), (int)(p.y * Height));
                int want = colour.r > 0.5f ? 0 : colour.g > 0.5f ? 1 : 2;
                bool ok = seen[want] > 0.3f && seen[want] > 1.8f * seen[(want + 1) % 3] && seen[want] > 1.8f * seen[(want + 2) % 3];
                if (ok) good++;
                report += $" ({at.x},{at.y})->({seen.r:F2},{seen.g:F2},{seen.b:F2})";
            }
            bool pass = good == s_Squares.Length;
            Debug.Log($"{(pass ? "AGES-PASS" : "AGES-FAIL")} vt.content: {good}/{s_Squares.Length} squares where they were painted;{report}");
            if (!pass) throw new InvalidOperationException("the virtual texture does not show what was written");
            foreach (var go in s_CheckMarkers) Object.DestroyImmediate(go);
        }

        // ---- animation ---------------------------------------------------------------

        static readonly (float t, Vector3 eye, Vector3 look)[] s_Path =
        {
            (0, new Vector3(-26, 44, -66), new Vector3(0, 0, -8)),
            (3, new Vector3(-20, 36, -58), new Vector3(0, 0, -10)),
            (9, new Vector3(2, 5.0f, -44), new Vector3(-4, 0, -26)),
            (17, new Vector3(-5, 3.4f, -14), new Vector3(3, 0, 4)),
            (23, new Vector3(8, 15, -8), new Vector3(6, 0, 20)),
            (29, new Vector3(9, 14, -2), new Vector3(6, 0, 22)),
            (35, new Vector3(9, 14, -2), new Vector3(6, 0, 22)),
        };

        static Vector3 MarkerPosition(float t)
        {
            float k = Mathf.SmoothStep(0, 1, Mathf.Clamp01((t - 23f) / 5.5f));
            float x = Mathf.Lerp(-9f, 18f, k), z = 20f + 6f * Mathf.Sin(k * 6.283f);
            return new Vector3(x, 0, z);
        }

        static void Animate(int shot)
        {
            float t = shot / (float)Fps;
            int i = 0;
            while (i < s_Path.Length - 2 && t > s_Path[i + 1].t) i++;
            var a = s_Path[Mathf.Max(0, i - 1)];
            var b = s_Path[i];
            var c = s_Path[i + 1];
            var d = s_Path[Mathf.Min(s_Path.Length - 1, i + 2)];
            float k = Mathf.Clamp01((t - b.t) / (c.t - b.t));
            Vector3 eye = Hermite(a.t, a.eye, b.t, b.eye, c.t, c.eye, d.t, d.eye, k);
            Vector3 look = Hermite(a.t, a.look, b.t, b.look, c.t, c.look, d.t, d.look, k);
            eye.y = Mathf.Max(eye.y, HeightAt(eye.x, eye.z) + 2.2f);
            s_Camera.transform.SetPositionAndRotation(eye, Quaternion.LookRotation(look - eye));
            s_Camera.fieldOfView = 55f;

            AgesVtWorld.ShowMipLevels = t >= 17f && t < 23f;
            // The marker's mesh follows the ground; moving it re-renders the pages under it.
            var at = MarkerPosition(t);
            if ((at - new Vector3(s_Marker.position.x, 0, s_Marker.position.z)).sqrMagnitude > 1e-6f) s_Marker.position = at;
            if (shot == 29 * Fps)
            {
                // Refill slowly enough to watch.
                s_Quality.maxUploadsPerFrame = 1;
                s_Quality.prefetch = false;
                AgesVtWorld.Flush();
            }
        }

        // A cubic through the keys with time-based tangents: no stops, no jerks.
        static Vector3 Hermite(float ta, Vector3 a, float tb, Vector3 b, float tc, Vector3 c, float td, Vector3 d, float k)
        {
            float h = tc - tb;
            var m0 = (b == c) ? Vector3.zero : (c - a) / Mathf.Max(0.001f, tc - ta) * h;
            var m1 = (b == c) ? Vector3.zero : (d - b) / Mathf.Max(0.001f, td - tb) * h;
            float k2 = k * k, k3 = k2 * k;
            return (2 * k3 - 3 * k2 + 1) * b + (k3 - 2 * k2 + k) * m0 + (-2 * k3 + 3 * k2) * c + (k3 - k2) * m1;
        }

        // ---- capture -----------------------------------------------------------------

        static void Render()
        {
            if (s_Target == null)
            {
                s_Target = new RenderTexture(Width, Height, 32, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            if (!RenderPipeline.SupportsRenderRequest(s_Camera, request)) throw new InvalidOperationException("render requests are not supported");
            RenderPipeline.SubmitRenderRequest(s_Camera, request);
            AsyncGPUReadback.WaitAllRequests();   // this frame's feedback pages the next
        }

        // The page cache itself, bottom right.
        static void DrawInset()
        {
            if (!AgesVtWorld.TryGetTextures(s_Volume, out _, out var atlas)) return;
            const int size = 330, margin = 16;
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            GL.PushMatrix();
            GL.LoadPixelMatrix(0, Width, Height, 0);
            GL.sRGBWrite = true;
            var frame = new Rect(Width - size - margin - 3, Height - size - margin - 3, size + 6, size + 6);
            Graphics.DrawTexture(frame, Texture2D.whiteTexture);
            var cache = new Rect(Width - size - margin, Height - size - margin, size, size);
            if (s_Empty == null)
            {
                s_Empty = new Texture2D(1, 1);
                s_Empty.SetPixel(0, 0, new Color(0.04f, 0.04f, 0.05f, 1f));
                s_Empty.Apply();
            }
            Graphics.DrawTexture(cache, s_Empty);   // empty slots
            Graphics.DrawTexture(cache, atlas);
            GL.PopMatrix();
            RenderTexture.active = previous;
        }

        static void Read()
        {
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
        }

        static void SavePng(string path) => File.WriteAllBytes(path, s_Pixels.EncodeToPNG());

        static void StartFfmpeg()
        {
            var captions = new (int from, int to, string text)[]
            {
                (0, 9, "Runtime virtual texturing: a 65536 x 65536 texture over 128 m.\\NOnly the pages the camera needs are drawn and cached (bottom right: the page cache)."),
                (9, 17, "Grass, dirt patches, road and 1500 decals are composited once into pages.\\NThe ground then takes a single virtual-texture sample, about 2 mm per texel."),
                (17, 23, "Debug view: colour = mip level of the page in use. Fine near the camera, coarse far away."),
                (23, 29, "A painted writer moves: only the pages under it are drawn again."),
                (29, 35, "Every page dropped, one page per frame allowed: they stream back, coarse levels first."),
            };
            var ass = "[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n[V4+ Styles]\n"
                      + "Format: Name, Fontname, Fontsize, PrimaryColour, BackColour, Bold, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV\n"
                      + "Style: C,Noto Sans,34,&H00FFFFFF,&H80000000,0,3,8,0,7,30,30,30\n\n[Events]\nFormat: Layer, Start, End, Style, Text\n";
            foreach (var (from, to, text) in captions) ass += $"Dialogue: 0,0:00:{from:00}.00,0:00:{to:00}.00,C,{text}\n";
            var assPath = Path.GetFullPath(Path.Combine(s_Out, "captions.ass"));
            File.WriteAllText(assPath, ass);
            var start = new ProcessStartInfo("ffmpeg",
                $"-hide_banner -loglevel error -y -f rawvideo -pix_fmt rgb24 -s {Width}x{Height} -r {Fps} -i - -vf \"vflip,ass={assPath}\" "
                + $"-c:v libx264 -preset medium -crf 19 -threads 4 -pix_fmt yuv420p -movflags +faststart \"{Path.GetFullPath(Path.Combine(s_Out, "vt-demo.mp4"))}\"")
            { RedirectStandardInput = true, UseShellExecute = false };
            s_Ffmpeg = Process.Start(start);
        }

        static void Finish(int code)
        {
            if (s_Ffmpeg != null)
            {
                s_Ffmpeg.StandardInput.Close();
                s_Ffmpeg.WaitForExit();
                Debug.Log($"{(s_Ffmpeg.ExitCode == 0 && code == 0 ? "AGES-PASS" : "AGES-FAIL")} vt demo video");
                s_Ffmpeg = null;
            }
            if (s_PipelineSet)
            {
                GraphicsSettings.defaultRenderPipeline = s_OldDefault;
                QualitySettings.renderPipeline = s_OldQuality;
            }
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            EditorApplication.Exit(code);
        }

        // ---- geometry and textures ------------------------------------------------------

        static float Range(Random rng, float a, float b) => a + (b - a) * (float)rng.NextDouble();

        static Mesh Grid(string name, int nx, int nz, Func<int, int, (Vector3, Vector2)> at)
        {
            var vertices = new Vector3[nx * nz];
            var uv = new Vector2[nx * nz];
            var triangles = new int[(nx - 1) * (nz - 1) * 6];
            for (int j = 0, v = 0; j < nz; j++)
                for (int i = 0; i < nx; i++, v++) (vertices[v], uv[v]) = at(i, j);
            for (int j = 0, t = 0; j < nz - 1; j++)
                for (int i = 0; i < nx - 1; i++)
                {
                    int a = j * nx + i, b = a + 1, c = a + nx, d = c + 1;
                    triangles[t++] = a; triangles[t++] = c; triangles[t++] = b;
                    triangles[t++] = b; triangles[t++] = c; triangles[t++] = d;
                }
            var mesh = new Mesh { name = name, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            mesh.vertices = vertices;
            mesh.uv = uv;
            mesh.triangles = triangles;
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }

        // A square of ground, turned, draped over the terrain. `local`: vertices relative
        // to the origin and flat enough to be slid about (the moving writer).
        static Mesh Patch(float cx, float cz, float radius, float degrees, float lift, int cells, bool local = false, bool aligned = false)
        {
            var turn = Quaternion.Euler(0, aligned ? 0 : degrees, 0);
            return Grid("Patch", cells + 1, cells + 1, (i, j) =>
            {
                var uv = new Vector2(i / (float)cells, j / (float)cells);
                var offset = turn * new Vector3((uv.x * 2 - 1) * radius, 0, (uv.y * 2 - 1) * radius);
                var p = new Vector3(cx + offset.x, 0, cz + offset.z);
                p.y = local ? 0f : HeightAt(p.x, p.z) + lift;
                return (p, uv);
            });
        }

        static void Show(string name, Mesh mesh, Material material)
        {
            var go = new GameObject(name, typeof(MeshFilter), typeof(MeshRenderer));
            go.GetComponent<MeshFilter>().sharedMesh = mesh;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
        }

        static GameObject Writer(string name, Mesh mesh, Material material, int order)
        {
            var go = new GameObject(name, typeof(MeshFilter), typeof(MeshRenderer));
            go.SetActive(false);
            go.GetComponent<MeshFilter>().sharedMesh = mesh;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            go.AddComponent<AgesVirtualTextureWriter>().order = order;
            go.SetActive(true);
            return go;
        }

        static Material Paint(Texture texture, float tiling, float roughness)
        {
            var m = new Material(Shader.Find("AGES/Virtual Texture/Mesh Writer"));
            m.SetTexture("_BaseMap", texture);
            m.SetTextureScale("_BaseMap", new Vector2(tiling, tiling));
            m.SetFloat("_Roughness", roughness);
            return m;
        }

        static Texture2D Texture(int size, TextureWrapMode wrap, Func<float, float, Random, Color> at)
        {
            var rng = new Random(size + 1);
            var pixels = new Color32[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++) pixels[y * size + x] = at((x + 0.5f) / size, (y + 0.5f) / size, rng);
            var t = new Texture2D(size, size, TextureFormat.RGBA32, true) { wrapMode = wrap, anisoLevel = 8 };
            t.SetPixels32(pixels);
            t.Apply(true);
            return t;
        }

        static float Noise(float u, float v, float scale) => Mathf.PerlinNoise(u * scale + 13.1f, v * scale + 4.7f);

        static Texture2D GrassTexture()
        {
            var t = Texture(1024, TextureWrapMode.Repeat, (u, v, rng) =>
            {
                float n = 0.6f * Noise(u, v, 9) + 0.4f * Noise(u, v, 37), g = (float)rng.NextDouble();
                var c = Color.Lerp(new Color(0.11f, 0.19f, 0.05f), new Color(0.30f, 0.40f, 0.12f), n);
                return c * (0.8f + 0.4f * g);
            });
            // Blades.
            var r = new Random(3);
            var px = t.GetPixels32();
            for (int i = 0; i < 9000; i++)
            {
                float x = r.Next(1024), y = r.Next(1024), a = Range(r, 0, 6.283f);
                Color32 c = Color.Lerp(new Color(0.22f, 0.34f, 0.08f), new Color(0.55f, 0.62f, 0.25f), (float)r.NextDouble());
                for (int s = 0; s < 18; s++, x += Mathf.Cos(a), y += Mathf.Sin(a))
                    px[(((int)y & 1023) << 10) | ((int)x & 1023)] = c;
            }
            t.SetPixels32(px);
            t.Apply(true);
            return t;
        }

        static Texture2D MacroTexture() => Texture(512, TextureWrapMode.Clamp, (u, v, rng) =>
        {
            var c = Color.Lerp(new Color(0.06f, 0.11f, 0.05f), new Color(0.50f, 0.45f, 0.18f), Mathf.Clamp01((Noise(u, v, 11) - 0.3f) * 2.2f));
            c.a = Mathf.Clamp01(Mathf.Abs(Noise(v, u, 6) - 0.5f) * 2.4f) * 0.65f;
            return c;
        });

        static Texture2D DirtTexture() => Texture(512, TextureWrapMode.Clamp, (u, v, rng) =>
        {
            var c = Color.Lerp(new Color(0.22f, 0.15f, 0.09f), new Color(0.48f, 0.37f, 0.23f), 0.6f * Noise(u, v, 7) + 0.4f * Noise(u, v, 41));
            c *= 0.85f + 0.3f * (float)rng.NextDouble();
            float d = new Vector2(u - 0.5f, v - 0.5f).magnitude * 2f + (Noise(u, v, 8) - 0.5f) * 0.9f;
            c.a = Mathf.Clamp01((0.85f - d) * 3f);
            return c;
        });

        static Texture2D RoadTexture() => Texture(1024, TextureWrapMode.Repeat, (u, v, rng) =>
        {
            float g = 0.16f + 0.10f * Noise(u, v, 23) + 0.12f * (float)rng.NextDouble();
            var c = new Color(g, g, g * 1.05f);
            // Cracks, then paint.
            if (Mathf.Abs(Noise(u, v, 5) - 0.5f) < 0.004f) c *= 0.4f;
            bool edge = Mathf.Abs(u - 0.06f) < 0.012f || Mathf.Abs(u - 0.94f) < 0.012f;
            bool dash = Mathf.Abs(u - 0.5f) < 0.011f && v < 0.5f;
            if (edge) c = new Color(0.82f, 0.82f, 0.78f);
            if (dash) c = new Color(0.92f, 0.72f, 0.10f);
            c.a = Mathf.Clamp01((0.5f - Mathf.Abs(u - 0.5f)) * 40f);
            return c;
        });

        static Texture2D Splat(Color colour, int seed, int lobes) => Texture(128, TextureWrapMode.Clamp, (u, v, rng) =>
        {
            float x = u * 2 - 1, y = v * 2 - 1, a = Mathf.Atan2(y, x);
            float edge = 0.6f + 0.28f * Mathf.Sin(a * lobes + seed) * Mathf.Sin(a * 2 + seed);
            var c = colour * (0.8f + 0.35f * Noise(u, v, 12));
            if (Mathf.Abs(y - 0.25f * x) < 0.04f) c *= 0.6f;
            c.a = Mathf.Clamp01((edge - Mathf.Sqrt(x * x + y * y)) * 14f);
            return c;
        });

        static Texture2D TargetTexture() => Texture(512, TextureWrapMode.Clamp, (u, v, rng) =>
        {
            float x = u * 2 - 1, y = v * 2 - 1, r = Mathf.Sqrt(x * x + y * y);
            var c = (int)(r * 7f) % 2 == 0 ? new Color(0.85f, 0.08f, 0.05f) : new Color(0.93f, 0.92f, 0.85f);
            if (Mathf.Abs(x) < 0.012f || Mathf.Abs(y) < 0.012f) c = Color.black;
            c.a = Mathf.Clamp01((0.98f - r) * 60f);
            return c;
        });
    }
}
