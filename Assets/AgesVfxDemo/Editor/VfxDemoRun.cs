// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): shader gate, the vfx validator, a small demo scene and its frames
// under Library/VfxDemo/frames/.
//   -executeMethod Ages.Vfx.Demo.VfxDemoRun.Run
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Vfx;
using Ages.Vfx.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Vfx.Demo
{
    public static class VfxDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 20, PreRollSeconds = 4;
        const string Folder = "Assets/AgesVfxDemo/";
        const string Package = "Packages/com.twest.ages.vfx/";
        static int _failures, _validatorFailures, _validatorPasses;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else
            {
                _failures++;
                Debug.LogError($"AGES-FAIL {name} | {detail}");
            }
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (message.StartsWith("AGES-FAIL")) _validatorFailures++;
            else if (message.StartsWith("AGES-PASS")) _validatorPasses++;
        }

        public static void Run()
        {
            _oldDefault = GraphicsSettings.defaultRenderPipeline;
            _oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                // AGES_DEMO_ONLY=1 skips the gates (already passed on unchanged inputs) and only records.
                if (Environment.GetEnvironmentVariable("AGES_DEMO_ONLY") != "1")
                {
                    Shaders();
                    if (_failures > 0) throw new Exception("shader gate failed, stopping early");
                    Application.logMessageReceived += OnLog;
                    VfxValidator.Run();
                    Application.logMessageReceived -= OnLog;
                    Check("vfx.validator", _validatorFailures == 0 && _validatorPasses >= 2, $"{_validatorPasses} passed, {_validatorFailures} failed");
                }
                // One frame per editor update: queued Graphics.Render* draws belong to one frame each.
                _routine = Record();
                EditorApplication.update += Step;
                return;
            }
            catch (Exception e)
            {
                Check("vfx.demo", false, e.ToString());
            }
            Finish();
        }

        static RenderPipelineAsset _oldDefault, _oldQuality;
        static IEnumerator _routine;

        static void Step()
        {
            try
            {
                if (_routine.MoveNext()) return;
            }
            catch (Exception e)
            {
                Check("vfx.demo", false, e.ToString());
            }
            Finish();
        }

        static void Finish()
        {
            EditorApplication.update -= Step;
            VfxWorld.FixedDeltaTime = null;
            GraphicsSettings.defaultRenderPipeline = _oldDefault;
            QualitySettings.renderPipeline = _oldQuality;
            Debug.Log($"AGES-DONE vfx | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static bool Compiles(ComputeShader shader, int kernel, string[] keywords)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                new object[] { shader, kernel, keywords, GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
            foreach (var message in info.Messages ?? new ShaderMessage[0])
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    Debug.LogError($"{shader.name}: {message.message} {message.file}:{message.line}");
            return info.ShaderData != null && info.ShaderData.Length > 0;
        }

        static void Shaders()
        {
            // The gate must be able to fail.
            const string broken = Folder + "BrokenGate.compute";
            File.WriteAllText(broken, "#pragma kernel K\n[numthreads(1,1,1)] void K() { undefined_thing = 1; }\n");
            AssetDatabase.ImportAsset(broken, ImportAssetOptions.ForceSynchronousImport);
            Check("vfx.shader_gate_can_fail", !Compiles(AssetDatabase.LoadAssetAtPath<ComputeShader>(broken), 0, new string[0]), "broken kernel rejected");
            AssetDatabase.DeleteAsset(broken);

            var path = Package + "Shaders/Unity/Resources/AgesVfxSimulate.compute";
            var compute = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            var kernels = File.ReadAllLines(path).Where(l => l.StartsWith("#pragma kernel ")).ToArray();
            int bad = 0;
            for (int k = 0; k < kernels.Length; k++)
                if (!Compiles(compute, k, new string[0])) { bad++; Debug.LogError("kernel failed: " + kernels[k]); }
            var sprite = Resources.Load<Shader>("AgesVfxSprite");
            var mesh = Resources.Load<Shader>("AgesVfxMesh");
            bool shaderError = sprite == null || mesh == null || ShaderUtil.ShaderHasError(sprite) || ShaderUtil.ShaderHasError(mesh);
            Check("vfx.shaders", bad == 0 && kernels.Length >= 1 && !shaderError,
                  $"{kernels.Length} compute kernels, {bad} failed, sprite/mesh shader error {shaderError}");
        }

        // ------------------------------------------------------------------ effects

        static Material Unlit(string name, string shader, bool additive, Color tint)
        {
            var material = new Material(Resources.Load<Shader>(shader)) { name = name };
            material.SetColor("_BaseColor", tint);
            if (additive)
            {
                material.SetFloat("_SrcBlend", (float)BlendMode.SrcAlpha);
                material.SetFloat("_DstBlend", (float)BlendMode.One);
            }
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static Gradient Fade(params (float t, Color c)[] keys)
        {
            var g = new Gradient();
            g.SetKeys(keys.Select(k => new GradientColorKey(new Color(k.c.r, k.c.g, k.c.b), k.t)).ToArray(),
                      keys.Select(k => new GradientAlphaKey(k.c.a, k.t)).ToArray());
            return g;
        }

        static VfxEffect Save(string name, params VfxEmitter[] emitters)
        {
            var effect = ScriptableObject.CreateInstance<VfxEffect>();
            effect.emitters.Clear();
            effect.emitters.AddRange(emitters);
            AssetDatabase.CreateAsset(effect, Folder + name + ".asset");
            return effect;
        }

        static VfxEmitter Fountain(VfxSimTarget target, Material material) => new VfxEmitter
        {
            name = "Fountain", simulation = target, maxParticles = 600, rateMin = 110f, rateMax = 110f,
            lifetimeMin = 1.7f, lifetimeMax = 2.0f, uniformSize = true, sizeMin = Vector2.one * 0.2f, sizeMax = Vector2.one * 0.3f,
            coneVelocity = true, coneAxis = Vector3.up, coneAngle = 26f, coneSpeedMin = 6.5f, coneSpeedMax = 8.5f,
            gravity = new Vector3(0f, -9.81f, 0f), dragMin = 0.05f, dragMax = 0.15f,
            uniformColor = true, colorMin = new Color(1f, 0.55f, 0.15f), colorMax = new Color(0.25f, 0.65f, 1f),
            useColorOverLife = true,
            colorOverLife = Fade((0f, new Color(1f, 1f, 1f, 0.9f)), (0.7f, new Color(1f, 1f, 1f, 0.8f)), (1f, new Color(1f, 1f, 1f, 0f))),
            useSizeOverLife = true, sizeOverLife = AnimationCurve.Linear(0f, 1f, 1f, 0.5f),
            material = material, bounds = new Bounds(new Vector3(0f, 2.5f, 0f), new Vector3(8f, 8f, 8f)),
        };

        static VfxEffect Fireworks(Material material)
        {
            var e = new VfxEmitter
            {
                name = "Sparks", simulation = VfxSimTarget.Gpu, maxParticles = 800, rateMin = 0f, rateMax = 0f, loopDuration = 2.8f,
                lifetimeMin = 1.5f, lifetimeMax = 2.1f, sizeMin = Vector2.one * 0.07f, sizeMax = Vector2.one * 0.11f,
                coneVelocity = false, pointVelocity = true, pointOrigin = Vector3.zero, pointSpeedMin = 3.0f, pointSpeedMax = 6.5f,
                gravity = new Vector3(0f, -3.5f, 0f), dragMin = 1.1f, dragMax = 1.8f,
                useColorOverLife = true,
                colorOverLife = Fade((0f, new Color(1f, 0.95f, 0.7f, 1f)), (0.4f, new Color(1f, 0.45f, 0.1f, 1f)), (1f, new Color(0.8f, 0.1f, 0.05f, 0f))),
                uniformColor = true, colorMin = new Color(1f, 0.5f, 0.2f), colorMax = new Color(0.4f, 0.8f, 1f),
                facing = VfxFacing.Velocity, velocityStretch = 0.07f, material = material,
                bounds = new Bounds(Vector3.zero, new Vector3(14f, 14f, 14f)),
            };
            e.shape.type = VfxShapeType.Sphere;
            e.shape.size = Vector3.one * 0.1f;
            e.bursts.Clear();
            e.bursts.Add(new VfxBurst { time = 0f, countMin = 260, countMax = 260 });
            e.bursts.Add(new VfxBurst { time = 0.35f, countMin = 90, countMax = 90 });
            return Save("Fireworks", e);
        }

        static Mesh CubeMesh()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            return mesh;
        }

        static VfxEffect Debris(Material material)
        {
            var e = new VfxEmitter
            {
                name = "Debris", simulation = VfxSimTarget.Cpu, maxParticles = 200, rateMin = 0f, rateMax = 0f, loopDuration = 2.4f,
                lifetimeMin = 1.8f, lifetimeMax = 2.2f, renderer = VfxRenderer.Mesh, mesh = CubeMesh(),
                coneVelocity = true, coneAxis = Vector3.up, coneAngle = 50f, coneSpeedMin = 4f, coneSpeedMax = 7f,
                gravity = new Vector3(0f, -9.81f, 0f), meshScaleMin = Vector3.one * 0.12f, meshScaleMax = Vector3.one * 0.26f,
                meshSpinMin = new Vector3(-540f, -540f, -540f), meshSpinMax = new Vector3(540f, 540f, 540f),
                useMeshScaleOverLife = true, meshScaleOverLife = AnimationCurve.Linear(0f, 1f, 1f, 0.15f),
                colorMin = new Color(0.9f, 0.3f, 0.08f), colorMax = new Color(1f, 0.85f, 0.2f), uniformColor = true,
                material = material, bounds = new Bounds(new Vector3(0f, 1.5f, 0f), new Vector3(10f, 8f, 10f)),
            };
            e.shape.type = VfxShapeType.Sphere;
            e.shape.size = Vector3.one * 0.15f;
            e.bursts.Clear();
            e.bursts.Add(new VfxBurst { time = 0f, countMin = 45, countMax = 45 });
            return Save("Debris", e);
        }

        static VfxEffect Smoke(Material material) => Save("Smoke", new VfxEmitter
        {
            name = "Smoke", simulation = VfxSimTarget.Gpu, maxParticles = 400, rateMin = 32f, rateMax = 32f,
            lifetimeMin = 4.0f, lifetimeMax = 5.0f, sizeMin = Vector2.one * 0.9f, sizeMax = Vector2.one * 1.2f,
            rotationMin = 0f, rotationMax = 360f, rotationRateMin = -20f, rotationRateMax = 20f,
            coneVelocity = true, coneAxis = Vector3.up, coneAngle = 10f, coneSpeedMin = 0.9f, coneSpeedMax = 1.4f,
            gravity = new Vector3(0f, 0.35f, 0f), dragMin = 0.35f, dragMax = 0.55f, windScale = 1f,
            useColorOverLife = true,
            colorOverLife = Fade((0f, new Color(0.55f, 0.55f, 0.58f, 0f)), (0.15f, new Color(0.55f, 0.55f, 0.58f, 0.55f)), (1f, new Color(0.3f, 0.3f, 0.33f, 0f))),
            useSizeOverLife = true, sizeOverLife = AnimationCurve.Linear(0f, 0.4f, 1f, 2.2f),
            material = material, bounds = new Bounds(new Vector3(0f, 4f, 0f), new Vector3(16f, 12f, 12f)),
        });

        // ------------------------------------------------------------------ scene

        static Material Lit(string name, Color color, float smoothness)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static void Solid(PrimitiveType type, Vector3 position, Vector3 scale, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.SetPositionAndRotation(position, Quaternion.identity);
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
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
            var so = new SerializedObject(asset);
            var list = so.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            so.FindProperty("m_MainLightShadowsSupported").boolValue = true;
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_ShadowDistance").floatValue = 40f;
            so.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.1f, 0.25f, 0.5f);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3; // High
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            return asset;
        }

        static readonly List<VfxInstance> Instances = new List<VfxInstance>();
        static VfxInstance _smoke;
        static GameObject _effectsRoot;

        static void Place(string name, VfxEffect effect, Vector3 position, Material pedestal)
        {
            var go = new GameObject(name);
            go.transform.SetParent(_effectsRoot.transform, false);
            go.transform.position = position;
            var instance = go.AddComponent<VfxInstance>();
            instance.effect = effect;
            instance.seed = 7;
            Instances.Add(instance);
            if (name == "Smoke") _smoke = instance;
            Label(name == "Fountain GPU" ? "Fountain: GPU simulation" : name == "Fountain CPU" ? "Fountain: CPU simulation, same seed"
                : name == "Sparks" ? "Sparks: bursts, loops, velocity-aligned (GPU)" : name == "Debris" ? "Mesh debris (CPU)"
                : name == "Smoke" ? "Smoke + changing wind (GPU)" : name, new Vector3(position.x, 0.12f, -3.6f));
            if (pedestal != null)
                Solid(PrimitiveType.Cylinder, new Vector3(position.x, position.y * 0.5f - 0.05f, position.z), new Vector3(0.9f, position.y * 0.5f, 0.9f), pedestal);
        }

        static void Label(string text, Vector3 position)
        {
            var go = new GameObject("Label " + text);
            go.transform.position = position;
            go.transform.rotation = Quaternion.Euler(52f, 0f, 0f);
            var mesh = go.AddComponent<TextMesh>();
            mesh.text = text.Replace(": ", ":\n");
            mesh.characterSize = 0.028f;
            mesh.fontSize = 64;
            mesh.anchor = TextAnchor.MiddleCenter;
            mesh.alignment = TextAlignment.Center;
            mesh.color = Color.white;
            mesh.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            go.GetComponent<MeshRenderer>().sharedMaterial = mesh.font.material;
        }

        static Camera Scene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.10f, 0.11f, 0.15f);
            RenderSettings.skybox = null;

            var floor = Lit("Floor", new Color(0.32f, 0.33f, 0.36f), 0.35f);
            var stone = Lit("Stone", new Color(0.55f, 0.52f, 0.48f), 0.2f);
            Solid(PrimitiveType.Cube, new Vector3(0f, -0.5f, 2f), new Vector3(40f, 1f, 18f), floor);
            Solid(PrimitiveType.Cube, new Vector3(0f, 8f, 9.5f), new Vector3(40f, 17f, 0.5f), floor); // back wall catches the shadows
            foreach (float x in new[] { -9.5f, -5.2f, -1.2f, 3.2f, 7.0f })
                Solid(PrimitiveType.Cube, new Vector3(x, 1.4f, 5.0f), new Vector3(0.6f, 2.8f, 0.6f), stone);
            Solid(PrimitiveType.Sphere, new Vector3(-1.2f, 0.5f, -2.8f), Vector3.one, stone);
            Solid(PrimitiveType.Sphere, new Vector3(5.2f, 0.4f, -2.5f), Vector3.one * 0.8f, stone);

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.93f, 0.82f);
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(38f, 28f, 0f);

            _effectsRoot = new GameObject("Effects");
            Instances.Clear();
            var sparkTint = new Color(0.85f, 0.85f, 0.85f, 1f);
            var glow = Unlit("Glow", "AgesVfxSprite", false, Color.white);
            var spark = Unlit("Spark", "AgesVfxSprite", true, new Color(1.3f, 1.3f, 1.3f, 1f));
            var puff = Unlit("Puff", "AgesVfxSprite", false, Color.white);
            var chunk = Unlit("Chunk", "AgesVfxMesh", false, new Color(1.4f, 1.4f, 1.4f, 1f));
            var gpuFountain = Save("FountainGpu", Fountain(VfxSimTarget.Gpu, glow));
            var cpuFountain = Save("FountainCpu", Fountain(VfxSimTarget.Cpu, glow));
            Place("Fountain GPU", gpuFountain, new Vector3(-7.0f, 0.7f, 0f), stone);
            Place("Fountain CPU", cpuFountain, new Vector3(-3.4f, 0.7f, 0f), stone);
            Place("Sparks", Fireworks(spark), new Vector3(0.8f, 4.2f, 0f), null);
            Place("Debris", Debris(chunk), new Vector3(4.6f, 0.7f, 0f), stone);
            Place("Smoke", Smoke(puff), new Vector3(7.6f, 0.2f, 0f), null);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0.5f, 3.6f, -15.5f);
            camera.transform.LookAt(new Vector3(0.5f, 2.6f, 0f));
            camera.fieldOfView = 42f;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 80f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.02f, 0.02f, 0.04f);
            camera.allowHDR = true;
            var data = camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tone = profile.Add<Tonemapping>(true);
            tone.mode.value = TonemappingMode.ACES;
            var bloom = profile.Add<Bloom>(true);
            bloom.threshold.overrideState = true; bloom.threshold.value = 1.4f;
            bloom.intensity.overrideState = true; bloom.intensity.value = 0.5f;
            AssetDatabase.AddObjectToAsset(tone, profile);
            AssetDatabase.AddObjectToAsset(bloom, profile);
            new GameObject("Volume").AddComponent<Volume>().sharedProfile = profile;

            EditorSceneManager.SaveScene(scene, Folder + "VfxDemo.unity");
            return camera;
        }

        // ------------------------------------------------------------------ frames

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

        static double Brightness()
        {
            double sum = 0;
            var raw = _pixels.GetRawTextureData<byte>();
            for (int i = 0; i < raw.Length; i += 7) sum += raw[i];
            return sum / (raw.Length / 7);
        }

        static void Frame(Camera camera, float time)
        {
            if (_smoke != null) _smoke.wind = new Vector3(2.2f * Mathf.Sin(time * 0.45f), 0f, 0f);
            VfxWorld.Tick();
            Render(camera);
        }

        static IEnumerator Record()
        {
            var asset = Pipeline();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
            var camera = Scene();
            // Only this recorder ticks the world: the hidden runner would step it a second time.
            foreach (var behaviour in Object.FindObjectsByType<MonoBehaviour>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (behaviour != null && behaviour.GetType().Name == "VfxRunner") behaviour.enabled = false;
            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/VfxDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/frames");

            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");

            VfxWorld.FixedDeltaTime = 1f / Fps;
            float time = 0f;
            uint maxSlots = 0, maxInstances = 0, dropped = 0;
            for (int f = 0; f < PreRollSeconds * Fps; f++, time += 1f / Fps) { Frame(camera, time); yield return null; }

            double lit = 0;
            for (int f = 0; f < Fps * Seconds; f++, time += 1f / Fps)
            {
                Frame(camera, time);
                var stats = VfxWorld.LastStats;
                maxSlots = Math.Max(maxSlots, stats.slot_count);
                maxInstances = Math.Max(maxInstances, stats.instance_count);
                dropped += stats.dropped_groups;
                if (f == 5 * Fps) lit = Brightness();
                File.WriteAllBytes($"{output}/frames/frame_{f:D5}.png", _pixels.EncodeToPNG());
                yield return null;
            }
            Check("vfx.world_ran", maxInstances == 5 && maxSlots > 300 && dropped == 0,
                  $"{maxInstances} instances, up to {maxSlots} slots, {dropped} dropped groups");

            // Without the effects the same frame must be darker: the particles are what lights it.
            _effectsRoot.SetActive(false);
            yield return null;
            Frame(camera, time);
            double bare = Brightness();
            Check("vfx.draws_particles", lit > bare + 0.5, $"mean {bare:0.00} without effects, {lit:0.00} with");
        }
    }
}
