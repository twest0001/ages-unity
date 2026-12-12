// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch-mode check and demo: builds a small courtyard room, renders it with GI,
// measures bounce light and colour bleeding, writes stills and a video.
//   Unity -batchmode -projectPath . -executeMethod Ages.Gi.Tests.Validate.Run
// Environment: AGES_GI_OUT (stills folder), AGES_GI_VIDEO (mp4 path, empty: none).
// The distance field of the room's boxes is computed here: the sdf system is not
// wired to this package yet.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace Ages.Gi.Tests
{
    public static class Validate
    {
        const int Width = 1280, Height = 720, Fps = 30, VolumeSide = 128;
        static readonly Bounds Volume = new Bounds(new Vector3(0, 2, 0.5f), Vector3.one * 12);

        static readonly List<Transform> s_Boxes = new List<Transform>();
        static readonly List<string> s_Errors = new List<string>();
        static int s_Failed, s_Passed;
        static Camera s_Camera;
        static Light s_Sun;
        static AgesGIRendererFeature s_Feature;
        static RenderTexture s_Target;
        static Texture2D s_Read;

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            bool oldAsync = ShaderUtil.allowAsyncCompilation;
            int code = 1;
            Application.logMessageReceived += OnLog;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                CheckShaders();
                Check("library", GiSystem.TryOpen(), GiSystem.Error ?? "loaded, record layout matches");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SetupPipeline();
                var volume = BuildScene();
                var world = new GameObject("GI World").AddComponent<AgesGIWorld>();
                world.AutomaticObjects = false; // this check places its GI Objects itself
                world.DistanceFieldsRequested += (camera, data) =>
                {
                    data.DistanceFields[0] = volume;
                    data.DistanceFieldBounds[0] = Volume;
                    data.DistanceFieldCount = 1;
                };
                Stills(world);
                Check("no errors logged", s_Errors.Count == 0,
                      s_Errors.Count == 0 ? "0" : $"{s_Errors.Count}, first: {s_Errors[0]}");
                string video = Environment.GetEnvironmentVariable("AGES_GI_VIDEO");
                if (!string.IsNullOrEmpty(video) && s_Failed == 0) Video(video);
                else if (!string.IsNullOrEmpty(video)) Debug.Log("GI-CHECK video skipped: checks failed");
                code = s_Failed == 0 && s_Errors.Count == 0 ? 0 : 1;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
            }
            finally
            {
                Debug.Log($"GI-CHECK total passed={s_Passed} failed={s_Failed} errors={s_Errors.Count}");
                Application.logMessageReceived -= OnLog;
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
                ShaderUtil.allowAsyncCompilation = oldAsync;
                EditorApplication.Exit(code);
            }
        }

        static void OnLog(string message, string trace, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_Errors.Add(message);
        }

        static void Check(string name, bool ok, string detail)
        {
            if (ok) s_Passed++; else s_Failed++;
            Debug.Log($"GI-CHECK {(ok ? "PASS" : "FAIL")} {name}: {detail}");
        }

        static void CheckShaders()
        {
            var bad = new List<string>();
            int count = 0;
            foreach (var path in Directory.GetFiles("Packages/com.twest.ages.gi/Runtime", "*.*", SearchOption.AllDirectories))
            {
                if (path.EndsWith(".compute"))
                {
                    var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path.Replace('\\', '/'));
                    count++;
                    if (shader == null || ShaderUtil.GetComputeShaderMessages(shader)
                            .Any(m => m.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)) bad.Add(path);
                }
                else if (path.EndsWith(".shader"))
                {
                    var shader = AssetDatabase.LoadAssetAtPath<Shader>(path.Replace('\\', '/'));
                    count++;
                    if (shader == null || ShaderUtil.ShaderHasError(shader)) bad.Add(path);
                }
            }
            Check("shaders import", count == 10 && bad.Count == 0, $"{count} files, bad: {string.Join(", ", bad)}");
        }

        // ---- scene --------------------------------------------------------------

        static void SetupPipeline()
        {
            var source = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>("Assets/Settings/VG_URP.asset");
            var asset = UnityEngine.Object.Instantiate(source);
            var data = UnityEngine.Object.Instantiate(
                AssetDatabase.LoadAssetAtPath<UniversalRendererData>("Assets/Settings/VG_URP_Renderer.asset"));
            data.rendererFeatures.Clear();
            data.renderingMode = RenderingMode.Deferred;
            data.accurateGbufferNormals = false;
            s_Feature = ScriptableObject.CreateInstance<AgesGIRendererFeature>();
            s_Feature.settings.shortRayDistance = 20;  // the room fits: trace the distance field all the way
            s_Feature.settings.cardGridCell = 1.5f;    // few cards per cell
            data.rendererFeatures.Add(s_Feature);
            var list = typeof(UniversalRenderPipelineAsset).GetField("m_RendererDataList", BindingFlags.NonPublic | BindingFlags.Instance);
            list.SetValue(asset, new ScriptableRendererData[] { data });
            typeof(UniversalRenderPipelineAsset).GetField("m_DefaultRendererIndex", BindingFlags.NonPublic | BindingFlags.Instance)
                .SetValue(asset, 0);
            asset.supportsHDR = true;
            // The project asset is tuned for another test: one 2048 cascade over 50 m and hard
            // shadows, which stair-steps badly. Fit four cascades to this room (13 m deep).
            asset.mainLightShadowmapResolution = 4096;
            asset.shadowDistance = 18;
            asset.shadowCascadeCount = 4;
            asset.cascade4Split = new Vector3(0.47f, 0.58f, 0.7f);
            asset.cascadeBorder = 0.1f;
            var serialized = new SerializedObject(asset);
            serialized.FindProperty("m_SoftShadowsSupported").boolValue = true;
            serialized.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            asset.msaaSampleCount = 1;
            asset.renderScale = 1;
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
        }

        static Material Mat(Color color, Color emission = default)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", 0);
            m.SetFloat("_SpecularHighlights", 0);
            m.EnableKeyword("_SPECULARHIGHLIGHTS_OFF");
            if (emission.maxColorComponent > 0)
            {
                m.EnableKeyword("_EMISSION");
                m.SetColor("_EmissionColor", emission);
            }
            return m;
        }

        static void Box(string name, Vector3 center, Vector3 size, float yaw, Material material)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetPositionAndRotation(center, Quaternion.Euler(0, yaw, 0));
            go.transform.localScale = size;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            go.AddComponent<AgesGIObject>();
            s_Boxes.Add(go.transform);
        }

        static Texture3D BuildScene()
        {
            s_Boxes.Clear();
            var white = Mat(new Color(0.8f, 0.8f, 0.78f));
            Box("Floor", new Vector3(0, -0.15f, 0.5f), new Vector3(8.6f, 0.3f, 7.6f), 0, white);
            Box("Back", new Vector3(0, 2, 4.15f), new Vector3(8.6f, 4, 0.3f), 0, white);
            Box("Left", new Vector3(-4.15f, 2, 0.5f), new Vector3(0.3f, 4, 7), 0, Mat(new Color(0.85f, 0.1f, 0.07f)));
            Box("Right", new Vector3(4.15f, 2, 0.5f), new Vector3(0.3f, 4, 7), 0, Mat(new Color(0.1f, 0.7f, 0.12f)));
            Box("Roof", new Vector3(0, 4.15f, 2.4f), new Vector3(8.6f, 0.3f, 3.8f), 0, white);
            Box("Tall", new Vector3(-1.4f, 1.1f, 2), new Vector3(1.1f, 2.2f, 1.1f), 22, white);
            Box("Short", new Vector3(1.2f, 0.55f, 0.4f), new Vector3(1.2f, 1.1f, 1.2f), -18, white);
            Box("Lamp", new Vector3(1.8f, 0.9f, 3.9f), new Vector3(1.6f, 0.7f, 0.2f), 0,
                Mat(new Color(0.05f, 0.05f, 0.05f), new Color(0.6f, 1.6f, 4.5f)));

            // Only the sun and the lamp light the room: no sky, no environment reflections.
            RenderSettings.skybox = null;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = Color.black;
            RenderSettings.ambientProbe = new SphericalHarmonicsL2();
            RenderSettings.defaultReflectionMode = DefaultReflectionMode.Custom;
            RenderSettings.reflectionIntensity = 0;

            s_Sun = new GameObject("Sun").AddComponent<Light>();
            s_Sun.type = LightType.Directional;
            s_Sun.color = new Color(1, 0.95f, 0.86f);
            s_Sun.intensity = 1.6f;
            s_Sun.shadows = LightShadows.Soft;
            Sun(-60);

            s_Camera = new GameObject("Camera").AddComponent<Camera>();
            WideShot();
            s_Camera.fieldOfView = 44;
            s_Camera.aspect = (float)Width / Height;   // WorldToViewportPoint must match the target
            s_Camera.nearClipPlane = 0.1f;
            s_Camera.farClipPlane = 60;
            s_Camera.clearFlags = CameraClearFlags.SolidColor;
            s_Camera.backgroundColor = new Color(0.02f, 0.025f, 0.035f);
            s_Camera.allowHDR = true;
            var cameraData = s_Camera.GetUniversalAdditionalCameraData();
            cameraData.renderPostProcessing = true;
            // Not TAA: its jitter follows the frame count, which stands still in these edit-mode renders.
            cameraData.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            cameraData.antialiasingQuality = AntialiasingQuality.High;
            var volume = new GameObject("Post").AddComponent<Volume>();
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            profile.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
            volume.sharedProfile = profile;

            s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            s_Target.Create();
            s_Read = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            return DistanceField();
        }

        static void WideShot()
        {
            s_Camera.transform.position = new Vector3(0, 2.7f, -8.2f);
            s_Camera.transform.LookAt(new Vector3(0, 1.7f, 1));
        }

        // Close on the shadow edges the two boxes throw on the floor.
        static void CloseUp()
        {
            s_Camera.transform.position = new Vector3(0.3f, 2.5f, -2.9f);
            s_Camera.transform.LookAt(new Vector3(0.1f, 0.3f, 1.1f));
        }

        static void Sun(float yaw) => s_Sun.transform.rotation = Quaternion.Euler(48, yaw, 0);

        static Texture3D DistanceField()
        {
            var values = new float[VolumeSide * VolumeSide * VolumeSide];
            var boxes = s_Boxes.Select(t => (center: t.position, inverse: Quaternion.Inverse(t.rotation), half: t.localScale * 0.5f)).ToArray();
            float voxel = Volume.size.x / VolumeSide;
            System.Threading.Tasks.Parallel.For(0, VolumeSide,
                new System.Threading.Tasks.ParallelOptions { MaxDegreeOfParallelism = 4 }, z =>
            {
                for (int y = 0; y < VolumeSide; y++)
                    for (int x = 0; x < VolumeSide; x++)
                    {
                        Vector3 p = Volume.min + new Vector3(x + 0.5f, y + 0.5f, z + 0.5f) * voxel;
                        float best = float.MaxValue;
                        foreach (var b in boxes)
                        {
                            Vector3 q = b.inverse * (p - b.center);
                            q = new Vector3(Mathf.Abs(q.x), Mathf.Abs(q.y), Mathf.Abs(q.z)) - b.half;
                            float d = Vector3.Max(q, Vector3.zero).magnitude + Mathf.Min(Mathf.Max(q.x, Mathf.Max(q.y, q.z)), 0);
                            best = Mathf.Min(best, d);
                        }
                        values[x + VolumeSide * (y + VolumeSide * z)] = best;
                    }
            });
            var texture = new Texture3D(VolumeSide, VolumeSide, VolumeSide, TextureFormat.RFloat, false)
            {
                filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp,
            };
            texture.SetPixelData(values, 0);
            texture.Apply(false, true);
            return texture;
        }

        // ---- rendering ------------------------------------------------------------

        static void Render(bool gi)
        {
            s_Feature.SetActive(gi);
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(s_Camera, request);
            AsyncGPUReadback.WaitAllRequests(); // the screen probe positions drive the radiance cache
        }

        static Color32[] Read()
        {
            var old = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Read.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Read.Apply();
            RenderTexture.active = old;
            return s_Read.GetPixels32();
        }

        static Color32[] Still(string name, bool gi, int warmup)
        {
            for (int i = 0; i < warmup; i++) Render(gi);
            var pixels = Read();
            string folder = Environment.GetEnvironmentVariable("AGES_GI_OUT");
            if (string.IsNullOrEmpty(folder)) folder = "Temp/gi-frames";
            Directory.CreateDirectory(folder);
            File.WriteAllBytes(Path.Combine(folder, name + ".png"), s_Read.EncodeToPNG());
            return pixels;
        }

        // Logs the mean and peak of an internal GI buffer and saves a picture of it (AGES_GI_DEBUG).
        static void Dump(string name, Texture texture)
        {
            string folder = Environment.GetEnvironmentVariable("AGES_GI_DEBUG");
            if (string.IsNullOrEmpty(folder)) return;
            if (texture == null) { Debug.Log($"GI-DEBUG {name}: none"); return; }
            var rt = RenderTexture.GetTemporary(texture.width, texture.height, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            Graphics.Blit(texture, rt);
            var read = new Texture2D(rt.width, rt.height, TextureFormat.RGBAFloat, false, true);
            var old = RenderTexture.active;
            RenderTexture.active = rt;
            read.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            read.Apply();
            RenderTexture.active = old;
            RenderTexture.ReleaseTemporary(rt);
            var pixels = read.GetPixels();
            Color sum = Color.clear;
            float peak = 0;
            foreach (var p in pixels) { sum += p; peak = Mathf.Max(peak, p.maxColorComponent); }
            Debug.Log($"GI-DEBUG {name}: {texture.width}x{texture.height} mean {Rgb(sum / pixels.Length)} peak {peak}");
            Directory.CreateDirectory(folder);
            var picture = new Texture2D(read.width, read.height, TextureFormat.RGBA32, false);
            picture.SetPixels(pixels.Select(p => new Color(p.r, p.g, p.b, 1).gamma).ToArray());
            File.WriteAllBytes(Path.Combine(folder, name + ".png"), picture.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(read);
            UnityEngine.Object.DestroyImmediate(picture);
        }

        // Mean linear colour of the pixels around a world point.
        static Color Patch(Color32[] pixels, Vector3 world)
        {
            Vector3 v = s_Camera.WorldToViewportPoint(world);
            int cx = Mathf.Clamp((int)(v.x * Width), 6, Width - 7), cy = Mathf.Clamp((int)(v.y * Height), 6, Height - 7);
            Color sum = Color.clear;
            for (int y = -6; y <= 6; y++)
                for (int x = -6; x <= 6; x++)
                    sum += ((Color)pixels[(cy + y) * Width + cx + x]).linear;
            return sum / 169f;
        }

        // The camera sees this very point: nothing in front of it, nothing missed.
        static bool Seen(params Vector3[] points)
        {
            Physics.SyncTransforms();
            Vector3 eye = s_Camera.transform.position;
            return points.All(p => Physics.Raycast(eye, p - eye, out var hit, 100) && Vector3.Distance(hit.point, p) < 0.05f);
        }

        static float Lum(Color c) => 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;

        static string Rgb(Color c) => string.Format(CultureInfo.InvariantCulture, "({0:F4}, {1:F4}, {2:F4})", c.r, c.g, c.b);

        static void Stills(AgesGIWorld world)
        {
            // White surfaces the sun never reaches: only bounced and emitted light.
            Vector3 wallLeft = new Vector3(-3.3f, 1.6f, 4), wallRight = new Vector3(3.3f, 1.6f, 4);
            Vector3 lampFloor = new Vector3(2.9f, 0, 3.2f), farFloor = new Vector3(-3.1f, 0, 3.4f);

            Sun(-60);
            var onLeft = Still("01-gi-on-sun-on-red-wall", true, 200);
            var offLeft = Still("02-gi-off-sun-on-red-wall", false, 4);
            s_Sun.enabled = false;
            var lamp = Still("03-gi-on-lamp-only", true, 150);
            s_Sun.enabled = true;
            Sun(0);
            Still("04-gi-on-sun-from-front", true, 150);
            Sun(60);
            var onRight = Still("05-gi-on-sun-on-green-wall", true, 150);
            Still("06-gi-off-sun-on-green-wall", false, 4);

            var info = world.Views().ToList();
            Dump("irradiance", Shader.GetGlobalTexture("_AgesGiIrradiance"));
            if (info.Count > 0)
            {
                Dump("card-albedo", info[0].Albedo);
                Dump("card-emissive", info[0].Emissive);
                Dump("card-depth", info[0].Depth);
            }
            Check("surface cache filled", world.InstanceCount == s_Boxes.Count && info.Count > 0 && info[0].Counts.card_count > 0,
                  $"{world.InstanceCount} instances, {(info.Count > 0 ? info[0].Counts.card_count : 0)} cards");

            Check("sample points visible", Seen(wallLeft, wallRight, lampFloor, farFloor), "raycasts from the camera");
            Color a = Patch(onLeft, wallLeft), b = Patch(offLeft, wallLeft);
            Check("bounce light", Lum(a) > 3 * Lum(b) + 0.003f, $"white back wall GI on {Rgb(a)} off {Rgb(b)}");
            Color g = Patch(onRight, wallRight);
            Check("red bleeding", a.r > 1.5f * a.g, $"white wall by the red wall {Rgb(a)}");
            Check("green bleeding", g.g > 1.5f * g.r, $"white wall by the green wall {Rgb(g)}");
            Color movedLeft = Patch(onRight, wallLeft), movedRight = Patch(onLeft, wallRight);
            Check("indirect follows the sun", a.r / a.g > 1.5f * movedLeft.r / movedLeft.g && g.g / g.r > 1.2f * movedRight.g / movedRight.r,
                  $"sun moved to green: left {Rgb(movedLeft)}; sun on red: right {Rgb(movedRight)}");
            Color near = Patch(lamp, lampFloor), far = Patch(lamp, farFloor);
            Check("emissive lights the room", Lum(near) > 0.002f && Lum(near) > 1.5f * Lum(far) && near.b > near.r,
                  $"floor by lamp {Rgb(near)}, far floor {Rgb(far)}");

            CloseUp();
            Sun(-60);
            Still("07-close-up-shadow-edges", true, 150);
            Sun(35);
            Still("08-close-up-shadow-edges-sun-moved", true, 150);
            WideShot();
        }

        // 28 s wide, steady camera: on, off, on, the sun sweeps across, off, on.
        // Then 8 s close on the shadow edges while the sun moves.
        static void Video(string path)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            const string off = "between(t,5,9)+between(t,23.5,26)";
            const string text = "drawtext=fontsize=36:fontcolor=white:box=1:boxcolor=black@0.6:boxborderw=10:x=30:y=30:";
            var start = new ProcessStartInfo("ffmpeg",
                $"-loglevel error -n -f rawvideo -pix_fmt rgba -s {Width}x{Height} -r {Fps} -i - " +
                $"-vf \"vflip,{text}text='GI ON':enable='not({off})',{text}text='GI OFF':enable='{off}'\" " +
                $"-c:v libx264 -preset medium -crf 18 -threads 4 -pix_fmt yuv420p -movflags +faststart \"{path}\"")
            {
                RedirectStandardInput = true, UseShellExecute = false,
            };
            Sun(-60);
            s_Sun.enabled = true;
            for (int i = 0; i < 200; i++) Render(true);
            var watch = Stopwatch.StartNew();
            using (var ffmpeg = Process.Start(start))
            {
                var bytes = new byte[Width * Height * 4];
                for (int frame = 0; frame < 36 * Fps; frame++)
                {
                    float t = frame / (float)Fps;
                    if (frame == 28 * Fps)
                    {
                        CloseUp();
                        Sun(-60);
                        for (int i = 0; i < 150; i++) Render(true); // settle after the cut
                    }
                    Sun(t < 28 ? Mathf.Lerp(-60, 60, Mathf.InverseLerp(12, 23, t))
                               : Mathf.Lerp(-60, 35, Mathf.InverseLerp(29, 36, t)));
                    Render(!(t >= 5 && t < 9 || t >= 23.5f && t < 26));
                    Read();
                    s_Read.GetRawTextureData<byte>().CopyTo(bytes);
                    ffmpeg.StandardInput.BaseStream.Write(bytes, 0, bytes.Length);
                }
                ffmpeg.StandardInput.Close();
                ffmpeg.WaitForExit();
                Check("video", ffmpeg.ExitCode == 0 && File.Exists(path),
                      $"{path}, {36 * Fps} frames, {watch.Elapsed.TotalMilliseconds / (36 * Fps):F1} ms/frame render, readback and encode");
            }
        }
    }
}
