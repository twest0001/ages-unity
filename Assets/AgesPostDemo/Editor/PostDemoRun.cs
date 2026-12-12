// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): shader gate, validators, demo scene, image checks, stills and video frames
// under Library/PostDemo/.   -executeMethod Ages.Post.Demo.PostDemoRun.Run
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Post.Editor;
using Ages.Post.Rendering;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Post.Demo
{
    public static class PostDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, ClipSeconds = 10;
        const string Folder = "Assets/AgesPostDemo/";
        const string Package = "Packages/com.twest.ages.post/";
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else
            {
                _failures++;
                Debug.LogError($"AGES-FAIL {name} | {detail}");
            }
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Shaders();
                bool valid = true;
                try { AgesPostValidators.RunAll(); } catch (Exception e) { valid = false; Debug.LogError(e.Message); }
                Check("post.validators", valid, "library and exposure shader");
                if (_failures > 0) throw new Exception("gate failed, stopping early");
                Record();
            }
            catch (Exception e)
            {
                Check("post.demo", false, e.ToString());
            }
            finally
            {
                AgesPostRendererFeature.DeltaTimeOverride = 0f;
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE post | {_failures} failures");
            // AGES_CHAIN=1: the combined batch runner (Assets/AgesBatch) reads the failure count itself and exits once.
            if (Environment.GetEnvironmentVariable("AGES_CHAIN") != "1") EditorApplication.Exit(_failures == 0 ? 0 : 1);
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

        static void Shaders()
        {
            const string broken = Folder + "BrokenGate.compute";
            File.WriteAllText(broken, "#pragma kernel K\n[numthreads(1,1,1)] void K() { undefined_thing = 1; }\n");
            AssetDatabase.ImportAsset(broken, ImportAssetOptions.ForceSynchronousImport);
            Check("post.shader_gate_can_fail", !Compiles(AssetDatabase.LoadAssetAtPath<ComputeShader>(broken), 0), "broken kernel rejected");
            AssetDatabase.DeleteAsset(broken);

            int compiled = 0, bad = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:ComputeShader", new[] { Package + "Shaders" }))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                var kernels = File.ReadAllText(path).Split('\n').Where(l => l.StartsWith("#pragma kernel ")).Select(l => l.Substring(15).Trim()).ToArray();
                for (int k = 0; k < kernels.Length; k++)
                {
                    compiled++;
                    if (Compiles(shader, k)) continue;
                    bad++;
                    Debug.LogError($"kernel failed: {path} {kernels[k]}");
                }
            }
            var flares = AssetDatabase.LoadAssetAtPath<Shader>(Package + "Shaders/Unity/AgesPostLensFlares.shader");
            var material = new Material(flares);
            for (int pass = 0; pass < material.passCount; pass++) ShaderUtil.CompilePass(material, pass, true);
            Check("post.shaders", bad == 0 && compiled >= 9 && !ShaderUtil.ShaderHasError(flares),
                  $"{compiled} kernels, {bad} failed, flare shader error {ShaderUtil.ShaderHasError(flares)}");
            Object.DestroyImmediate(material);
        }

        static Material Lit(string name, Color color, float smoothness, Color? emission = null)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            if (emission.HasValue)
            {
                material.EnableKeyword("_EMISSION");
                material.SetColor("_EmissionColor", emission.Value);
                material.globalIlluminationFlags = MaterialGlobalIlluminationFlags.None;
            }
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static GameObject Solid(PrimitiveType type, Vector3 position, Vector3 scale, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.position = position;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.ForwardPlus;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var serialized = new SerializedObject(asset);
            var list = serialized.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            serialized.FindProperty("m_DefaultRendererIndex").intValue = 0;
            void Set(string name, int value)
            {
                var p = serialized.FindProperty(name);
                if (p == null) Debug.LogWarning("no URP property " + name); else p.intValue = value;
            }
            Set("m_MainLightShadowmapResolution", 4096);
            Set("m_ShadowCascadeCount", 4);
            Set("m_SoftShadowQuality", 3);
            var soft = serialized.FindProperty("m_SoftShadowsSupported");
            if (soft != null) soft.boolValue = true;
            var distance = serialized.FindProperty("m_ShadowDistance");
            if (distance != null) distance.floatValue = 40f;
            var hdr = serialized.FindProperty("m_SupportsHDR");
            if (hdr != null) hdr.boolValue = true;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
            // The real setup path: the menu command adds the feature to the active asset's renderers.
            PostSetup.InstallFeature();
            AssetDatabase.SaveAssets();
            return asset;
        }

        static AgesAutoExposure _exposure;
        static AgesLocalExposure _local;
        static AgesLensFlares _flares;
        static AgesDepthOfField _dof;
        static AgesConvolutionBloom _bloom;
        static Camera _camera;

        static Camera Scene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.02f, 0.022f, 0.03f);
            RenderSettings.skybox = null;
            RenderSettings.reflectionIntensity = 0f;

            var wall = Lit("Wall", new Color(0.62f, 0.58f, 0.52f), 0.15f);
            var ground = Lit("Ground", new Color(0.5f, 0.55f, 0.4f), 0.1f);
            var red = Lit("Red", new Color(0.8f, 0.15f, 0.1f), 0.4f);
            var blue = Lit("Blue", new Color(0.12f, 0.3f, 0.8f), 0.4f);
            var lamp = new Material(Shader.Find("Universal Render Pipeline/Unlit")) { name = "Lamp" };
            lamp.SetColor("_BaseColor", new Color(1f, 0.9f, 0.7f) * 15f);
            AssetDatabase.CreateAsset(lamp, Folder + "Lamp.mat");

            // A dark room, x -3..3, z -8..6, with a doorway in the far wall opening on a sunlit yard.
            Solid(PrimitiveType.Cube, new Vector3(0f, -0.1f, -1f), new Vector3(6.4f, 0.2f, 14.4f), wall);
            Solid(PrimitiveType.Cube, new Vector3(0f, 3.3f, -1f), new Vector3(6.4f, 0.2f, 14.4f), wall);
            Solid(PrimitiveType.Cube, new Vector3(-3.1f, 1.6f, -1f), new Vector3(0.2f, 3.2f, 14.4f), wall);
            Solid(PrimitiveType.Cube, new Vector3(3.1f, 1.6f, -1f), new Vector3(0.2f, 3.2f, 14.4f), wall);
            Solid(PrimitiveType.Cube, new Vector3(0f, 1.6f, -8.1f), new Vector3(6.4f, 3.2f, 0.2f), wall);
            Solid(PrimitiveType.Cube, new Vector3(-2.1f, 1.6f, 6.1f), new Vector3(1.8f, 3.2f, 0.2f), wall);
            Solid(PrimitiveType.Cube, new Vector3(2.1f, 1.6f, 6.1f), new Vector3(1.8f, 3.2f, 0.2f), wall);
            Solid(PrimitiveType.Cube, new Vector3(0f, 2.95f, 6.1f), new Vector3(2.4f, 0.5f, 0.2f), wall);
            Solid(PrimitiveType.Cube, new Vector3(0f, -0.1f, 20f), new Vector3(40f, 0.2f, 28f), ground);
            // Furniture inside, so the dark half has detail to lift.
            Solid(PrimitiveType.Cube, new Vector3(-2.1f, 0.5f, -4f), new Vector3(1.2f, 1f, 1.2f), red);
            Solid(PrimitiveType.Cube, new Vector3(2.1f, 0.4f, -1.5f), new Vector3(1.2f, 0.8f, 2.4f), blue);
            Solid(PrimitiveType.Sphere, new Vector3(-1.8f, 0.45f, 1.5f), Vector3.one * 0.9f, wall);
            // The yard: pillars and a bright lamp the camera looks at through the door.
            for (int i = 0; i < 4; i++)
                Solid(PrimitiveType.Cylinder, new Vector3(-4f + i * 2.6f, 1.2f, 11f + i * 1.5f), new Vector3(0.8f, 1.2f, 0.8f), i % 2 == 0 ? red : blue);
            Solid(PrimitiveType.Sphere, new Vector3(1.4f, 2.4f, 16f), Vector3.one * 0.9f, lamp);
            Solid(PrimitiveType.Sphere, new Vector3(-2.2f, 3.4f, 18f), Vector3.one * 0.6f, lamp);

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 3.2f;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48f, 20f, 0f);
            var dim = new GameObject("Dim").AddComponent<Light>();
            dim.type = LightType.Point;
            dim.intensity = 2.5f;
            dim.range = 8f;
            dim.color = new Color(1f, 0.7f, 0.45f);
            dim.shadows = LightShadows.Soft;
            dim.transform.position = new Vector3(0f, 2.6f, -6f);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            _camera = cameraObject.AddComponent<Camera>();
            _camera.fieldOfView = 60f;
            _camera.nearClipPlane = 0.1f;
            _camera.farClipPlane = 80f;
            _camera.clearFlags = CameraClearFlags.SolidColor;
            _camera.backgroundColor = new Color(0.45f, 0.62f, 0.9f);
            _camera.allowHDR = true;
            var extra = _camera.GetUniversalAdditionalCameraData();
            extra.renderPostProcessing = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;

            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tonemapping = profile.Add<Tonemapping>(true);
            tonemapping.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tonemapping, profile);
            _exposure = profile.Add<AgesAutoExposure>(true);
            _local = profile.Add<AgesLocalExposure>(true);
            _flares = profile.Add<AgesLensFlares>(true);
            _dof = profile.Add<AgesDepthOfField>(true);
            _bloom = profile.Add<AgesConvolutionBloom>(true);
            foreach (var c in new VolumeComponent[] { _exposure, _local, _flares, _dof, _bloom }) AssetDatabase.AddObjectToAsset(c, profile);
            _exposure.enable.value = _local.enable.value = _flares.enable.value = false;
            _dof.enable.value = _bloom.enable.value = false;
            _exposure.speedUp.value = 2f;
            _exposure.speedDown.value = 1.5f;
            _exposure.compensation.value = 0.5f;
            var volume = new GameObject("Volume").AddComponent<Volume>();
            volume.isGlobal = true;
            volume.sharedProfile = profile;
            EditorSceneManager.SaveScene(scene, Folder + "PostDemo.unity");
            return _camera;
        }

        static RenderTexture _target, _hdr;
        static Texture2D _pixels;

        // The camera renders to a half float target, so the scene colour the passes read is not clamped.
        static void Render()
        {
            RenderPipeline.SubmitRenderRequest(_camera, new RenderPipeline.StandardRequest { destination = _hdr });
            Graphics.Blit(_hdr, _target);
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        static double Mean(int x0, int y0, int w, int h)
        {
            var raw = _pixels.GetRawTextureData<byte>();
            double sum = 0; int n = 0;
            for (int y = y0; y < y0 + h; y++)
                for (int x = x0; x < x0 + w; x++) { int i = (y * Width + x) * 3; sum += raw[i] + raw[i + 1] + raw[i + 2]; n += 3; }
            return sum / n;
        }

        // Clip time t in 0..10: hold 1 s, dolly 9 s.
        static void Pose(float t)
        {
            float u = Mathf.Clamp01((t - 1f) / 9f);
            _camera.transform.position = new Vector3(0f, 1.6f, Mathf.Lerp(-7f, 4.2f, u));
            _camera.transform.rotation = Quaternion.Euler(3f, 0f, 0f);
        }

        static void Mode(int clip)
        {
            _exposure.enable.value = clip >= 1;
            _local.enable.value = clip >= 1;
            _flares.enable.value = clip >= 2;
            _dof.enable.value = _bloom.enable.value = false;
        }

        // Mean absolute luma step between neighbouring pixels: how sharp a region is.
        static double Sharpness(int x0, int y0, int w, int h)
        {
            var raw = _pixels.GetRawTextureData<byte>();
            double sum = 0; int n = 0;
            for (int y = y0; y < y0 + h; y++)
                for (int x = x0; x < x0 + w - 1; x++)
                {
                    int i = (y * Width + x) * 3, j = i + 3;
                    sum += Math.Abs(raw[i] + raw[i + 1] + raw[i + 2] - raw[j] - raw[j + 1] - raw[j + 2]);
                    n++;
                }
            return sum / n;
        }

        // Mean of the darker half of a region: bloom lifts what is around a light, a flat gain would lift all of it.
        static double DarkHalfMean(int x0, int y0, int w, int h)
        {
            var raw = _pixels.GetRawTextureData<byte>();
            var values = new List<int>();
            for (int y = y0; y < y0 + h; y++)
                for (int x = x0; x < x0 + w; x++) { int i = (y * Width + x) * 3; values.Add(raw[i] + raw[i + 1] + raw[i + 2]); }
            values.Sort();
            return values.Take(values.Count / 2).Average();
        }

        static void Settle(int frames) { for (int i = 0; i < frames; i++) Render(); }

        static void Record()
        {
            Pipeline();
            Scene();
            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/PostDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _hdr = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGBHalf);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");
            AgesPostRendererFeature.DeltaTimeOverride = 1f / Fps;
            int roomX = Width / 4, roomY = Height / 2, roomW = Width / 2, roomH = Height / 4;

            // Dark start pose: exposure, then local exposure alone.
            Pose(0f);
            Mode(0);
            Settle(8);
            double roomOff = Mean(roomX, roomY, roomW, roomH);
            _local.enable.value = true;
            Settle(8);
            double roomLocal = Mean(roomX, roomY, roomW, roomH);
            File.WriteAllBytes(output + "/check_local_only.png", _pixels.EncodeToPNG());
            Check("post.local_exposure_alone_changes_image", Math.Abs(roomLocal - roomOff) > 1.0, $"mean {roomOff:0.0} off, {roomLocal:0.0} local exposure only");
            Mode(1);
            Settle(150);
            double roomOn = Mean(roomX, roomY, roomW, roomH);
            File.WriteAllBytes(output + "/check_exposure_on.png", _pixels.EncodeToPNG());
            Check("post.exposure_lifts_dark_room", roomOn > roomOff + 8, $"mean {roomOff:0.0} off, {roomOn:0.0} on");

            // Flares at the defaults, near the lamps; exposure settled so only the flares change.
            Pose(9.9f);
            Mode(2);
            _flares.intensity.value = 0f;
            Settle(120);
            double noFlare = Mean(600, 300, 800, 500);
            _flares.intensity.value = ScriptableObject.CreateInstance<AgesLensFlares>().intensity.value;
            Settle(4);
            double withFlare = Mean(600, 300, 800, 500);
            File.WriteAllBytes(output + "/check_flares_on.png", _pixels.EncodeToPNG());
            Check("post.flares_add_light", withFlare > noFlare + 0.1 && withFlare < noFlare + 8.0, $"mean {noFlare:0.00} without, {withFlare:0.00} with (defaults)");

            // Before and after: the old look (full table, intensity 1, halo 3, threshold 4) against the new defaults.
            var after = ScriptableObject.CreateInstance<AgesLensFlares>();
            foreach (var pose in new[] { 9.5f, 2.5f })
            {
                Pose(pose);
                string suffix = pose > 5f ? "" : "_door";
                _flares.intensity.value = 1f; _flares.bokehSize.value = 3f; _flares.threshold.value = 4f;
                _flares.ghostCount.value = 8; _flares.ghostScale.value = 1f;
                Settle(90);
                File.WriteAllBytes($"{output}/post_flare_before{suffix}.png", _pixels.EncodeToPNG());
                _flares.intensity.value = after.intensity.value; _flares.bokehSize.value = after.bokehSize.value; _flares.threshold.value = after.threshold.value;
                _flares.ghostCount.value = after.ghostCount.value; _flares.ghostScale.value = after.ghostScale.value;
                Settle(4);
                File.WriteAllBytes($"{output}/post_flare_after{suffix}.png", _pixels.EncodeToPNG());
            }
            Mode(0);
            Pose(0f);
            Settle(8);

            // Depth of field: a wide open lens focused half a metre away softens the lit yard.
            _exposure.enable.value = _local.enable.value = false;
            _dof.enable.value = false;
            Settle(3);
            double yardSharp = Sharpness(700, 380, 520, 260);
            File.WriteAllBytes(output + "/check_dof_off.png", _pixels.EncodeToPNG());
            _dof.enable.value = true;
            _dof.focalDistance.value = 0.5f;
            _dof.aperture.value = 1f;
            Settle(3);
            double yardBlurred = Sharpness(700, 380, 520, 260);
            File.WriteAllBytes(output + "/check_dof_on.png", _pixels.EncodeToPNG());
            Check("post.dof_softens_far_yard", yardBlurred < 0.8 * yardSharp, $"edge step {yardSharp:0.00} sharp, {yardBlurred:0.00} with depth of field");
            _dof.enable.value = false;

            // Convolution bloom: light spreads out of the lamps into the dark around them.
            Pose(9.9f);
            Mode(2);
            _flares.enable.value = false;
            Settle(120);
            double darkOff = DarkHalfMean(600, 300, 800, 500);
            _bloom.enable.value = true;
            Settle(4);
            double darkOn = DarkHalfMean(600, 300, 800, 500);
            File.WriteAllBytes(output + "/check_bloom_on.png", _pixels.EncodeToPNG());
            Check("post.bloom_lifts_dark_around_lights", darkOn > darkOff + 0.5, $"dark half mean {darkOff:0.00} off, {darkOn:0.00} with bloom");
            _bloom.enable.value = false;
            Mode(0);
            Pose(0f);
            Settle(8);

            if (Environment.GetEnvironmentVariable("AGES_POST_NOVIDEO") == "1") return;
            int frame = 0;
            float[] stillTimes = { 0.5f, 6f, 9.5f };
            for (int clip = 0; clip < 3; clip++)
            {
                Mode(clip);
                for (int f = 0; f < ClipSeconds * Fps; f++)
                {
                    Pose(f / (float)Fps);
                    Render();
                    File.WriteAllBytes($"{output}/video/frame_{frame:D5}.png", _pixels.EncodeToPNG());
                    frame++;
                    foreach (var st in stillTimes)
                        if (f == Mathf.RoundToInt(st * Fps)) File.WriteAllBytes($"{output}/stills/clip{clip}_t{st:0.0}.png", _pixels.EncodeToPNG());
                }
            }
            Check("post.video_frames", frame == 3 * ClipSeconds * Fps, $"{frame} frames");
        }
    }
}
