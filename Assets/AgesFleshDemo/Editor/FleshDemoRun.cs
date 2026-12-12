// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): validator, EditMode tests, then the demo scene: three identical
// limbs swing together. Left: plain skinning. Middle: flesh (soft tissue lags and jiggles).
// Right: flesh with a muscle on the inner side of the bend, activated as the limb flexes.
// Writes stills and video frames under Library/FleshDemo/.
//   -executeMethod Ages.Flesh.Demo.FleshDemoRun.Run
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using Ages.Flesh;
using Ages.Flesh.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Flesh.Demo
{
    public static class FleshDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const string Folder = "Assets/AgesFleshDemo/";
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
                Check("flesh.validator", FleshValidator.RunChecks() == 0, "cook, determinism, step, deform");
                Tests();
                Record();
            }
            catch (Exception e)
            {
                Check("flesh.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE flesh | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        sealed class Results : ICallbacks
        {
            public int passed, failed;
            public void RunStarted(ITestAdaptor tests) { }
            public void RunFinished(ITestResultAdaptor result) { passed = result.PassCount; failed = result.FailCount; }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor result)
            {
                if (result.FailCount > 0 && !result.HasChildren) Debug.LogError($"test failed: {result.FullName}: {result.Message}");
            }
        }

        static void Tests()
        {
            var results = new Results();
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            api.RegisterCallbacks(results);
            api.Execute(new ExecutionSettings(new Filter
            {
                testMode = TestMode.EditMode,
                assemblyNames = new[] { "Ages.Flesh.Tests.Editor" },
            }) { runSynchronously = true });
            Check("flesh.editmode_tests", results.passed > 0 && results.failed == 0, $"{results.passed} passed, {results.failed} failed");
        }

        static Material Lit(string name, Color color, float smoothness)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var so = new SerializedObject(asset);
            var list = so.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            // High quality shadows: 4096 map, 4 cascades fitted to the shown space, soft shadows high.
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_ShadowDistance").floatValue = 14f;
            so.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.1f, 0.25f, 0.5f);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            so.FindProperty("m_MSAA").intValue = 1;
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            return asset;
        }

        sealed class Limb
        {
            public SkinnedMeshRenderer skin;
            public FleshBody body;
            public Transform upper, lower;
            public float x;
            public Mesh plain;           // the plain-skinning limb draws a mesh skinned here
            public Vector3[] Skinned() => SkinOnCpu(skin);
        }

        // Linear blend skinning in the renderer's local space; a skinned renderer does not
        // re-skin by itself in a batch run without a player loop.
        static Vector3[] SkinOnCpu(SkinnedMeshRenderer skin)
        {
            var mesh = skin.sharedMesh;
            var source = mesh.vertices;
            var weights = mesh.boneWeights;
            var bind = mesh.bindposes;
            var bones = skin.bones;
            var matrices = new Matrix4x4[bones.Length];
            for (int i = 0; i < bones.Length; i++)
                matrices[i] = skin.transform.worldToLocalMatrix * bones[i].localToWorldMatrix * bind[i];
            var result = new Vector3[source.Length];
            for (int v = 0; v < source.Length; v++)
            {
                var w = weights[v];
                result[v] = matrices[w.boneIndex0].MultiplyPoint3x4(source[v]) * w.weight0 +
                            matrices[w.boneIndex1].MultiplyPoint3x4(source[v]) * w.weight1;
            }
            return result;
        }

        static Limb MakeLimb(string name, float x, Material material, FleshAsset asset)
        {
            var skin = FleshSampleRig.Create(name);
            skin.sharedMaterial = material;
            skin.transform.position = new Vector3(x, 0.15f, 0f);
            var limb = new Limb { skin = skin, upper = skin.bones[0], lower = skin.bones[1], x = x };
            if (!asset)
            {
                skin.forceRenderingOff = true;
                limb.plain = new Mesh { name = "plain skin" };
                limb.plain.vertices = skin.sharedMesh.vertices;
                limb.plain.triangles = skin.sharedMesh.triangles;
                var go = new GameObject("plain skin");
                go.transform.SetParent(skin.transform, false);
                go.AddComponent<MeshFilter>().sharedMesh = limb.plain;
                go.AddComponent<MeshRenderer>().sharedMaterial = material;
            }
            else
            {
                limb.body = skin.gameObject.AddComponent<FleshBody>();
                limb.body.asset = asset;
                limb.body.substeps = 4;
                limb.body.iterations = 3;
                limb.body.teleportDistance = 0f; // the whole limb sways; nothing teleports
            }
            return limb;
        }

        static FleshAsset Cook(string name, bool muscle)
        {
            var rig = FleshSampleRig.Create(name + " source");
            var asset = ScriptableObject.CreateInstance<FleshAsset>();
            asset.name = name;
            FleshBuilder.Build(asset, rig.GetComponent<SkinnedMeshRenderer>(), 0.05f, 0.04f);
            asset.youngsModulus = 4e4f; // soft tissue
            if (muscle)
            {
                var m = FleshBuilder.AddMuscle(asset, "inner flexor", new Vector3(-0.08f, 0.2f, 0f), new Vector3(-0.08f, 0.8f, 0f), 0.07f);
                m.fiberLengthRatioAtMax = 0.4f;
            }
            Check($"flesh.cook.{name}", asset.Cook(), $"{asset.TetCount} tets, {asset.muscles.Count} muscles {asset.CookError}");
            Object.DestroyImmediate(rig.gameObject);
            return asset;
        }

        const float SwingEnd = 12f, HoldStart = 13.5f;

        // 0-12 s: the limbs swing and sway together. After that they ease into one bent pose
        // and hold it, and only the muscle limb's muscle pulses.
        static float Activation(float t)
        {
            if (t < SwingEnd) return Mathf.Clamp01(Mathf.Sin(t * Mathf.PI * 2f / 3f) * 1.2f);
            return t < HoldStart ? 0f : 0.5f - 0.5f * Mathf.Cos((t - HoldStart) * Mathf.PI * 2f / 3f);
        }

        static void Pose(Limb[] limbs, float t)
        {
            float ramp = Mathf.SmoothStep(0f, 1f, Mathf.Clamp01((t - SwingEnd) / 1.5f));
            float swing = Mathf.Sin(Mathf.Min(t, SwingEnd) * Mathf.PI * 2f / 3f);
            float sway = Mathf.Sin(Mathf.Min(t, SwingEnd) * Mathf.PI * 2f / 4f) * (1f - ramp);
            float angle = Mathf.Lerp(75f * swing, 45f, ramp);
            foreach (var limb in limbs)
            {
                limb.skin.transform.position = new Vector3(limb.x + 0.12f * sway, 0.15f, 0f);
                limb.upper.localRotation = Quaternion.Euler(0f, 0f, 12f * sway);
                limb.lower.localRotation = Quaternion.Euler(0f, 0f, angle);
                if (limb.body && limb.body.activations.Length > 0) limb.body.SetActivation(0, Activation(t));
            }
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

        static void Record()
        {
            var asset = Pipeline();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.35f, 0.37f, 0.42f);
            RenderSettings.skybox = null;

            var floorMat = Lit("Floor", new Color(0.62f, 0.64f, 0.6f), 0.15f);
            var wallMat = Lit("Wall", new Color(0.30f, 0.34f, 0.42f), 0.1f);
            var rigidMat = Lit("Rigid", new Color(0.25f, 0.45f, 0.75f), 0.4f);
            var fleshMat = Lit("Flesh", new Color(0.88f, 0.52f, 0.46f), 0.45f);
            var muscleMat = Lit("Muscle", new Color(0.9f, 0.38f, 0.32f), 0.45f);

            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.position = new Vector3(0f, -0.5f, 1f);
            floor.transform.localScale = new Vector3(14f, 1f, 8f);
            floor.GetComponent<Renderer>().sharedMaterial = floorMat;
            var wall = GameObject.CreatePrimitive(PrimitiveType.Cube);
            wall.transform.position = new Vector3(0f, 2f, 3.2f);
            wall.transform.localScale = new Vector3(14f, 5f, 0.3f);
            wall.GetComponent<Renderer>().sharedMaterial = wallMat;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(42f, -28f, 0f);
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;

            var fleshAsset = Cook("flesh", false);
            var muscleAsset = Cook("flesh_muscle", true);
            var limbs = new[]
            {
                MakeLimb("Rigid", -1.3f, rigidMat, null),
                MakeLimb("Flesh", 0f, fleshMat, fleshAsset),
                MakeLimb("Flesh+Muscle", 1.3f, muscleMat, muscleAsset),
            };

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0f, 0.8f, -3.3f);
            camera.transform.LookAt(new Vector3(0f, 0.62f, 0f));
            camera.fieldOfView = 42f;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 30f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.2f, 0.22f, 0.27f);
            camera.allowHDR = true;
            var data = camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderShadows = true;
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tone = profile.Add<Tonemapping>(true);
            tone.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tone, profile);
            new GameObject("Volume").AddComponent<Volume>().sharedProfile = profile;
            EditorSceneManager.SaveScene(scene, Folder + "FleshDemo.unity");

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/FleshDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);

            using var scheduler = new FleshScheduler();
            foreach (var limb in limbs)
                if (limb.body) scheduler.Add(limb.body);
            const float dt = 1f / Fps;

            // Pose first, then one step; the first step builds the native instances.
            Pose(limbs, 0f);
            scheduler.Step(dt);
            foreach (var limb in limbs)
                if (limb.body) Check($"flesh.instance.{limb.skin.name}", limb.body.Error == null, limb.body.Error ?? "created");

            // Settle at rest, then the motion from t = 0.
            for (int i = 0; i < 30; i++) { Pose(limbs, 0f); scheduler.Step(dt); }

            double maxLag = 0, maxMuscle = 0;
            var stillFrames = new HashSet<int> { 22, 150, 405, 450, 495, 540 };
            var flesh = limbs[1];
            var muscled = limbs[2];
            for (int f = 0; f < Fps * Seconds; f++)
            {
                float t = f * dt;
                Pose(limbs, t);
                scheduler.Step(dt);
                var plain = limbs[0];
                plain.plain.vertices = plain.Skinned();
                plain.plain.RecalculateNormals();
                plain.plain.RecalculateBounds();
                var fleshMesh = flesh.skin.GetComponentInChildren<MeshFilter>().sharedMesh.vertices;
                if (t < SwingEnd && f % 3 == 0) // soft tissue against plain skinning of the same pose
                {
                    var skinned = flesh.Skinned();
                    for (int i = 0; i < skinned.Length; i++) maxLag = Math.Max(maxLag, (skinned[i] - fleshMesh[i]).magnitude);
                }
                if (t > HoldStart + 1f && Activation(t) > 0.95f) // same pose, muscle on against muscle limb off
                {
                    var muscleMesh = muscled.skin.GetComponentInChildren<MeshFilter>().sharedMesh.vertices;
                    for (int i = 0; i < muscleMesh.Length; i++) maxMuscle = Math.Max(maxMuscle, (muscleMesh[i] - fleshMesh[i]).magnitude);
                }
                Render(camera);
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
                if (stillFrames.Contains(f)) File.WriteAllBytes($"{output}/stills/still_{f:D3}.png", _pixels.EncodeToPNG());
            }
            Check("flesh.soft_tissue_lags", maxLag > 0.005, $"flesh vs plain skinning of the same pose, worst vertex {maxLag * 1000:0.0} mm");
            Check("flesh.muscle_changes_shape", maxMuscle > 0.003, $"muscle contracted vs relaxed tissue, same pose, worst vertex {maxMuscle * 1000:0.0} mm");
            Check("flesh.video_frames", Directory.GetFiles(output + "/video").Length == Fps * Seconds, $"{Fps * Seconds} frames");
            foreach (var limb in limbs)
                if (limb.body) Check($"flesh.no_error.{limb.skin.name}", limb.body.Error == null, limb.body.Error ?? "ok");
        }
    }
}
