// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): validator, camera set checks, then a play-mode demo
// that saves frames under Library/CameraDemo/.
//   -executeMethod Ages.Cameras.Demo.CameraDemoRun.Run
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Cameras.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Cameras.Demo
{
    public static class CameraDemoRun
    {
        const string Folder = "Assets/AgesCameraDemo/";
        const string Key = "AgesCameraDemo.";

        [InitializeOnLoadMethod]
        static void Resume()
        {
            if (SessionState.GetString(Key + "phase", "") == "playing") Hook();
        }

        static void Hook()
        {
            EditorApplication.playModeStateChanged += state =>
            {
                if (state != PlayModeStateChange.EnteredEditMode) return;
                if (SessionState.GetString(Key + "phase", "") != "playing") return;
                SessionState.SetString(Key + "phase", "");
                var result = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/CameraDemo/result.txt");
                int failures = File.Exists(result) ? int.Parse(File.ReadAllText(result).Trim()) : 1000;
                Finish(failures);
            };
        }

        public static void Run()
        {
            try
            {
                int bad = 0;
                Application.LogCallback count = (text, stack, type) => { if (text.StartsWith("AGES-FAIL")) bad++; };
                Application.logMessageReceived += count;
                CameraValidator.ValidateAll();
                Application.logMessageReceived -= count;

                var set = BuildSet();
                var problems = CameraSetChecks.Check(set);
                Debug.Log(problems.Count == 0 ? "AGES-PASS camera demo set checks" : "AGES-FAIL camera demo set checks: " + string.Join(" ", problems));
                if (problems.Count > 0) bad++;
                SessionState.SetInt(Key + "failures", bad);

                var asset = BuildPipeline();
                SessionState.SetString(Key + "oldDefault", AssetDatabase.GetAssetPath(GraphicsSettings.defaultRenderPipeline));
                SessionState.SetString(Key + "oldQuality", AssetDatabase.GetAssetPath(QualitySettings.renderPipeline));
                GraphicsSettings.defaultRenderPipeline = asset;
                QualitySettings.renderPipeline = asset;
                BuildScene(set);

                SessionState.SetString(Key + "phase", "playing");
                Hook(); // without a domain reload the handler must exist already
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.Log("AGES-FAIL camera.demo setup | " + e);
                Finish(1);
            }
        }

        static void Finish(int failures)
        {
            GraphicsSettings.defaultRenderPipeline = Load(SessionState.GetString(Key + "oldDefault", ""));
            QualitySettings.renderPipeline = Load(SessionState.GetString(Key + "oldQuality", ""));
            int total = failures + SessionState.GetInt(Key + "failures", 0);
            Debug.Log($"AGES-DONE camera | {total} failures");
            EditorApplication.Exit(total == 0 ? 0 : 1);
        }

        static RenderPipelineAsset Load(string path) => string.IsNullOrEmpty(path) ? null : AssetDatabase.LoadAssetAtPath<RenderPipelineAsset>(path);

        static BlendData Smooth(float seconds) => new BlendData { type = BlendType.Smooth, easing = EasingType.CubicInOut, duration = seconds };

        static RigData Rig(string name, float boomUp, float boomBack, float fov, float pitch)
        {
            var rig = new RigData { name = name, layer = RigLayer.Main, orientation = RigOrientation.ContextYawPitch };
            rig.nodes.Add(new AutoRotateNode { wait = 0f, direction = AutoRotateDirection.PivotForward, interpolation = new InterpSettings { type = InterpType.Iir, a = 3f } });
            rig.nodes.Add(new BoomArmNode { offset = new Vector3(0.6f, boomUp, -boomBack) });
            rig.nodes.Add(new DampenPositionNode { space = OffsetSpace.Pivot, forward = 5f, lateral = 5f, vertical = 5f });
            rig.nodes.Add(new OffsetNode { space = OffsetSpace.Camera, rotation = new Vector3(0f, pitch, 0f) });
            rig.nodes.Add(new LensNode { fieldOfView = fov });
            rig.nodes.Add(new CollisionPushNode { radius = 0.2f, pull = new InterpSettings { type = InterpType.Iir, a = 4f } });
            return rig;
        }

        static AgesCameraSet BuildSet()
        {
            var set = ScriptableObject.CreateInstance<AgesCameraSet>();
            set.defaultRig = "Follow";
            set.rigs.Add(Rig("Follow", 0.9f, 4.5f, 60f, -6f));
            set.rigs.Add(Rig("Wide", 3.2f, 9f, 78f, -16f));
            set.rules.Add(new RuleData { priority = 10, requiredTag = "wide", rig = "Wide" });
            set.sharedTransitions.Add(new TransitionData { blend = Smooth(1.5f) });
            var blast = new ShakeData { name = "Blast", duration = 1.6f, blendIn = 0.05f, blendOut = 0.6f };
            blast.oscillators.Add(new OscillatorData { channel = ShakeChannel.Right, kind = OscillatorKind.Perlin, amplitude = 0.3f, frequency = 18f });
            blast.oscillators.Add(new OscillatorData { channel = ShakeChannel.Up, kind = OscillatorKind.Perlin, amplitude = 0.3f, frequency = 22f });
            blast.oscillators.Add(new OscillatorData { channel = ShakeChannel.Roll, kind = OscillatorKind.Wave, amplitude = 3f, frequency = 11f });
            blast.oscillators.Add(new OscillatorData { channel = ShakeChannel.FieldOfView, kind = OscillatorKind.Wave, amplitude = 3f, frequency = 9f });
            set.shakes.Add(blast);
            var rumble = new ShakeData { name = "Rumble", duration = 2.5f, blendIn = 0.4f, blendOut = 0.8f };
            rumble.oscillators.Add(new OscillatorData { channel = ShakeChannel.Up, kind = OscillatorKind.Wave, amplitude = 0.08f, frequency = 14f });
            rumble.oscillators.Add(new OscillatorData { channel = ShakeChannel.Yaw, kind = OscillatorKind.Perlin, amplitude = 1.2f, frequency = 9f });
            rumble.oscillators.Add(new OscillatorData { channel = ShakeChannel.FieldOfView, kind = OscillatorKind.Wave, amplitude = 2f, frequency = 7f });
            set.shakes.Add(rumble);
            AssetDatabase.DeleteAsset(Folder + "DemoCameraSet.asset");
            AssetDatabase.CreateAsset(set, Folder + "DemoCameraSet.asset");
            AssetDatabase.SaveAssets();
            return set;
        }

        static UniversalRenderPipelineAsset BuildPipeline()
        {
            AssetDatabase.DeleteAsset(Folder + "DemoRenderer.asset");
            AssetDatabase.DeleteAsset(Folder + "DemoURP.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.Forward;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var serialized = new SerializedObject(asset);
            var list = serialized.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            serialized.FindProperty("m_DefaultRendererIndex").intValue = 0;
            serialized.FindProperty("m_SoftShadowQuality").intValue = 3; // High
            serialized.FindProperty("m_MainLightShadowsSupported").boolValue = true;
            serialized.FindProperty("m_SoftShadowsSupported").boolValue = true;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            asset.mainLightShadowmapResolution = 4096;
            asset.shadowCascadeCount = 4;
            asset.shadowDistance = 45f;          // the scene is about 30 m across, seen from within 12 m
            asset.cascade4Split = new Vector3(0.06f, 0.18f, 0.45f);
            asset.msaaSampleCount = 1;           // SMAA on the camera instead
            asset.shadowDepthBias = 0.8f;
            asset.shadowNormalBias = 0.6f;
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssets();
            return asset;
        }

        static Material Lit(string name, Color color, float smoothness)
        {
            var path = Folder + name + ".mat";
            AssetDatabase.DeleteAsset(path);
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        static GameObject Solid(PrimitiveType type, string name, Vector3 position, Vector3 scale, Quaternion rotation, Material material, bool collider = true)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetPositionAndRotation(position, rotation);
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            if (!collider) Object.DestroyImmediate(go.GetComponent<Collider>());
            return go;
        }

        static void BuildScene(AgesCameraSet set)
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.52f, 0.64f, 0.82f);
            RenderSettings.ambientEquatorColor = new Color(0.42f, 0.42f, 0.40f);
            RenderSettings.ambientGroundColor = new Color(0.20f, 0.19f, 0.17f);
            var sky = new Material(Shader.Find("Skybox/Procedural")) { name = "DemoSky" };
            AssetDatabase.DeleteAsset(Folder + "DemoSky.mat");
            AssetDatabase.CreateAsset(sky, Folder + "DemoSky.mat");
            RenderSettings.skybox = sky;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.5f;
            sun.color = new Color(1f, 0.96f, 0.88f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42f, -35f, 0f);

            var ground = Lit("Ground", new Color(0.46f, 0.55f, 0.38f), 0.1f);
            var stone = Lit("Stone", new Color(0.72f, 0.69f, 0.62f), 0.2f);
            var brick = Lit("Brick", new Color(0.62f, 0.30f, 0.22f), 0.15f);
            var blue = Lit("Blue", new Color(0.22f, 0.40f, 0.72f), 0.3f);
            var gold = Lit("Gold", new Color(0.92f, 0.68f, 0.16f), 0.35f);
            var walkerMat = Lit("Walker", new Color(0.90f, 0.25f, 0.20f), 0.4f);

            Solid(PrimitiveType.Cube, "Ground", new Vector3(0, -0.5f, 0), new Vector3(70, 1, 70), Quaternion.identity, ground);
            // Curved wall behind the walker's path for part of each lap: the camera has to push in.
            for (int i = 0; i < 13; i++)
            {
                float deg = 100f + i * 10f, a = deg * Mathf.Deg2Rad;
                var p = new Vector3(Mathf.Cos(a), 0f, Mathf.Sin(a)) * 8.2f;
                Solid(PrimitiveType.Cube, "Wall " + i, p + Vector3.up * 1.6f, new Vector3(0.5f, 3.2f, 1.6f),
                      Quaternion.Euler(0f, -deg, 0f), brick);
            }
            // Scenery: a tower in the middle, columns and blocks around.
            Solid(PrimitiveType.Cylinder, "Tower", new Vector3(0, 3f, 0), new Vector3(2.2f, 3f, 2.2f), Quaternion.identity, stone);
            Solid(PrimitiveType.Sphere, "Tower top", new Vector3(0, 6.6f, 0), Vector3.one * 2.6f, Quaternion.identity, gold);
            for (int i = 0; i < 9; i++)
            {
                float a = (i / 9f) * Mathf.PI * 2f + 0.3f, r = 13f + (i % 3) * 3.5f;
                var p = new Vector3(Mathf.Cos(a) * r, 0f, Mathf.Sin(a) * r);
                if (i % 3 == 0) Solid(PrimitiveType.Cylinder, "Column " + i, p + Vector3.up * 2.5f, new Vector3(1.1f, 2.5f, 1.1f), Quaternion.identity, stone);
                else if (i % 3 == 1) Solid(PrimitiveType.Cube, "Block " + i, p + Vector3.up * 1f, new Vector3(2.4f, 2f, 2.4f), Quaternion.Euler(0, i * 23f, 0), blue);
                else Solid(PrimitiveType.Sphere, "Ball " + i, p + Vector3.up * 1.2f, Vector3.one * 2.4f, Quaternion.identity, gold);
            }
            for (int i = 0; i < 10; i++)
            {
                float a = i * 0.62f + 0.9f;
                var p = new Vector3(Mathf.Cos(a), 0f, Mathf.Sin(a)) * 4f;
                Solid(PrimitiveType.Cube, "Low block " + i, p + Vector3.up * 0.35f, new Vector3(0.7f, 0.7f, 0.7f), Quaternion.Euler(0, i * 41f, 0), i % 2 == 0 ? blue : brick, collider: false);
            }

            var walker = Solid(PrimitiveType.Capsule, "Walker", Vector3.up, new Vector3(0.8f, 1f, 0.8f), Quaternion.identity, walkerMat, collider: false);
            var nose = Solid(PrimitiveType.Cube, "Nose", Vector3.zero, new Vector3(0.25f, 0.25f, 0.5f), Quaternion.identity, gold, collider: false);
            nose.transform.SetParent(walker.transform, false);
            nose.transform.localPosition = new Vector3(0f, 0.35f, 0.55f);
            nose.transform.localScale = new Vector3(0.3f, 0.3f, 0.6f);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.clearFlags = CameraClearFlags.Skybox;
            camera.allowHDR = true;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 200f;
            var data = camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            var brain = cameraObject.AddComponent<AgesCameraBrain>();

            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.DeleteAsset(Folder + "DemoVolume.asset");
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tonemapping = profile.Add<Tonemapping>(true);
            tonemapping.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tonemapping, profile);
            new GameObject("Volume").AddComponent<Volume>().sharedProfile = profile;

            var subject = walker.AddComponent<AgesCameraSubject>();
            subject.brain = brain;
            subject.set = set;
            subject.pivotOffset = new Vector3(0f, 0.9f, 0f);

            var blast = new GameObject("Blast");
            var emitter = blast.AddComponent<AgesCameraShakeEmitter>();
            emitter.set = set;
            emitter.shake = "Blast";
            emitter.innerRadius = 4f;
            emitter.outerRadius = 14f;
            blast.SetActive(false);
            Solid(PrimitiveType.Sphere, "Blast marker", Vector3.zero, Vector3.one * 0.6f, Quaternion.identity, gold, collider: false).transform.SetParent(blast.transform, false);

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/CameraDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output);
            var director = new GameObject("Director").AddComponent<CameraDemoDirector>();
            director.brain = brain; director.subject = subject; director.set = set; director.walker = walker.transform;
            director.blast = blast; director.output = output;
            EditorSceneManager.SaveScene(scene, Folder + "CameraDemo.unity");
            // The brain activates its default rig from the subject; the set's default is "Follow".
        }
    }
}
